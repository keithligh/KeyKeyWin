using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Win32;

namespace KeyKeyPreferences
{
    public sealed partial class PreferencesForm : SimulatedTestAwareForm
    {
        private readonly string _userDir;
        private readonly string _systemDbPath;
        private readonly string _userPhraseDbPath;

        private PlistDocument _generalDoc;
        private PlistDocument _cantoneseDoc;
        private PlistDocument _blendedMixedDoc;
        private PlistDocument _pinyinDoc;
        private PlistDocument _smartDoc;
        private PlistDocument _tradDoc;
        private readonly Dictionary<string, PlistDocument> _genericDocs = new Dictionary<string, PlistDocument>(StringComparer.Ordinal);
        private List<CinTableInfo> _installedGenericCins = new List<CinTableInfo>();
        private readonly List<Bitmap> _toolbarIcons = new List<Bitmap>();
        private readonly List<int> _toolbarIconIds = new List<int>();
        private readonly List<ToolbarTabButton> _toolbarButtons = new List<ToolbarTabButton>();
        private readonly List<Panel> _pages = new List<Panel>();
        private KeyKeyToolbarPanel _toolbarStrip;
        private Panel _pageHost;
        private Panel _activePage;
        private Icon _appIcon;
        private Bitmap _aboutEmblem;

        private Panel _tabGeneral;
        private Panel _tabCantonese;
        private Panel _tabMixedAndTables;
        private Panel _tabPhonetic;
        private Panel _tabPhrases;
        private Panel _tabSnippets;
        private Panel _tabAppearance;
        private Panel _tabAbout;

        private Button _btnOk;
        private Button _btnCancel;
        private Button _btnApply;
        private Button _btnRestoreDefaults;
        private Button _btnToggleSandbox;
        private Label _lblApplyFeedback;
        private System.Windows.Forms.Timer _applyFeedbackTimer;
        private Panel _pnlSandboxDrawer;
        private bool _sandboxDrawerExpanded;
        private bool _isDirty;
        private bool _suppressDirty;
        private bool _suppressUnsavedClosePrompt;

        // General controls
        private CheckedListBox _chkModules;
        private readonly List<string> _moduleListIds = new List<string>();
        private ComboBox _cmbPrimaryIm;
        private ComboBox _cmbInitialMode;
        private Label _lblInitialModeCapsHint;
        private bool _initialModeCapsHintVisible;
        private ComboBox _cmbAlphaToggleKey;
        private CheckBox _chkShiftCommitRawAscii;
        private CheckBox _chkShiftSpaceFullWidth;
        private CheckBox _chkCtrlBackslash;
        private CheckBox _chkSimplified;
        private ComboBox _cmbOneKeyTrigger;
        private ComboBox _cmbSimpToggleKey;
        private ComboBox _cmbRepeatCommitKey;
        private Label _lblHotkeyCollisionNotice;
        private bool _hotkeyCollisionVisible;
        private ComboBox _cmbReverseLookup;
        private ComboBox _cmbUiLang;
        private CheckBox _chkAssociatedPhrase;
        private ComboBox _cmbAssociatedPhraseMode;
        private CheckBox _chkAssociatedPhraseSpacePages;
        private Button _btnImportCustomAssoc;
        private Button _btnClearCustomAssoc;
        private Label _lblCustomAssocStatus;
        private string _pendingCustomAssocText = string.Empty;
        private int _pendingCustomAssocHeadCount;
        private int _pendingCustomAssocTailCount;
        private bool _customAssocHasFileOnDisk;
        private bool _customAssocDirty;
        private CheckBox _chkEnableEnglishTranslation;
        private Button _btnImportCustomEnglish;
        private Button _btnClearCustomEnglish;
        private Label _lblCustomEnglishStatus;
        private string _pendingCustomEnglishText = string.Empty;
        private int _pendingCustomEnglishWordCount;
        private int _pendingCustomEnglishCandCount;
        private bool _customEnglishHasFileOnDisk;
        private bool _customEnglishDirty;
        private bool _populatingModules;

        // Cantonese controls
        private ComboBox _cmbCantoScheme;
        private CheckBox _chkCantoFuzzy;
        private CheckBox _chkCantoInitialAbbrev;
        private CheckBox _chkCantoMixedAbbrev;
        private ComboBox _cmbCantoSelKeys;
        private ComboBox _cmbCantoSpaceMode;
        private NumericUpDown _numCantoBufferSize;
        private ComboBox _cmbCantoPunctStyle;
        private CheckBox _chkCantoDynamicFreq;
        private CheckBox _chkCantoNumericTones;
        private Label _lblCantoToneHint;
        private bool _cantoToneHintVisible;
        private CheckBox _chkCantoShowPronunciation;
        private CheckBox _chkCantoEscClears;
        private CheckBox _chkCantoShiftUppercase;
        private CheckBox _chkCantoMoveCursor;

        // Hanyu Pinyin & Bopomofo (Tab 3 segmented switcher) controls
        private RadioButton _rbPhoneticPinyin;
        private RadioButton _rbPhoneticSmartBpmf;
        private RadioButton _rbPhoneticTradBpmf;
        private GroupBox _grpPhoneticPinyin;
        private GroupBox _grpPhoneticSmartBpmf;
        private GroupBox _grpPhoneticTradBpmf;
        private string _activePhoneticSubView = "Pinyin";
        private ComboBox _cmbPinyinSelKeys;
        private ComboBox _cmbPinyinSpaceMode;
        private ComboBox _cmbPinyinPunctStyle;
        private CheckBox _chkPinyinNumericTones;
        private CheckBox _chkPinyinDynamicFreq;
        private CheckBox _chkPinyinEscClears;
        private CheckBox _chkPinyinShiftUppercase;

        // Phonetic controls
        private ComboBox _cmbBpmfLayout;
        private ComboBox _cmbTradBpmfLayout;
        private ComboBox _cmbSelKeys;
        private ComboBox _cmbTradSelKeys;
        private NumericUpDown _numBufferSize;
        private CheckBox _chkSpaceShowsCand;
        private CheckBox _chkEscClears;
        private CheckBox _chkShiftUppercase;
        private CheckBox _chkMoveCursor;
        private CheckBox _chkBopomofoCorrection;
        private CheckBox _chkTradAllowNonBig5;

        // Unified Tab 2: Mixed & Tables controls
        private enum TableModuleKind
        {
            BlendedMixed,
            Cangjie,
            Quick,
            CantoneseCin,
            Stroke5,
            CustomCin
        }

        private ListBox _lstGenericModules;
        private Button _btnGenericImport;
        private Button _btnGenericRemove;
        private Label _lblGenericTitle;
        private Label _lblGenericSubtitle;
        private GroupBox _grpBlended;
        private ComboBox _cmbBlendedCjGen;
        private ComboBox _cmbBlendedSpaceMode;
        private Label _lblBlendedGlobalStatus;
        private LinkLabel _lnkGeneralAssocEn;
        private GroupBox _grpGenStroke5Numpad;
        private CheckBox _chkGenStroke5Uiojkl;
        private Label _lblGenStroke5UiojklHint;
        private CheckBox _chkGenStroke5Numpad;
        private Label _lblGenStroke5NumpadHint;
        private GroupBox _grpGenBasic;
        private Label _lblGenCharSet;
        private ComboBox _cmbGenCharSet;
        private Label _lblGenMaxLen;
        private NumericUpDown _numGenMaxLen;
        private ComboBox _cmbGenPunctStyle;
        private ComboBox _cmbGenSpaceMode;
        private GroupBox _grpGenTyping;
        private RadioButton _rbGenComposeLive;
        private RadioButton _rbGenComposeManual;
        private CheckBox _chkGenClearOnError;
        private CheckBox _chkGenDynamicFreq;
        private CheckBox _chkGenCommitAtMax;
        private CheckBox _chkGenWildcard;
        private CheckBox _chkGenShiftUppercase;
        private GroupBox _grpGenWildcard;
        private TextBox _txtGenMatchOne;
        private TextBox _txtGenMatchMore;
        private bool _stroke5NumpadVisible;
        private bool _blendedGroupVisible;
        private bool _genCharSetVisible;
        private bool _genMaxLenVisible;
        private bool _genCommitAtMaxVisible;
        private bool _genWildcardCheckVisible;
        private bool _genWildcardGroupVisible;
        private bool _genWildcardTouched;
        private string _activeGenericModuleId;
        private bool _loadingGenericPane;

        // Appearance controls
        private ComboBox _cmbCandOrientation;
        private ComboBox _cmbTheme;
        private NumericUpDown _numFontSize;
        private ComboBox _cmbHighlightColor;
        private ComboBox _cmbCandBgColor;
        private ComboBox _cmbCandTextColor;
        private ColorSwatchButton _swatchHighlightColor;
        private ColorSwatchButton _swatchCandBgColor;
        private ColorSwatchButton _swatchCandTextColor;
        private bool _suppressColorDialog;
        private string _prevHighlightColorKey = string.Empty;
        private string _prevCandBgColorKey = string.Empty;
        private string _prevCandTextColorKey = string.Empty;
        private CheckBox _chkShowFloatingBar;
        private CheckBox _chkTransparentBar;
        private CheckBox _chkFloatingInputBuffer;
        private CheckBox _chkKeyboardFollowCursor;
        private CheckBox _chkShowNotify;
        private CheckBox _chkPlayErrorSound;
        private CandidatePreviewPanel _previewPanel;
        private TextBox _txtLiveSandbox;

        // Phrase editor controls
        private DataGridView _phraseGrid;
        private Button _btnPhraseEdit;
        private Button _btnPhraseDelete;
        private Label _lblPhraseScopeNote;
        private Label _lblPhraseStatus;
        private Label _lblPhraseCount;
        private TextBox _txtPhraseFilter;
        private TextBox _txtNewPhrase;
        private TextBox _txtNewReading;
        private ComboBox _cmbPhraseReadingMode;
        private bool _autoFillingReading;
        private bool _userEditedReading;
        private string _autoFilledCantoScheme;

        // Custom symbols & canned snippets controls
        private List<CannedCategoryEntry> _userCannedCategories = new List<CannedCategoryEntry>();
        private readonly List<CannedCategoryEntry> _builtInCannedCategories = new List<CannedCategoryEntry>();
        private Label _lblSnippetLexiconWarning;
        private bool _snippetLexiconWarningVisible;
        private Label _lblSnippetReadOnlyInfo;
        private bool _snippetReadOnlyInfoVisible;
        private ListBox _lstSnippetCategories;
        private TextBox _txtNewSnippetCategory;
        private CheckBox _chkSnippetButtonGrid;
        private Button _btnSnippetRemCat;
        private ListBox _lstSnippetItems;
        private TextBox _txtNewSnippetItem;
        private Button _btnSnippetAddItem;
        private Button _btnSnippetDelItem;
        private Button _btnSnippetUpItem;
        private Button _btnSnippetDnItem;
        private bool _loadingSnippetPane;
        private bool _userCannedDirty;
        private bool _phraseGridLoaded;
        private bool _builtInSnippetsLoaded;
        private bool _snippetsListPopulated;
        private List<Control> _activeLayoutBatch;

        private string _lang;
        private readonly float? _testDpiScale;
        private readonly WinFormsDpiHelper.DpiFontBag _fonts = new WinFormsDpiHelper.DpiFontBag();
        private float _dpiScale = 1.0f;
        private PictureBox _picAboutEmblem;
        private LinkLabel _lnkAuthorCredit;
        private GroupBox _grpUpdate;
        private Label _lblUpdateStatus;
        private ProgressBar _prgUpdate;
        private Button _btnCheckUpdate;
        private Button _btnInstallUpdate;
        private Button _btnReleaseNotes;
        private CancellationTokenSource _updateCts;
        private UpdateCheckResult _pendingUpdate;
        private bool _updateBusy;
        private bool _autoCheckUpdatesOnShow;
        internal Action OnUpdateCheckTriggeredForTest;

        internal sealed class PhraseRowKey
        {
            public readonly string Phrase;
            public readonly string Reading;

            public PhraseRowKey(string phrase, string reading)
            {
                Phrase = phrase;
                Reading = reading;
            }
        }

        private sealed class ModuleListItem
        {
            public readonly string Id;
            public readonly string DisplayName;

            public ModuleListItem(string id, string displayName)
            {
                Id = id;
                DisplayName = displayName;
            }

            public override string ToString()
            {
                return DisplayName;
            }
        }

        public PreferencesForm(string userDir, string systemDbPath, bool openPhrasesTab = false, string forceLanguage = null, bool openGenericTab = false, float? testDpiScale = null, bool openSnippetsTab = false, bool openUpdateTab = false)
            : base(testDpiScale.HasValue)
        {
            _userDir = userDir;
            _systemDbPath = systemDbPath;
            _userPhraseDbPath = Path.Combine(_userDir, "OVIMMandarinPackage", "SmartMandarinUserData.db");
            _testDpiScale = testDpiScale;
            _autoCheckUpdatesOnShow = openUpdateTab && !testDpiScale.HasValue;

            LoadAllDocs();
            _lang = NormalizeUiLanguage(!string.IsNullOrEmpty(forceLanguage)
                ? forceLanguage
                : _generalDoc.GetString("UiLanguage", "zh-HK"));

            _activeLayoutBatch = new List<Control>();
            SuspendBox(this);
            try
            {
                InitializeUi();
                PopulateControls();
                WireDirtyHandlers();
                ClearDirty();

                if (openUpdateTab && _tabAbout != null)
                {
                    SelectPage(_tabAbout);
                }
                else if (openSnippetsTab && _tabSnippets != null)
                {
                    SelectPage(_tabSnippets);
                }
                else if (openGenericTab && _tabMixedAndTables != null)
                {
                    SelectPage(_tabMixedAndTables);
                }
                else if (openPhrasesTab && _tabPhrases != null)
                {
                    SelectPage(_tabPhrases);
                }
                else
                {
                    SelectPage(_tabGeneral);
                }
            }
            finally
            {
                WinFormsDpiHelper.ResumeSuspendedContainers(_activeLayoutBatch, false);
                _activeLayoutBatch = null;
            }
        }

        private T SuspendBox<T>(T ctrl) where T : Control
        {
            if (ctrl != null && _activeLayoutBatch != null && !ctrl.IsDisposed)
            {
                ctrl.SuspendLayout();
                _activeLayoutBatch.Add(ctrl);
            }
            return ctrl;
        }

        private int S(int px96) { return WinFormsDpiHelper.Scale(px96, _dpiScale); }
        private Size SSize(int w96, int h96) { return WinFormsDpiHelper.ScaleSize(w96, h96, _dpiScale); }
        private Padding SPad(int l, int t, int r, int b) { return WinFormsDpiHelper.ScalePadding(l, t, r, b, _dpiScale); }
        private Padding SPad(int all) { return WinFormsDpiHelper.ScalePadding(all, _dpiScale); }
        private Font F(float sizePt, FontStyle style = FontStyle.Regular) { return _fonts.Create("Microsoft JhengHei UI", sizePt, _dpiScale, style); }

        private void EnsureAboutEmblemLoaded()
        {
            if (_picAboutEmblem != null && !_picAboutEmblem.IsDisposed && _aboutEmblem == null)
            {
                _aboutEmblem = RenderKeyKeyEmblemBitmap(Math.Max(48, S(64)));
                _picAboutEmblem.Image = _aboutEmblem;
            }
        }

        private void RefreshDpiBitmaps()
        {
            int iconPx = Math.Max(32, Math.Min(64, S(32)));
            for (int i = 0; i < _toolbarButtons.Count && i < _toolbarIcons.Count; ++i)
            {
                int iconKind = (i < _toolbarIconIds.Count) ? _toolbarIconIds[i] : i;
                Bitmap nextIco = RenderToolbarIcon(iconKind, iconPx);
                Bitmap prevIco = _toolbarIcons[i];
                _toolbarIcons[i] = nextIco;
                _toolbarButtons[i].SetIcon(nextIco);
                if (prevIco != null) prevIco.Dispose();
            }
            if (_picAboutEmblem != null && !_picAboutEmblem.IsDisposed)
            {
                _picAboutEmblem.Size = SSize(64, 64);
                if (_aboutEmblem != null || ReferenceEquals(_activePage, _tabAbout))
                {
                    Bitmap nextEmblem = RenderKeyKeyEmblemBitmap(Math.Max(48, S(64)));
                    Bitmap prevEmblem = _aboutEmblem;
                    _aboutEmblem = nextEmblem;
                    _picAboutEmblem.Image = nextEmblem;
                    if (prevEmblem != null) prevEmblem.Dispose();
                }
            }
        }

        protected override void OnDpiChanged(DpiChangedEventArgs e)
        {
            base.OnDpiChanged(e);
            if (_testDpiScale.HasValue) return;
            WinFormsDpiHelper.HandleFormDpiChanged(this, e, ref _dpiScale, _fonts, 840, 620, () =>
            {
                RefreshDpiBitmaps();
                FitAllComboBoxes();
                FitModuleListExactRows();
                if (_previewPanel != null) _previewPanel.Invalidate();
            });
        }

        protected override void SetVisibleCore(bool value)
        {
            if (value && !Visible && !IsDisposed && !Disposing && _activeLayoutBatch == null)
            {
                var showBatch = new List<Control>(32);
                WinFormsDpiHelper.SuspendContainerTree(this, showBatch, c =>
                {
                    Panel asPanel = c as Panel;
                    return asPanel != null && _pages.Contains(asPanel) && !ReferenceEquals(asPanel, _activePage);
                });
                try
                {
                    base.SetVisibleCore(value);
                }
                finally
                {
                    WinFormsDpiHelper.ResumeSuspendedContainers(showBatch, false);
                }
                PerformLayout();
                if (_activePage != null && !_activePage.IsDisposed)
                {
                    _activePage.PerformLayout();
                }
                if (ReferenceEquals(_activePage, _tabPhrases) && _phraseGrid != null && !_phraseGrid.IsDisposed)
                {
                    _phraseGrid.PerformLayout();
                }
                return;
            }
            base.SetVisibleCore(value);
        }

        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            try { Program.SetPropW(Handle, Program.WindowPropTag, new IntPtr(1)); } catch { }
        }

        protected override void OnHandleDestroyed(EventArgs e)
        {
            try { Program.RemovePropW(Handle, Program.WindowPropTag); } catch { }
            base.OnHandleDestroyed(e);
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == Program.WM_COPYDATA)
            {
                try
                {
                    if (!IsDisposed && !Disposing && IsHandleCreated)
                    {
                        var cds = (Program.COPYDATASTRUCT)Marshal.PtrToStructure(m.LParam, typeof(Program.COPYDATASTRUCT));
                        if (cds.dwData == Program.IpcMagic && cds.cbData > 0 && cds.cbData <= 65536 && cds.lpData != IntPtr.Zero)
                        {
                            byte[] buf = new byte[cds.cbData];
                            Marshal.Copy(cds.lpData, buf, 0, cds.cbData);
                            string cmd = Encoding.UTF8.GetString(buf);
                            BeginInvoke((Action)(() => HandleIpcCommand(cmd)));
                            m.Result = new IntPtr(1);
                            return;
                        }
                    }
                }
                catch
                {
                }
                m.Result = IntPtr.Zero;
                return;
            }
            base.WndProc(ref m);
        }

        private void HandleIpcCommand(string cmd)
        {
            if (IsDisposed || Disposing || !IsHandleCreated) return;
            if (WindowState == FormWindowState.Minimized)
            {
                WindowState = FormWindowState.Normal;
            }
            Activate();
            if (string.IsNullOrEmpty(cmd)) return;
            if (string.Equals(cmd, "OPEN:PHRASES", StringComparison.Ordinal))
            {
                bool alreadyLoaded = _phraseGridLoaded;
                SelectPage(_tabPhrases);
                if (alreadyLoaded)
                {
                    RefreshPhraseGrid();
                }
            }
            else if (string.Equals(cmd, "OPEN:GENERIC", StringComparison.Ordinal))
            {
                SelectPage(_tabMixedAndTables);
            }
            else if (string.Equals(cmd, "OPEN:SNIPPETS", StringComparison.Ordinal))
            {
                SelectPage(_tabSnippets);
            }
            else if (string.Equals(cmd, "OPEN:UPDATE", StringComparison.Ordinal))
            {
                SelectPage(_tabAbout);
                TriggerUserUpdateCheck();
            }
            else if (cmd.StartsWith("IMPORT_CIN:", StringComparison.Ordinal))
            {
                string cinPath = cmd.Substring("IMPORT_CIN:".Length);
                if (!string.IsNullOrEmpty(cinPath) && File.Exists(cinPath))
                {
                    bool wasDirtyBeforeCin = _isDirty;
                    CinTableInfo imported;
                    if (CinHelper.InstallCinInteractive(this, _userDir, cinPath, _lang, false, out imported) && imported != null)
                    {
                        ApplyCinInventoryRefreshPreservingDirty(imported.ModuleId, new[] { imported.ModuleId }, wasDirtyBeforeCin, true);
                    }
                }
            }
            else if (string.Equals(cmd, "OPEN:GENERAL", StringComparison.Ordinal))
            {
                SelectPage(_tabGeneral);
            }
        }

        private static Control GetDeepestActiveControl(ContainerControl container)
        {
            Control cur = container != null ? container.ActiveControl : null;
            while (cur is IContainerControl)
            {
                Control inner = ((IContainerControl)cur).ActiveControl;
                if (inner == null || inner == cur) break;
                cur = inner;
            }
            return cur;
        }

        private bool HandleInlineEnterOnControl(Control focused)
        {
            if (focused == null) return false;
            if (focused == _txtNewPhrase)
            {
                if (!string.IsNullOrWhiteSpace(_txtNewReading.Text))
                {
                    AddUserPhrase();
                }
                else
                {
                    _txtNewReading.Focus();
                }
                return true;
            }
            if (focused == _txtNewReading)
            {
                AddUserPhrase();
                return true;
            }
            if (focused == _txtPhraseFilter)
            {
                RefreshPhraseGrid();
                return true;
            }
            if (focused == _txtNewSnippetCategory)
            {
                AddSnippetCategory();
                return true;
            }
            if (focused == _txtNewSnippetItem)
            {
                AddSnippetItem();
                return true;
            }
            return false;
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            if (keyData == Keys.Enter && HandleInlineEnterOnControl(GetDeepestActiveControl(this)))
            {
                return true;
            }
            return base.ProcessCmdKey(ref msg, keyData);
        }

        private static string NormalizeUiLanguage(string raw)
        {
            return WinFormsDpiHelper.NormalizeUiLanguage(raw);
        }

        private string T(string zhHk, string zhCn, string en)
        {
            if (_lang == "en") return en;
            if (_lang == "zh-CN") return zhCn;
            return zhHk;
        }

        private List<CinTableInfo> GetAllConfigurableGenericModules()
        {
            var list = new List<CinTableInfo>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            List<CinTableInfo> builtIns = CinHelper.GetBuiltInGenericModules();
            for (int i = 0; i < builtIns.Count; ++i)
            {
                if (seen.Add(builtIns[i].ModuleId))
                {
                    list.Add(builtIns[i]);
                }
            }
            for (int i = 0; i < _installedGenericCins.Count; ++i)
            {
                if (seen.Add(_installedGenericCins[i].ModuleId))
                {
                    list.Add(_installedGenericCins[i]);
                }
            }
            return list;
        }

        private void LoadAllDocs()
        {
            _generalDoc = PlistStore.Load(PlistStore.PathForModule(_userDir));
            _cantoneseDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "SmartCantonese"));
            _blendedMixedDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "BlendedMixed"));
            _pinyinDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "HanyuPinyin"));
            _smartDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "SmartMandarin"));
            _tradDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "TraditionalMandarin"));

            _installedGenericCins = CinHelper.DiscoverInstalledGenericCins(_userDir);
            _genericDocs.Clear();
            List<CinTableInfo> allGeneric = GetAllConfigurableGenericModules();
            for (int i = 0; i < allGeneric.Count; ++i)
            {
                string id = allGeneric[i].ModuleId;
                _genericDocs[id] = CinHelper.LoadOrCreateDefaultGenericPlist(_userDir, id);
            }
            _userCannedCategories = PlistStore.LoadUserCannedCategories(_userDir);
            _userCannedDirty = false;
        }

        internal bool ShouldPromptUnsavedChangesOnClose(CloseReason reason)
        {
            return _isDirty &&
                   Visible &&
                   !_testDpiScale.HasValue &&
                   !WinFormsDpiHelper.IsOffScreenLayoutTestActive &&
                   !_suppressUnsavedClosePrompt &&
                   reason == CloseReason.UserClosing;
        }

        protected override void OnShown(EventArgs e)
        {
            base.OnShown(e);
            if (_autoCheckUpdatesOnShow)
            {
                _autoCheckUpdatesOnShow = false;
                BeginInvoke((Action)(() =>
                {
                    if (!IsDisposed && !Disposing)
                    {
                        TriggerUserUpdateCheck();
                    }
                }));
            }
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (ShouldPromptUnsavedChangesOnClose(e.CloseReason))
            {
                DialogResult choice = MessageBox.Show(
                    this,
                    T(
                        "您有尚未儲存的偏好設定變更。關閉前要先儲存嗎？\n\n按「是」儲存並關閉，按「否」放棄變更並關閉，或按「取消」留在目前視窗。",
                        "您有尚未保存的偏好设置更改。关闭前要先保存吗？\n\n按“是”保存并关闭，按“否”放弃更改并关闭，或按“取消”留在当前窗口。",
                        "You have unsaved changes in Preferences. Save them before closing?\n\nClick Yes to save and close, No to discard and close, or Cancel to stay."),
                    Text,
                    MessageBoxButtons.YesNoCancel,
                    MessageBoxIcon.Question);
                if (choice == DialogResult.Cancel)
                {
                    e.Cancel = true;
                    return;
                }
                if (choice == DialogResult.Yes)
                {
                    SaveSettings(false);
                }
            }
            AbortAndDetachUpdateOperation();
            base.OnFormClosing(e);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                AbortAndDetachUpdateOperation();
                if (_applyFeedbackTimer != null)
                {
                    _applyFeedbackTimer.Stop();
                    _applyFeedbackTimer.Dispose();
                    _applyFeedbackTimer = null;
                }
            }
            base.Dispose(disposing);
            if (disposing)
            {
                for (int i = 0; i < _toolbarIcons.Count; ++i)
                {
                    if (_toolbarIcons[i] != null)
                    {
                        _toolbarIcons[i].Dispose();
                    }
                }
                _toolbarIcons.Clear();
                if (_aboutEmblem != null)
                {
                    _aboutEmblem.Dispose();
                    _aboutEmblem = null;
                }
                if (_appIcon != null)
                {
                    _appIcon.Dispose();
                    _appIcon = null;
                }
                _fonts.Dispose();
            }
        }

        private static void EnableDoubleBuffering(Control ctrl)
        {
            if (ctrl == null) return;
            try
            {
                PropertyInfo prop = typeof(Control).GetProperty("DoubleBuffered", BindingFlags.Instance | BindingFlags.NonPublic);
                if (prop != null) prop.SetValue(ctrl, true, null);
            }
            catch
            {
            }
        }

        private static GraphicsPath CreateRoundedPath(RectangleF r, float radius)
        {
            float d = Math.Min(radius * 2f, Math.Min(r.Width, r.Height));
            var path = new GraphicsPath();
            if (d <= 0.5f)
            {
                path.AddRectangle(r);
                return path;
            }
            path.AddArc(r.Left, r.Top, d, d, 180, 90);
            path.AddArc(r.Right - d, r.Top, d, d, 270, 90);
            path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
            path.AddArc(r.Left, r.Bottom - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }

        private static Icon TryExtractAppIcon()
        {
            return WinFormsDpiHelper.LoadAppIcon(typeof(PreferencesForm).Assembly);
        }

        private float GetDpiScale()
        {
            return WinFormsDpiHelper.GetDpiScale(this, _testDpiScale);
        }

        private static Bitmap RenderKeyKeyEmblemBitmap(int px)
        {
            var bmp = new Bitmap(px, px, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(bmp))
            {
                g.SmoothingMode = SmoothingMode.HighQuality;
                g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                g.Clear(Color.Transparent);

                float s = px;
                var baseRect = new RectangleF(s * 0.05f, s * 0.05f, s * 0.90f, s * 0.90f);
                using (GraphicsPath bp = CreateRoundedPath(baseRect, s * 0.20f))
                using (var br = new LinearGradientBrush(
                    new PointF(baseRect.Left, baseRect.Top), new PointF(baseRect.Left, baseRect.Bottom),
                    Color.FromArgb(118, 52, 178), Color.FromArgb(67, 26, 114)))
                {
                    g.FillPath(br, bp);
                    using (var pen = new Pen(Color.FromArgb(52, 20, 90), Math.Max(1f, s * 0.025f)))
                        g.DrawPath(pen, bp);
                }

                var topRect = new RectangleF(s * 0.14f, s * 0.11f, s * 0.72f, s * 0.69f);
                using (GraphicsPath tp = CreateRoundedPath(topRect, s * 0.14f))
                using (var br = new LinearGradientBrush(
                    new PointF(topRect.Left, topRect.Top), new PointF(topRect.Left, topRect.Bottom),
                    Color.White, Color.FromArgb(236, 232, 246)))
                {
                    g.FillPath(br, tp);
                }

                using (var font = new Font("Segoe UI", topRect.Height * 0.72f, FontStyle.Bold, GraphicsUnit.Pixel))
                using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                using (var fg = new SolidBrush(Color.FromArgb(80, 28, 135)))
                {
                    g.DrawString("K", font, fg, new RectangleF(topRect.Left, topRect.Top + topRect.Height * 0.03f, topRect.Width, topRect.Height), sf);
                }
            }
            return bmp;
        }

        private static Bitmap RenderCalligraphyTileIcon(int px, string glyph, Color topColor, Color bottomColor)
        {
            var bmp = new Bitmap(px, px, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(bmp))
            {
                g.SmoothingMode = SmoothingMode.HighQuality;
                g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                g.Clear(Color.Transparent);

                float s = px;
                var tile = new RectangleF(s * 0.08f, s * 0.12f, s * 0.72f, s * 0.78f);
                using (GraphicsPath tp = CreateRoundedPath(tile, s * 0.14f))
                using (var br = new LinearGradientBrush(new PointF(tile.Left, tile.Top), new PointF(tile.Left, tile.Bottom), topColor, bottomColor))
                {
                    g.FillPath(br, tp);
                    using (var pen = new Pen(Color.FromArgb(90, 0, 0, 0), Math.Max(1f, s * 0.03f)))
                        g.DrawPath(pen, tp);
                }

                using (var font = new Font("Microsoft JhengHei UI", tile.Height * 0.62f, FontStyle.Bold, GraphicsUnit.Pixel))
                using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                using (var fg = new SolidBrush(Color.White))
                {
                    g.DrawString(glyph, font, fg, new RectangleF(tile.Left, tile.Top + s * 0.02f, tile.Width, tile.Height), sf);
                }

                // Warm cedar brush accent (homage to classic KeyKey calligraphy tile icons)
                using (var penShaft = new Pen(Color.FromArgb(217, 152, 74), Math.Max(2.2f, s * 0.10f)) { StartCap = LineCap.Round, EndCap = LineCap.Round })
                using (var penTip = new Pen(Color.FromArgb(45, 35, 30), Math.Max(1.8f, s * 0.085f)) { StartCap = LineCap.Round, EndCap = LineCap.Round })
                {
                    g.DrawLine(penShaft, s * 0.92f, s * 0.22f, s * 0.72f, s * 0.72f);
                    g.DrawLine(penTip, s * 0.72f, s * 0.72f, s * 0.66f, s * 0.87f);
                }
            }
            return bmp;
        }

        private static Bitmap RenderToolbarIcon(int kind, int px)
        {
            if (kind == 1) return RenderCalligraphyTileIcon(px, "粵", Color.FromArgb(147, 51, 234), Color.FromArgb(91, 33, 182));
            if (kind == 2) return RenderCalligraphyTileIcon(px, "注", Color.FromArgb(245, 158, 11), Color.FromArgb(180, 83, 9));
            if (kind == 3) return RenderCalligraphyTileIcon(px, "倉", Color.FromArgb(22, 163, 74), Color.FromArgb(21, 128, 61));
            if (kind == 8) return RenderKeyKeyEmblemBitmap(px);

            var bmp = new Bitmap(px, px, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(bmp))
            {
                g.SmoothingMode = SmoothingMode.HighQuality;
                g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                g.Clear(Color.Transparent);
                float s = px;

                if (kind == 0)
                {
                    // General: tactile porcelain rocker switch plate (homage to KeyKey general.ico)
                    var plate = new RectangleF(s * 0.12f, s * 0.08f, s * 0.76f, s * 0.84f);
                    using (GraphicsPath pp = CreateRoundedPath(plate, s * 0.14f))
                    using (var br = new LinearGradientBrush(new PointF(plate.Left, plate.Top), new PointF(plate.Left, plate.Bottom), Color.White, Color.FromArgb(222, 228, 236)))
                    using (var pen = new Pen(Color.FromArgb(148, 163, 184), Math.Max(1f, s * 0.035f)))
                    {
                        g.FillPath(br, pp);
                        g.DrawPath(pen, pp);
                    }
                    var well = new RectangleF(s * 0.34f, s * 0.24f, s * 0.32f, s * 0.52f);
                    using (GraphicsPath wp = CreateRoundedPath(well, s * 0.07f))
                    using (var br = new SolidBrush(Color.FromArgb(203, 213, 225)))
                    using (var pen = new Pen(Color.FromArgb(100, 116, 139), Math.Max(1f, s * 0.03f)))
                    {
                        g.FillPath(br, wp);
                        g.DrawPath(pen, wp);
                    }
                    var rocker = new RectangleF(s * 0.38f, s * 0.28f, s * 0.24f, s * 0.22f);
                    using (GraphicsPath rp = CreateRoundedPath(rocker, s * 0.05f))
                    using (var br = new SolidBrush(Color.FromArgb(109, 40, 217)))
                    {
                        g.FillPath(br, rp);
                    }
                }
                else if (kind == 5)
                {
                    // Phrases: metallic database cylinder + warm vermilion book (homage to KeyKey phrase.ico)
                    var cyl = new RectangleF(s * 0.12f, s * 0.18f, s * 0.54f, s * 0.66f);
                    using (var br = new LinearGradientBrush(new PointF(cyl.Left, cyl.Top), new PointF(cyl.Right, cyl.Top), Color.FromArgb(100, 116, 139), Color.FromArgb(203, 213, 225)))
                    {
                        g.FillRectangle(br, cyl.Left, cyl.Top + s * 0.08f, cyl.Width, cyl.Height - s * 0.16f);
                        g.FillEllipse(br, cyl.Left, cyl.Bottom - s * 0.18f, cyl.Width, s * 0.18f);
                    }
                    using (var topBr = new SolidBrush(Color.FromArgb(226, 232, 240)))
                    using (var pen = new Pen(Color.FromArgb(71, 85, 105), Math.Max(1f, s * 0.03f)))
                    {
                        g.FillEllipse(topBr, cyl.Left, cyl.Top, cyl.Width, s * 0.18f);
                        g.DrawEllipse(pen, cyl.Left, cyl.Top, cyl.Width, s * 0.18f);
                    }
                    var book = new RectangleF(s * 0.44f, s * 0.34f, s * 0.46f, s * 0.54f);
                    using (GraphicsPath bp = CreateRoundedPath(book, s * 0.08f))
                    using (var br = new LinearGradientBrush(new PointF(book.Left, book.Top), new PointF(book.Left, book.Bottom), Color.FromArgb(234, 88, 12), Color.FromArgb(194, 65, 12)))
                    using (var pen = new Pen(Color.White, Math.Max(1f, s * 0.03f)))
                    {
                        g.FillPath(br, bp);
                        g.DrawPath(pen, bp);
                    }
                }
                else if (kind == 6)
                {
                    // Symbols & Snippets: teal-jade symbol tile
                    var tile = new RectangleF(s * 0.10f, s * 0.10f, s * 0.80f, s * 0.80f);
                    using (GraphicsPath tp = CreateRoundedPath(tile, s * 0.16f))
                    using (var br = new LinearGradientBrush(new PointF(tile.Left, tile.Top), new PointF(tile.Left, tile.Bottom), Color.FromArgb(20, 184, 166), Color.FromArgb(15, 118, 110)))
                    {
                        g.FillPath(br, tp);
                    }
                    using (var font = new Font("Microsoft JhengHei UI", s * 0.52f, FontStyle.Bold, GraphicsUnit.Pixel))
                    using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                    using (var fg = new SolidBrush(Color.White))
                    {
                        g.DrawString("※", font, fg, tile, sf);
                    }
                }
                else
                {
                    // Appearance & Sound: brushed-steel gear (homage to KeyKey misc.ico)
                    float cx = s * 0.5f, cy = s * 0.5f, outerR = s * 0.40f, innerR = s * 0.28f;
                    using (var gearBrush = new LinearGradientBrush(new PointF(0, 0), new PointF(0, s), Color.FromArgb(148, 163, 184), Color.FromArgb(71, 85, 105)))
                    using (var toothPen = new Pen(Color.FromArgb(71, 85, 105), Math.Max(3f, s * 0.14f)))
                    {
                        for (int t = 0; t < 8; ++t)
                        {
                            double ang = t * Math.PI / 4.0;
                            float x1 = cx + (float)(Math.Cos(ang) * (innerR * 0.5f));
                            float y1 = cy + (float)(Math.Sin(ang) * (innerR * 0.5f));
                            float x2 = cx + (float)(Math.Cos(ang) * outerR);
                            float y2 = cy + (float)(Math.Sin(ang) * outerR);
                            g.DrawLine(toothPen, x1, y1, x2, y2);
                        }
                        g.FillEllipse(gearBrush, cx - innerR, cy - innerR, innerR * 2f, innerR * 2f);
                    }
                    float holeR = s * 0.12f;
                    using (var holeBrush = new SolidBrush(Color.FromArgb(244, 246, 250)))
                    using (var holePen = new Pen(Color.FromArgb(51, 65, 85), Math.Max(1f, s * 0.03f)))
                    {
                        g.FillEllipse(holeBrush, cx - holeR, cy - holeR, holeR * 2f, holeR * 2f);
                        g.DrawEllipse(holePen, cx - holeR, cy - holeR, holeR * 2f, holeR * 2f);
                    }
                }
            }
            return bmp;
        }

        private sealed class KeyKeyToolbarPanel : Panel
        {
            public KeyKeyToolbarPanel()
            {
                DoubleBuffered = true;
                ResizeRedraw = true;
            }

            protected override void OnPaint(PaintEventArgs e)
            {
                base.OnPaint(e);
                var rect = ClientRectangle;
                if (rect.Width <= 0 || rect.Height <= 0) return;
                using (var br = new LinearGradientBrush(
                    new Point(0, 0), new Point(0, rect.Height),
                    Color.FromArgb(250, 251, 253), Color.FromArgb(236, 240, 246)))
                {
                    e.Graphics.FillRectangle(br, rect);
                }
                using (var pen = new Pen(Color.FromArgb(208, 215, 226)))
                {
                    e.Graphics.DrawLine(pen, 0, rect.Height - 1, rect.Width, rect.Height - 1);
                }
            }
        }

        private sealed class ToolbarTabButton : Control
        {
            private Bitmap _icon;
            private readonly Func<float> _getDpiScale;
            private bool _selected;
            private bool _hovered;

            public bool Selected
            {
                get { return _selected; }
                set { if (_selected != value) { _selected = value; Invalidate(); } }
            }

            public ToolbarTabButton(string label, Bitmap icon, Func<float> getDpiScale = null)
            {
                Text = label;
                _icon = icon;
                _getDpiScale = getDpiScale;
                DoubleBuffered = true;
                ResizeRedraw = true;
                Cursor = Cursors.Hand;
                TabStop = true;
                SetStyle(ControlStyles.SupportsTransparentBackColor | ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);
                BackColor = Color.Transparent;
            }

            public void SetIcon(Bitmap icon)
            {
                _icon = icon;
                Invalidate();
            }

            protected override bool IsInputKey(Keys keyData)
            {
                Keys keyCode = keyData & Keys.KeyCode;
                if (keyCode == Keys.Left || keyCode == Keys.Right)
                {
                    return true;
                }
                return base.IsInputKey(keyData);
            }

            internal bool AcceptsInputKeyForTest(Keys keyData)
            {
                return IsInputKey(keyData);
            }

            protected override void OnMouseEnter(EventArgs e) { _hovered = true; Invalidate(); base.OnMouseEnter(e); }
            protected override void OnMouseLeave(EventArgs e) { _hovered = false; Invalidate(); base.OnMouseLeave(e); }

            protected override void OnPaint(PaintEventArgs e)
            {
                Graphics g = e.Graphics;
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

                Rectangle r = ClientRectangle;
                float dpi = _getDpiScale != null ? Math.Max(1f, Math.Min(3f, _getDpiScale())) : WinFormsDpiHelper.GetDpiScale(this);
                var pill = new RectangleF(3f * dpi, 4f * dpi, Math.Max(1f, r.Width - 6f * dpi), Math.Max(1f, r.Height - 8f * dpi));
                if (_selected)
                {
                    using (GraphicsPath p = CreateRoundedPath(pill, 7f * dpi))
                    using (var br = new LinearGradientBrush(new PointF(pill.Left, pill.Top), new PointF(pill.Left, pill.Bottom),
                        Color.FromArgb(228, 238, 253), Color.FromArgb(207, 225, 250)))
                    using (var pen = new Pen(Color.FromArgb(147, 184, 238)))
                    {
                        g.FillPath(br, p);
                        g.DrawPath(pen, p);
                    }
                }
                else if (_hovered)
                {
                    using (GraphicsPath p = CreateRoundedPath(pill, 7f * dpi))
                    using (var br = new SolidBrush(Color.FromArgb(110, 224, 232, 244)))
                    {
                        g.FillPath(br, p);
                    }
                }

                Color fgColor = _selected ? Color.FromArgb(30, 58, 138) : Color.FromArgb(45, 55, 72);
                using (var font = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", 8.5f, dpi, _selected ? FontStyle.Bold : FontStyle.Regular))
                {
                    Size measured = TextRenderer.MeasureText(Text ?? string.Empty, font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                    float labelH = Math.Max(15f * dpi, measured.Height + 2f * dpi);
                    float gap = 2f * dpi;
                    int nativeSz = _icon != null ? _icon.Width : (int)Math.Round(32f * dpi);
                    int maxAvail = Math.Max(16, Math.Min(r.Width - (int)Math.Round(12f * dpi), r.Height - (int)Math.Ceiling(labelH + gap + 12f * dpi)));
                    int iconSz = Math.Min(nativeSz, maxAvail);
                    float totalH = iconSz + gap + labelH;
                    int iy = Math.Max((int)Math.Ceiling(pill.Top + 3f * dpi), (int)Math.Round((r.Height - totalH) * 0.5f));
                    int ix = (r.Width - iconSz) / 2;
                    if (_icon != null)
                    {
                        if (iconSz == _icon.Width && iconSz == _icon.Height)
                        {
                            g.InterpolationMode = InterpolationMode.NearestNeighbor;
                            g.DrawImageUnscaled(_icon, ix, iy);
                        }
                        else
                        {
                            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                            g.DrawImage(_icon, new Rectangle(ix, iy, iconSz, iconSz));
                        }
                    }

                    var textRect = new Rectangle(
                        (int)Math.Round(3f * dpi),
                        (int)Math.Round(iy + iconSz + gap),
                        Math.Max(1, r.Width - (int)Math.Round(6f * dpi)),
                        (int)Math.Ceiling(labelH));
                    TextRenderer.DrawText(
                        g,
                        Text ?? string.Empty,
                        font,
                        textRect,
                        fgColor,
                        TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
                }
            }
        }

        private sealed class CandidatePreviewPanel : Panel
        {
            public Func<string> GetThemeMode;
            public Func<bool> GetHorizontal;
            public Func<int> GetFontSize;
            public Func<float> GetDpiScale;
            public Func<string> GetHighlightColor;
            public Func<string> GetBackgroundColor;
            public Func<string> GetTextColor;

            public CandidatePreviewPanel()
            {
                DoubleBuffered = true;
                ResizeRedraw = true;
            }

            private static bool TryParseNamedColor(string name, out Color color)
            {
                return PreferencesForm.TryParseCandidateColorValue(name, out color);
            }

            private static bool IsWindowsAppDarkMode()
            {
                try
                {
                    using (RegistryKey key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", false))
                    {
                        if (key != null)
                        {
                            object val = key.GetValue("AppsUseLightTheme");
                            if (val is int)
                            {
                                return ((int)val) == 0;
                            }
                        }
                    }
                }
                catch
                {
                }
                return false;
            }

            protected override void OnPaint(PaintEventArgs e)
            {
                base.OnPaint(e);
                Graphics g = e.Graphics;
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

                string theme = GetThemeMode != null ? GetThemeMode() : "Auto";
                bool horiz = GetHorizontal != null && GetHorizontal();
                int fontPt = GetFontSize != null ? Math.Max(11, Math.Min(24, GetFontSize())) : 14;

                bool classic = string.Equals(theme, "Classic", StringComparison.OrdinalIgnoreCase);
                bool autoDark = string.Equals(theme, "Auto", StringComparison.OrdinalIgnoreCase) && IsWindowsAppDarkMode();
                bool dark = classic || string.Equals(theme, "Dark", StringComparison.OrdinalIgnoreCase) || autoDark;

                Color cardBg = classic ? Color.FromArgb(28, 25, 36) : (dark ? Color.FromArgb(38, 38, 41) : Color.FromArgb(250, 250, 252));
                Color border = classic ? Color.FromArgb(125, 64, 173) : (dark ? Color.FromArgb(72, 72, 78) : Color.FromArgb(209, 213, 219));
                Color hlBg = classic ? Color.FromArgb(115, 54, 166) : (dark ? Color.FromArgb(61, 69, 84) : Color.FromArgb(230, 240, 252));
                Color txt = dark ? Color.FromArgb(245, 245, 248) : Color.FromArgb(25, 25, 30);
                Color sub = classic ? Color.FromArgb(194, 184, 214) : (dark ? Color.FromArgb(173, 173, 184) : Color.FromArgb(107, 114, 128));
                Color badgeBg = dark ? Color.FromArgb(58, 58, 66) : Color.FromArgb(228, 232, 238);

                Color custom;
                if (GetBackgroundColor != null && TryParseNamedColor(GetBackgroundColor(), out custom))
                {
                    cardBg = custom;
                    double luma = (0.299 * custom.R + 0.587 * custom.G + 0.114 * custom.B) / 255.0;
                    bool customDark = (luma < 0.5);
                    if (customDark != dark)
                    {
                        dark = customDark;
                        border = dark ? Color.FromArgb(72, 72, 78) : Color.FromArgb(209, 213, 219);
                        hlBg = dark ? Color.FromArgb(61, 69, 84) : Color.FromArgb(230, 240, 252);
                        txt = dark ? Color.FromArgb(245, 245, 248) : Color.FromArgb(25, 25, 30);
                        sub = dark ? Color.FromArgb(173, 173, 184) : Color.FromArgb(107, 114, 128);
                        badgeBg = dark ? Color.FromArgb(58, 58, 66) : Color.FromArgb(228, 232, 238);
                    }
                }
                if (GetHighlightColor != null && TryParseNamedColor(GetHighlightColor(), out custom))
                {
                    hlBg = custom;
                }
                if (GetTextColor != null && TryParseNamedColor(GetTextColor(), out custom))
                {
                    txt = custom;
                }

                g.Clear(Color.FromArgb(241, 245, 249));
                string[] items = new[] { "唔該晒", "唔該", "唔好意思" };
                float dpi = GetDpiScale != null ? Math.Max(1f, Math.Min(3f, GetDpiScale())) : WinFormsDpiHelper.GetDpiScale(this);
                float padX = 12f * dpi;
                float padY = 6f * dpi;
                float availW = Math.Max(120f * dpi, Width - padX * 2f);
                float availH = Math.Max(64f * dpi, Height - padY * 2f);

                float drawPt = Math.Min(18f, fontPt);
                float rowH = 26f * dpi;
                float footerH = 18f * dpi;
                float keyW = 18f * dpi;
                float pageW = 36f * dpi;
                float boxW = 196f * dpi;
                float boxH = 100f * dpi;
                float[] itemPillW = new float[items.Length];

                using (var footerFont = WinFormsDpiHelper.CreateFont("Segoe UI", 8.5f, dpi, FontStyle.Regular))
                using (var sfMeasure = new StringFormat(StringFormat.GenericTypographic) { FormatFlags = StringFormatFlags.NoWrap })
                {
                    footerH = Math.Max(16f * dpi, (float)Math.Ceiling(footerFont.GetHeight(g) + 4f * dpi));
                    pageW = (float)Math.Ceiling(g.MeasureString("(1/2)", footerFont, PointF.Empty, sfMeasure).Width + 10f * dpi);
                    float vertFooterW = (float)Math.Ceiling(g.MeasureString("(1/2)  ▲ ▼", footerFont, PointF.Empty, sfMeasure).Width + 18f * dpi);

                    while (drawPt >= 9f)
                    {
                        using (var testCand = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", drawPt, dpi, FontStyle.Regular))
                        using (var testKey = WinFormsDpiHelper.CreateFont("Segoe UI", Math.Max(8.5f, drawPt * 0.78f), dpi, FontStyle.Bold))
                        {
                            rowH = Math.Max(24f * dpi, (float)Math.Ceiling(testCand.GetHeight(g) + 6f * dpi));
                            keyW = Math.Max(18f * dpi, (float)Math.Ceiling(g.MeasureString("0", testKey, PointF.Empty, sfMeasure).Width + 8f * dpi));
                            float sumRowW = 10f * dpi;
                            float maxVertRowW = 0f;
                            for (int i = 0; i < items.Length; ++i)
                            {
                                float tw = (float)Math.Ceiling(g.MeasureString(items[i], testCand, PointF.Empty, sfMeasure).Width + 4f * dpi);
                                itemPillW[i] = 10f * dpi + keyW + 5f * dpi + tw + 8f * dpi;
                                sumRowW += itemPillW[i] + (i + 1 < items.Length ? 6f * dpi : 0f);
                                float vw = 12f * dpi + keyW + 8f * dpi + tw + 12f * dpi;
                                if (vw > maxVertRowW) maxVertRowW = vw;
                            }

                            if (horiz)
                            {
                                boxW = sumRowW + 8f * dpi + pageW + 8f * dpi;
                                boxH = rowH + 16f * dpi;
                            }
                            else
                            {
                                boxW = Math.Max(184f * dpi, Math.Max(maxVertRowW + 16f * dpi, vertFooterW + 20f * dpi));
                                boxH = 8f * dpi + items.Length * rowH + 4f * dpi + footerH + 6f * dpi;
                            }

                            if (boxW <= availW && boxH <= availH)
                            {
                                break;
                            }
                        }
                        drawPt -= 1f;
                    }

                    boxW = Math.Min(availW, boxW);
                    boxH = Math.Min(availH, boxH);

                    using (var candFont = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", Math.Max(9f, drawPt), dpi, FontStyle.Regular))
                    using (var keyFont = WinFormsDpiHelper.CreateFont("Segoe UI", Math.Max(8.5f, Math.Max(9f, drawPt) * 0.78f), dpi, FontStyle.Bold))
                    using (var hlBr = new SolidBrush(hlBg))
                    using (var badgeBr = new SolidBrush(badgeBg))
                    using (var txtBr = new SolidBrush(txt))
                    using (var subBr = new SolidBrush(sub))
                    using (var sf = new StringFormat { LineAlignment = StringAlignment.Center, Trimming = StringTrimming.EllipsisCharacter, FormatFlags = StringFormatFlags.NoWrap })
                    using (var sfCenter = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center, FormatFlags = StringFormatFlags.NoWrap })
                    using (var sfRight = new StringFormat { Alignment = StringAlignment.Far, LineAlignment = StringAlignment.Center, FormatFlags = StringFormatFlags.NoWrap })
                    {
                        float bx = padX;
                        float by = Math.Max(padY, (Height - boxH) * 0.5f);
                        var box = new RectangleF(bx, by, boxW, boxH);

                        using (GraphicsPath bp = CreateRoundedPath(box, 8f * dpi))
                        using (var bgBr = new SolidBrush(cardBg))
                        using (var bdPen = new Pen(border, Math.Max(1f, 1.2f * dpi)))
                        {
                            g.FillPath(bgBr, bp);
                            g.DrawPath(bdPen, bp);
                        }

                        if (horiz)
                        {
                            float curX = bx + 10f * dpi;
                            float cy = by + (boxH - rowH) * 0.5f;
                            float maxItemsRight = bx + boxW - pageW - 10f * dpi;
                            for (int i = 0; i < items.Length; ++i)
                            {
                                float pillW = itemPillW[i];
                                if (curX + pillW > maxItemsRight && i > 0)
                                {
                                    break;
                                }
                                float drawW = Math.Min(pillW, Math.Max(24f * dpi, maxItemsRight - curX));
                                var ir = new RectangleF(curX, cy, drawW, rowH);
                                bool sel = (i == 0);
                                if (sel)
                                {
                                    using (GraphicsPath hp = CreateRoundedPath(ir, 5f * dpi))
                                        g.FillPath(hlBr, hp);
                                }
                                var badgeR = new RectangleF(ir.Left + 5f * dpi, ir.Top + 3f * dpi, keyW, Math.Max(12f * dpi, ir.Height - 6f * dpi));
                                using (GraphicsPath kb = CreateRoundedPath(badgeR, 3.5f * dpi))
                                    g.FillPath(badgeBr, kb);
                                g.DrawString((i + 1).ToString(), keyFont, sel ? txtBr : subBr, badgeR, sfCenter);
                                float textX = badgeR.Right + 5f * dpi;
                                g.DrawString(items[i], candFont, txtBr, new RectangleF(textX, ir.Top, Math.Max(8f, ir.Right - textX - 4f * dpi), ir.Height), sf);
                                curX += drawW + 6f * dpi;
                            }
                            g.DrawString("(1/2)", footerFont, subBr, new RectangleF(bx + boxW - pageW - 8f * dpi, cy, pageW, rowH), sfRight);
                        }
                        else
                        {
                            float topY = by + 6f * dpi;
                            float effRowH = Math.Min(rowH, Math.Max(18f * dpi, (boxH - footerH - 14f * dpi) / items.Length));
                            for (int i = 0; i < items.Length; ++i)
                            {
                                var ir = new RectangleF(bx + 8f * dpi, topY + i * effRowH, boxW - 16f * dpi, Math.Max(16f * dpi, effRowH - 2f * dpi));
                                bool sel = (i == 0);
                                if (sel)
                                {
                                    using (GraphicsPath hp = CreateRoundedPath(ir, 5f * dpi))
                                        g.FillPath(hlBr, hp);
                                }
                                var badgeR = new RectangleF(ir.Left + 5f * dpi, ir.Top + 2f * dpi, keyW, Math.Max(12f * dpi, ir.Height - 4f * dpi));
                                using (GraphicsPath kb = CreateRoundedPath(badgeR, 3.5f * dpi))
                                    g.FillPath(badgeBr, kb);
                                g.DrawString((i + 1).ToString(), keyFont, sel ? txtBr : subBr, badgeR, sfCenter);
                                float textX = badgeR.Right + 7f * dpi;
                                g.DrawString(items[i], candFont, txtBr, new RectangleF(textX, ir.Top, Math.Max(8f, ir.Right - textX - 6f * dpi), ir.Height), sf);
                            }
                            float footerY = Math.Max(topY + items.Length * effRowH + 2f * dpi, by + boxH - footerH - 4f * dpi);
                            g.DrawString("(1/2)  ▲ ▼", footerFont, subBr, new RectangleF(bx + 12f * dpi, footerY, boxW - 24f * dpi, footerH), sf);
                        }
                    }
                }
            }
        }

        private sealed class ColorSwatchButton : Control
        {
            private readonly Func<string> _getColorKey;
            private readonly Func<string> _getAutoLabel;
            private readonly Func<float> _getDpiScale;
            private bool _hovered;

            public ColorSwatchButton(Func<string> getColorKey, Func<string> getAutoLabel, Func<float> getDpiScale)
            {
                _getColorKey = getColorKey;
                _getAutoLabel = getAutoLabel;
                _getDpiScale = getDpiScale;
                DoubleBuffered = true;
                ResizeRedraw = true;
                Cursor = Cursors.Hand;
                TabStop = true;
                SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.Selectable, true);
            }

            protected override void OnMouseEnter(EventArgs e) { _hovered = true; Invalidate(); base.OnMouseEnter(e); }
            protected override void OnMouseLeave(EventArgs e) { _hovered = false; Invalidate(); base.OnMouseLeave(e); }
            protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
            protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
            internal bool AcceptsInputKeyForTest(Keys keyData)
            {
                return IsInputKey(keyData);
            }

            protected override bool IsInputKey(Keys keyData)
            {
                if ((keyData & Keys.KeyCode) == Keys.Enter && (keyData & (Keys.Control | Keys.Alt)) == Keys.None)
                {
                    return true;
                }
                return base.IsInputKey(keyData);
            }

            protected override void OnKeyDown(KeyEventArgs e)
            {
                if (!e.Control && !e.Alt && (e.KeyCode == Keys.Space || e.KeyCode == Keys.Enter))
                {
                    OnClick(EventArgs.Empty);
                    e.Handled = true;
                    e.SuppressKeyPress = true;
                    return;
                }
                base.OnKeyDown(e);
            }

            protected override void OnPaint(PaintEventArgs e)
            {
                Graphics g = e.Graphics;
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;
                float dpi = _getDpiScale != null ? Math.Max(1f, Math.Min(3f, _getDpiScale())) : WinFormsDpiHelper.GetDpiScale(this);
                var rect = new RectangleF(1f, 1f, Math.Max(2f, Width - 2.5f), Math.Max(2f, Height - 2.5f));
                Color borderColor = Focused
                    ? Color.FromArgb(59, 130, 246)
                    : (_hovered ? Color.FromArgb(100, 116, 139) : Color.FromArgb(148, 163, 184));

                string rawKey = _getColorKey != null ? _getColorKey() : string.Empty;
                Color parsed;
                bool hasExplicit = TryParseCandidateColorValue(rawKey, out parsed);
                using (GraphicsPath path = CreateRoundedPath(rect, 4f * dpi))
                {
                    if (hasExplicit)
                    {
                        using (var br = new SolidBrush(parsed))
                            g.FillPath(br, path);
                    }
                    else
                    {
                        using (var br = new SolidBrush(_hovered ? Color.FromArgb(241, 245, 249) : Color.FromArgb(248, 250, 252)))
                            g.FillPath(br, path);
                        string autoTxt = _getAutoLabel != null ? _getAutoLabel() : "Auto";
                        using (var font = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", 8.0f, dpi, FontStyle.Regular))
                        {
                            TextRenderer.DrawText(
                                g,
                                autoTxt,
                                font,
                                new Rectangle(2, 1, Math.Max(1, Width - 4), Math.Max(1, Height - 2)),
                                Color.FromArgb(71, 85, 105),
                                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
                        }
                    }
                    using (var pen = new Pen(borderColor, Focused ? Math.Max(1.5f, 1.5f * dpi) : 1f))
                        g.DrawPath(pen, path);
                }
            }
        }

        private void SelectPage(Panel page)
        {
            if (page == null || page == _activePage) return;
            if (_activePage == _tabMixedAndTables)
            {
                CommitActiveGenericControlsToDoc();
            }
            _activePage = page;
            for (int i = 0; i < _pages.Count; ++i)
            {
                bool isTarget = (_pages[i] == page);
                if (isTarget)
                {
                    bool wasHidden = !_pages[i].Visible;
                    _pages[i].Visible = true;
                    if (_activeLayoutBatch == null && wasHidden)
                    {
                        _pages[i].PerformLayout();
                    }
                }
                else if (_pages[i].Visible)
                {
                    _pages[i].Visible = false;
                }
                if (i < _toolbarButtons.Count)
                {
                    _toolbarButtons[i].Selected = isTarget;
                }
            }
            if (page == _tabMixedAndTables)
            {
                LoadSelectedGenericPane();
            }
            else if (page == _tabPhrases)
            {
                EnsurePhraseGridLoaded();
                if (_activeLayoutBatch == null && _phraseGrid != null && !_phraseGrid.IsDisposed)
                {
                    _phraseGrid.PerformLayout();
                }
            }
            else if (page == _tabSnippets)
            {
                EnsureSnippetsPopulated();
            }
            else if (page == _tabAppearance && _previewPanel != null)
            {
                _previewPanel.Invalidate();
            }
            else if (page == _tabAbout)
            {
                EnsureAboutEmblemLoaded();
            }
        }

        private void MarkDirty()
        {
            if (_suppressDirty || _loadingGenericPane || _loadingSnippetPane || _populatingModules)
            {
                return;
            }
            _isDirty = true;
            if (_btnApply != null)
            {
                _btnApply.Enabled = true;
            }
            if (_lblApplyFeedback != null && _lblApplyFeedback.Visible)
            {
                _lblApplyFeedback.Visible = false;
                if (_applyFeedbackTimer != null) _applyFeedbackTimer.Stop();
            }
        }

        private void ClearDirty()
        {
            _isDirty = false;
            if (_btnApply != null)
            {
                _btnApply.Enabled = false;
            }
        }

        private void ShowApplyFeedbackPulse()
        {
            if (_lblApplyFeedback == null || _lblApplyFeedback.IsDisposed) return;
            _lblApplyFeedback.Visible = true;
            if (_applyFeedbackTimer == null)
            {
                _applyFeedbackTimer = new System.Windows.Forms.Timer { Interval = 2500 };
                _applyFeedbackTimer.Tick += (s, e) =>
                {
                    if (_applyFeedbackTimer != null) _applyFeedbackTimer.Stop();
                    if (_lblApplyFeedback != null && !_lblApplyFeedback.IsDisposed)
                    {
                        _lblApplyFeedback.Visible = false;
                    }
                };
            }
            _applyFeedbackTimer.Stop();
            _applyFeedbackTimer.Start();
        }

        private void ToggleSandboxDrawer(bool? forceExpanded = null)
        {
            bool next = forceExpanded.HasValue ? forceExpanded.Value : !_sandboxDrawerExpanded;
            _sandboxDrawerExpanded = next;
            if (_pnlSandboxDrawer != null && !_pnlSandboxDrawer.IsDisposed)
            {
                _pnlSandboxDrawer.Visible = next;
            }
            if (_btnToggleSandbox != null && !_btnToggleSandbox.IsDisposed)
            {
                _btnToggleSandbox.Text = next
                    ? T("試打區 ▴", "试打区 ▴", "Sandbox ▴")
                    : T("試打區 ▾", "试打区 ▾", "Sandbox ▾");
            }
            if (next && _txtLiveSandbox != null && !_txtLiveSandbox.IsDisposed && Visible && !WinFormsDpiHelper.IsOffScreenLayoutTestActive)
            {
                _txtLiveSandbox.Focus();
            }
        }

        private void WireDirtyHandlers()
        {
            WireDirtyRecursive(this);
        }

        private void WireDirtyRecursive(Control root)
        {
            foreach (Control c in root.Controls)
            {
                if (c == _txtNewPhrase || c == _txtNewReading || c == _txtPhraseFilter || c == _cmbPhraseReadingMode ||
                    c == _txtLiveSandbox || c == _txtNewSnippetCategory || c == _txtNewSnippetItem ||
                    c == _lstGenericModules || c == _lstSnippetCategories || c == _lstSnippetItems ||
                    c == _chkModules ||
                    c == _cmbHighlightColor || c == _cmbCandBgColor || c == _cmbCandTextColor ||
                    c == _rbPhoneticPinyin || c == _rbPhoneticSmartBpmf || c == _rbPhoneticTradBpmf ||
                    c == _rbGenComposeLive || c == _rbGenComposeManual)
                {
                    continue;
                }
                if (c is CheckBox) ((CheckBox)c).CheckedChanged += (s, e) => MarkDirty();
                else if (c is ComboBox) ((ComboBox)c).SelectedIndexChanged += (s, e) => MarkDirty();
                else if (c is NumericUpDown) ((NumericUpDown)c).ValueChanged += (s, e) => MarkDirty();
                else if (c is TextBox) ((TextBox)c).TextChanged += (s, e) => MarkDirty();
                else if (c is CheckedListBox) ((CheckedListBox)c).ItemCheck += (s, e) => MarkDirty();

                if (c.HasChildren)
                {
                    WireDirtyRecursive(c);
                }
            }
        }

        private void InitializeUi(bool isRebuild = false)
        {
            _dpiScale = GetDpiScale();
            string appVer = UpdateChecker.GetCurrentVersion();
            Text = T(
                "KeyKey \u504F\u597D\u8A2D\u5B9A (v" + appVer + ")",
                "KeyKey \u504F\u597D\u8BBE\u7F6E (v" + appVer + ")",
                "KeyKey Preferences (v" + appVer + ")");
            Font = F(9.5f);
            MinimumSize = WinFormsDpiHelper.ClampToWorkingArea(SSize(840, 620), _dpiScale, _testDpiScale.HasValue);
            if (!isRebuild)
            {
                _appIcon = TryExtractAppIcon();
                if (_appIcon != null)
                {
                    Icon = _appIcon;
                }
                AutoScaleMode = AutoScaleMode.None;
                Size = WinFormsDpiHelper.ClampToWorkingArea(SSize(880, 690), _dpiScale, _testDpiScale.HasValue);
                StartPosition = FormStartPosition.CenterScreen;
                BackColor = Color.FromArgb(248, 250, 252);
                AllowDrop = true;
                DragEnter += OnFormDragEnter;
                DragDrop += OnFormDragDrop;
            }
            else if (Width < MinimumSize.Width || Height < MinimumSize.Height)
            {
                Size = new Size(Math.Max(Width, MinimumSize.Width), Math.Max(Height, MinimumSize.Height));
            }

            var root = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                RowCount = 4,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            root.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            root.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            root.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            root.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            root.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            // Authentic KeyKey 8-tab top icon-toolbar strip (Per-Monitor DPI scaled)
            int iconPx = Math.Max(32, Math.Min(64, S(32)));
            int stripH = S(76);
            _toolbarStrip = SuspendBox(new KeyKeyToolbarPanel
            {
                Dock = DockStyle.Top,
                Height = stripH,
                Padding = SPad(6, 0, 6, 0)
            });

            var toolbarGrid = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 8,
                RowCount = 1,
                BackColor = Color.Transparent,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });

            _tabGeneral = BuildGeneralTab();
            _tabCantonese = BuildCantoneseTab();
            _tabMixedAndTables = BuildMixedAndTablesTab();
            _tabPhonetic = BuildPhoneticTab();
            _tabPhrases = BuildPhrasesTab();
            _tabSnippets = BuildSnippetsTab();
            _tabAppearance = BuildAppearanceTab();
            _tabAbout = BuildAboutTab();

            var navSpecs = new[]
            {
                Tuple.Create(0, T("一般", "常规", "General"), _tabGeneral),
                Tuple.Create(1, T("智慧粵語", "智慧粤语", "Smart Cantonese"), _tabCantonese),
                Tuple.Create(3, T("混合與碼表", "混合与码表", "Mixed & Tables"), _tabMixedAndTables),
                Tuple.Create(2, T("拼音／注音", "拼音／注音", "Pinyin / Phonetic"), _tabPhonetic),
                Tuple.Create(5, T("個人詞庫", "个人词库", "Phrases"), _tabPhrases),
                Tuple.Create(6, T("符號常用", "符号常用", "Snippets"), _tabSnippets),
                Tuple.Create(7, T("外觀與提示", "外观与提示", "Appearance"), _tabAppearance),
                Tuple.Create(8, T("關於", "关于", "About"), _tabAbout)
            };
            using (Font tabMeasureFont = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", 8.5f, _dpiScale, FontStyle.Bold))
            {
                for (int i = 0; i < navSpecs.Length; ++i)
                {
                    Size tabSz = TextRenderer.MeasureText(navSpecs[i].Item2, tabMeasureFont, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                    float weight = Math.Max(S(56), tabSz.Width + S(14));
                    toolbarGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, weight));
                }
            }
            toolbarGrid.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));

            _pageHost = SuspendBox(new Panel
            {
                Dock = DockStyle.Fill,
                BackColor = Color.FromArgb(248, 250, 252),
                Padding = SPad(10, 8, 10, 4)
            });

            for (int i = 0; i < navSpecs.Length; ++i)
            {
                int idx = i;
                Panel pg = navSpecs[i].Item3;
                pg.Dock = DockStyle.Fill;
                pg.Visible = false;
                pg.BackColor = Color.FromArgb(248, 250, 252);
                _pages.Add(pg);
                _pageHost.Controls.Add(pg);

                _toolbarIconIds.Add(navSpecs[i].Item1);
                Bitmap ico = RenderToolbarIcon(navSpecs[i].Item1, iconPx);
                _toolbarIcons.Add(ico);
                var btn = new ToolbarTabButton(navSpecs[i].Item2, ico, () => _dpiScale) { Dock = DockStyle.Fill, Margin = new Padding(0) };
                btn.Click += (s, e) => SelectPage(_pages[idx]);
                btn.KeyDown += (s, e) =>
                {
                    if (e.KeyCode == Keys.Right) { SelectPage(_pages[(idx + 1) % _pages.Count]); _toolbarButtons[(idx + 1) % _pages.Count].Focus(); e.Handled = true; }
                    else if (e.KeyCode == Keys.Left) { int prev = (idx + _pages.Count - 1) % _pages.Count; SelectPage(_pages[prev]); _toolbarButtons[prev].Focus(); e.Handled = true; }
                };
                _toolbarButtons.Add(btn);
                toolbarGrid.Controls.Add(btn, i, 0);
            }

            _toolbarStrip.Controls.Add(toolbarGrid);
            root.Controls.Add(_toolbarStrip, 0, 0);
            root.Controls.Add(_pageHost, 0, 1);

            // Global collapsible Live Typing Sandbox drawer (accessible from any tab)
            _pnlSandboxDrawer = SuspendBox(new Panel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                BackColor = Color.FromArgb(244, 247, 251),
                Padding = SPad(14, 6, 14, 6),
                Visible = _sandboxDrawerExpanded
            });
            _pnlSandboxDrawer.Paint += (s, e) =>
            {
                using (var pen = new Pen(Color.FromArgb(216, 222, 232)))
                    e.Graphics.DrawLine(pen, 0, 0, _pnlSandboxDrawer.Width, 0);
            };
            var sandboxLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 2,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            sandboxLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            sandboxLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            sandboxLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            sandboxLayout.Controls.Add(new Label
            {
                Text = T("即時試打測試區（按 Win + Space 切換至 KeyKey，點「套用」後立即測試最新設定）", "实时试打测试区（按 Win + Space 切换至 KeyKey，点“应用”后立即测试最新设置）", "Live Typing Sandbox (Press Win + Space for KeyKey; click Apply to test changes immediately)"),
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 4)
            }, 0, 0);
            _txtLiveSandbox = new TextBox
            {
                Dock = DockStyle.Top,
                Multiline = true,
                AcceptsReturn = true,
                ScrollBars = ScrollBars.Vertical,
                Height = S(52),
                Font = F(11f),
                Text = string.Empty
            };
            sandboxLayout.Controls.Add(_txtLiveSandbox, 0, 1);
            _pnlSandboxDrawer.Controls.Add(sandboxLayout);
            root.Controls.Add(_pnlSandboxDrawer, 0, 2);

            var footerBorder = SuspendBox(new Panel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                BackColor = Color.FromArgb(242, 245, 249),
                Padding = SPad(14, 8, 14, 10)
            });
            footerBorder.Paint += (s, e) =>
            {
                using (var pen = new Pen(Color.FromArgb(216, 222, 232)))
                    e.Graphics.DrawLine(pen, 0, 0, footerBorder.Width, 0);
            };

            var footerGrid = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 2,
                RowCount = 1,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            footerGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            footerGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            footerGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            var leftBtnRow = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                FlowDirection = FlowDirection.LeftToRight,
                AutoSize = true,
                WrapContents = false,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            _btnRestoreDefaults = new Button
            {
                Text = T("還原預設值...", "还原默认值...", "Restore Defaults..."),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(104, 30),
                Padding = SPad(8, 2, 8, 2),
                Margin = SPad(0, 0, 6, 0)
            };
            _btnRestoreDefaults.Click += (s, e) => ConfirmAndRestoreDefaults();

            _btnToggleSandbox = new Button
            {
                Text = _sandboxDrawerExpanded
                    ? T("試打區 ▴", "试打区 ▴", "Sandbox ▴")
                    : T("試打區 ▾", "试打区 ▾", "Sandbox ▾"),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(84, 30),
                Padding = SPad(8, 2, 8, 2),
                Margin = new Padding(0)
            };
            _btnToggleSandbox.Click += (s, e) => ToggleSandboxDrawer();
            leftBtnRow.Controls.Add(_btnRestoreDefaults);
            leftBtnRow.Controls.Add(_btnToggleSandbox);
            footerGrid.Controls.Add(leftBtnRow, 0, 0);

            var btnRow = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                FlowDirection = FlowDirection.RightToLeft,
                AutoSize = true,
                WrapContents = false,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });

            _btnApply = new Button { Text = T("套用(&A)", "应用(&A)", "&Apply"), AutoSize = true, MinimumSize = SSize(84, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0), Enabled = false };
            _btnCancel = new Button { Text = T("取消(&C)", "取消(&C)", "&Cancel"), AutoSize = true, MinimumSize = SSize(84, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0), DialogResult = DialogResult.Cancel };
            _btnOk = new Button { Text = T("確定(&O)", "确定(&O)", "&OK"), AutoSize = true, MinimumSize = SSize(84, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0), DialogResult = DialogResult.OK };
            _lblApplyFeedback = new Label
            {
                Text = T("✓ 已套用", "✓ 已应用", "✓ Applied"),
                Font = F(9.0f, FontStyle.Bold),
                ForeColor = Color.FromArgb(22, 101, 52),
                AutoSize = true,
                UseMnemonic = false,
                Visible = false,
                Margin = SPad(0, 6, 4, 0)
            };

            _btnApply.Click += (s, e) => SaveSettings(true);
            _btnOk.Click += (s, e) => { SaveSettings(false); Close(); };
            _btnCancel.Click += (s, e) => Close();

            btnRow.Controls.Add(_btnApply);
            btnRow.Controls.Add(_btnCancel);
            btnRow.Controls.Add(_btnOk);
            btnRow.Controls.Add(_lblApplyFeedback);
            footerGrid.Controls.Add(btnRow, 1, 0);
            footerBorder.Controls.Add(footerGrid);
            root.Controls.Add(footerBorder, 0, 3);

            AcceptButton = _btnOk;
            CancelButton = _btnCancel;
            Controls.Add(root);
        }

        private void FitModuleListExactRows()
        {
            if (_chkModules == null || _chkModules.IsDisposed) return;
            int itemH = Math.Max(S(18), _chkModules.ItemHeight);
            int borderH = SystemInformation.Border3DSize.Height * 2;
            _chkModules.Height = itemH * 5 + borderH;
        }

        private void FitAllComboBoxes(Graphics measureGraphics = null)
        {
            Graphics ownedGraphics = measureGraphics == null ? Graphics.FromHwnd(IntPtr.Zero) : null;
            try
            {
                Graphics g = measureGraphics ?? ownedGraphics;
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPrimaryIm, _dpiScale, 260, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbUiLang, _dpiScale, 200, 360, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbAlphaToggleKey, _dpiScale, 260, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbInitialMode, _dpiScale, 200, 360, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbAssociatedPhraseMode, _dpiScale, 220, 420, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbOneKeyTrigger, _dpiScale, 240, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbSimpToggleKey, _dpiScale, 200, 360, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbRepeatCommitKey, _dpiScale, 200, 360, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbReverseLookup, _dpiScale, 260, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCantoScheme, _dpiScale, 260, 420, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCantoSelKeys, _dpiScale, 200, 340, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCantoSpaceMode, _dpiScale, 240, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCantoPunctStyle, _dpiScale, 240, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPinyinSelKeys, _dpiScale, 200, 340, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPinyinSpaceMode, _dpiScale, 240, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPinyinPunctStyle, _dpiScale, 240, 440, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbBpmfLayout, _dpiScale, 240, 420, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbTradBpmfLayout, _dpiScale, 240, 420, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbSelKeys, _dpiScale, 200, 340, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbTradSelKeys, _dpiScale, 200, 340, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbBlendedCjGen, _dpiScale, 220, 380, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbBlendedSpaceMode, _dpiScale, 220, 380, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbGenCharSet, _dpiScale, 240, 390, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbGenPunctStyle, _dpiScale, 220, 380, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbGenSpaceMode, _dpiScale, 220, 380, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCandOrientation, _dpiScale, 175, 235, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbTheme, _dpiScale, 175, 235, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbHighlightColor, _dpiScale, 130, 185, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCandBgColor, _dpiScale, 130, 185, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbCandTextColor, _dpiScale, 130, 185, Font, g);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPhraseReadingMode, _dpiScale, 96, 220, Font, g);
            }
            finally
            {
                if (ownedGraphics != null)
                {
                    ownedGraphics.Dispose();
                }
            }
        }

        private void OnFormDragEnter(object sender, DragEventArgs e)
        {
            if (e.Data != null && e.Data.GetDataPresent(DataFormats.FileDrop))
            {
                string[] files = e.Data.GetData(DataFormats.FileDrop) as string[];
                if (files != null)
                {
                    for (int i = 0; i < files.Length; ++i)
                    {
                        if (string.Equals(Path.GetExtension(files[i]), ".cin", StringComparison.OrdinalIgnoreCase))
                        {
                            e.Effect = DragDropEffects.Copy;
                            return;
                        }
                    }
                }
            }
            e.Effect = DragDropEffects.None;
        }

        private void OnFormDragDrop(object sender, DragEventArgs e)
        {
            if (e.Data == null || !e.Data.GetDataPresent(DataFormats.FileDrop)) return;
            string[] files = e.Data.GetData(DataFormats.FileDrop) as string[];
            if (files == null || files.Length == 0) return;

            bool wasDirtyBeforeCin = _isDirty;
            var importedIds = new List<string>();
            string lastImportedId = null;
            for (int i = 0; i < files.Length; ++i)
            {
                if (!string.Equals(Path.GetExtension(files[i]), ".cin", StringComparison.OrdinalIgnoreCase))
                    continue;
                CinTableInfo imported;
                if (CinHelper.InstallCinInteractive(this, _userDir, files[i], _lang, false, out imported) && imported != null)
                {
                    importedIds.Add(imported.ModuleId);
                    lastImportedId = imported.ModuleId;
                }
            }
            if (!string.IsNullOrEmpty(lastImportedId))
            {
                ApplyCinInventoryRefreshPreservingDirty(lastImportedId, importedIds, wasDirtyBeforeCin, true);
            }
        }

        private void AddRow(TableLayoutPanel grid, string labelText, Control control)
        {
            int row = grid.RowCount++;
            grid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            if (!string.IsNullOrEmpty(labelText))
            {
                var lbl = new Label
                {
                    Text = labelText,
                    AutoSize = true,
                    UseMnemonic = false,
                    Anchor = AnchorStyles.Left | AnchorStyles.Top,
                    Margin = SPad(4, 5, 12, 5)
                };
                grid.Controls.Add(lbl, 0, row);
                control.Margin = SPad(4, 3, 4, 3);
                grid.Controls.Add(control, 1, row);
            }
            else
            {
                control.Margin = SPad(4, 3, 4, 3);
                grid.SetColumnSpan(control, 2);
                grid.Controls.Add(control, 0, row);
            }
        }

        private Panel BuildGeneralTab()
        {
            var page = SuspendBox(new Panel { AutoScroll = true, Padding = SPad(8, 2, 8, 6) });
            var stack = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 3
            });
            stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            stack.Controls.Add(new Label
            {
                Text = T("一般設定", "常规设置", "General Settings"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(4, 1, 4, 4)
            }, 0, 0);

            var grpBasic = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("基本設定與語言", "基本设置与语言", "Basic && Language"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 6),
                Margin = SPad(2, 0, 2, 6)
            });
            var basicGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            basicGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            basicGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _chkModules = new CheckedListBox
            {
                CheckOnClick = true,
                Width = S(380),
                Height = S(96),
                IntegralHeight = false
            };
            _chkModules.Font = F(9.5f);
            FitModuleListExactRows();
            _chkModules.ItemCheck += OnModuleItemCheck;
            AddRow(basicGrid, T("輸入法選單管理：", "输入法菜单管理：", "Enabled Input Methods:"), _chkModules);

            int nyNoteRow = basicGrid.RowCount++;
            basicGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            basicGrid.Controls.Add(new Label
            {
                Text = T(
                    "提示：「智慧粵語」預設使用新耶魯並支援整句輸入，因此單字碼表「新耶魯（單字碼表）」預設不勾選；需要時可於上方勾選啟用。",
                    "提示：“智慧粤语”默认使用新耶鲁并支持整句输入，因此单字码表“新耶鲁（单字码表）”默认不勾选；需要时可在上方勾选启用。",
                    "Tip: Smart Cantonese already uses NewYale with continuous sentences, so NewYale (Single-Char Table) is unchecked by default."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 0, 4, 4)
            }, 1, nyNoteRow);

            _cmbPrimaryIm = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(280) };
            _cmbPrimaryIm.DisplayMember = "Value";
            AddRow(basicGrid, T("主要輸入法：", "主要输入法：", "Primary Input Method:"), _cmbPrimaryIm);

            _cmbUiLang = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbUiLang.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("zh-HK", "繁體中文"),
                new KeyValuePair<string, string>("zh-CN", "简体中文"),
                new KeyValuePair<string, string>("en", "English")
            });
            _cmbUiLang.DisplayMember = "Value";
            AddRow(basicGrid, T("介面語言：", "界面语言：", "Interface Language:"), _cmbUiLang);

            _cmbAlphaToggleKey = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(320) };
            _cmbAlphaToggleKey.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("", T("停用（使用 Windows 預設 Ctrl+Space / Win+Space）", "禁用（使用 Windows 默认 Ctrl+Space / Win+Space）", "Disabled (Windows Ctrl+Space / Win+Space)")),
                new KeyValuePair<string, string>("Shift", T("按 Shift 鍵切換中／英文", "按 Shift 键切换中／英文", "Press Shift to toggle Chinese / English")),
                new KeyValuePair<string, string>("CapsLock", T("按 Caps Lock 切換中／英文", "按 Caps Lock 切换中／英文", "Press Caps Lock to toggle Chinese / English"))
            });
            _cmbAlphaToggleKey.DisplayMember = "Value";
            _cmbAlphaToggleKey.SelectedIndexChanged += (s, e) => RefreshAlphaToggleDependentStates();
            AddRow(basicGrid, T("中／英切換鍵：", "中／英切换键：", "Chinese/EN Toggle:"), _cmbAlphaToggleKey);

            _chkShiftCommitRawAscii = new CheckBox
            {
                Text = T("組字時按 Shift 直接送出已輸入英文字母", "组字时按 Shift 直接送出已输入英文字母", "Shift while composing outputs typed English"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(4, 0, 4, 4)
            };
            int shiftCommitRow = basicGrid.RowCount++;
            basicGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            basicGrid.Controls.Add(_chkShiftCommitRawAscii, 1, shiftCommitRow);

            _cmbInitialMode = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbInitialMode.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Chinese", T("中文模式", "中文模式", "Chinese")),
                new KeyValuePair<string, string>("English", T("英文模式", "英文模式", "English"))
            });
            _cmbInitialMode.DisplayMember = "Value";
            AddRow(basicGrid, T("啟動時初始模式：", "启动时初始模式：", "Initial Input Mode:"), _cmbInitialMode);

            _lblInitialModeCapsHint = new Label
            {
                Text = T(
                    "已啟用 Caps Lock 切換中／英文：啟動模式跟隨鍵盤 Caps Lock 燈號（燈滅＝中文，燈亮＝英文），此選項暫時鎖定。",
                    "已启用 Caps Lock 切换中／英文：启动模式跟随键盘 Caps Lock 指示灯（灯灭＝中文，灯亮＝英文），此选项暂时锁定。",
                    "Caps Lock toggle is active: startup mode follows the keyboard Caps Lock state (OFF = Chinese, ON = English), so this setting is locked."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 0, 4, 4),
                Visible = false
            };
            int initialModeHintRow = basicGrid.RowCount++;
            basicGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            basicGrid.Controls.Add(_lblInitialModeCapsHint, 1, initialModeHintRow);

            var toggleGrid = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 2,
                RowCount = 2,
                Margin = SPad(0, 2, 0, 2)
            });
            toggleGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50f));
            toggleGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50f));
            toggleGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            toggleGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _chkCtrlBackslash = new CheckBox { Text = T("使用 Ctrl + \\ 切換輸入法", "使用 Ctrl + \\ 切换输入法", "Ctrl + \\ switches Input Method"), AutoSize = true, UseMnemonic = false, Margin = SPad(2, 2, 8, 2) };
            _chkSimplified = new CheckBox { Text = T("輸出簡體中文", "输出简体中文", "Output Simplified Chinese"), AutoSize = true, UseMnemonic = false, Margin = SPad(2, 2, 2, 2) };
            _chkShiftSpaceFullWidth = new CheckBox { Text = T("使用 Shift + 空白鍵切換全形／半形", "使用 Shift + 空格键切换全角／半角", "Shift + Space toggles Full / Half Width"), AutoSize = true, UseMnemonic = false, Margin = SPad(2, 2, 2, 2) };

            toggleGrid.Controls.Add(_chkCtrlBackslash, 0, 0);
            toggleGrid.Controls.Add(_chkSimplified, 1, 0);
            toggleGrid.Controls.Add(_chkShiftSpaceFullWidth, 0, 1);
            toggleGrid.SetColumnSpan(_chkShiftSpaceFullWidth, 2);
            AddRow(basicGrid, null, toggleGrid);

            _chkAssociatedPhrase = new CheckBox { Text = T("啟用聯想詞（打完一個字後自動提示後續常用詞）", "启用联想词（打完一个字后自动提示后续常用词）", "Enable Associated Phrases (suggest follow-up words)"), AutoSize = true, UseMnemonic = false };
            _chkAssociatedPhrase.CheckedChanged += (s, e) => RefreshAssociatedPhraseControlsState();
            AddRow(basicGrid, null, _chkAssociatedPhrase);

            _cmbAssociatedPhraseMode = CreateAssociatedPhraseModeCombo();
            AddRow(basicGrid, T("聯想詞庫模式：", "联想词库模式：", "Assoc. Phrase Mode:"), _cmbAssociatedPhraseMode);
            _chkAssociatedPhraseSpacePages = new CheckBox
            {
                Text = T("按空白鍵翻頁聯想詞（多頁時翻至下一頁）", "按空格键翻页联想词（多页时翻至下一页）", "Space cycles associated phrase pages (multi-page)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(basicGrid, null, _chkAssociatedPhraseSpacePages);
            AddRow(
                basicGrid,
                T("自訂聯想詞表：", "自定义联想词表：", "Custom Phrase Table:"),
                BuildCustomAssociatedPhraseRow(out _btnImportCustomAssoc, out _btnClearCustomAssoc, out _lblCustomAssocStatus));
            int assocHintRow = basicGrid.RowCount++;
            basicGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            basicGrid.Controls.Add(new Label
            {
                Text = T(
                    "支援 .txt / .tsv / .csv，每行格式：字頭<Tab>詞尾1,詞尾2（例如：我<Tab>們,國,家）",
                    "支持 .txt / .tsv / .csv，每行格式：字头<Tab>词尾1,词尾2（例如：我<Tab>们,国,家）",
                    "Supports .txt / .tsv / .csv, format: head<Tab>tail1,tail2 (e.g. 我<Tab>們,國,家)"),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 0, 4, 4)
            }, 1, assocHintRow);

            _chkEnableEnglishTranslation = new CheckBox
            {
                Text = T(
                    "啟用英譯中／粵候選（適用所有英文字母輸入法，不含注音）",
                    "启用英译中／粤候选（适用所有英文字母输入法，不含注音）",
                    "Enable English-to-Cantonese/Chinese translation (Latin IMEs)"),
                AutoSize = true,
                UseMnemonic = false
            };
            _chkEnableEnglishTranslation.CheckedChanged += (s, e) => RefreshCustomEnglishTranslationControlsState();
            AddRow(basicGrid, null, _chkEnableEnglishTranslation);
            AddRow(
                basicGrid,
                T("自訂英譯詞表：", "自定义英译词表：", "Custom English Table:"),
                BuildCustomEnglishTranslationRow(out _btnImportCustomEnglish, out _btnClearCustomEnglish, out _lblCustomEnglishStatus));
            int enHintRow = basicGrid.RowCount++;
            basicGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            basicGrid.Controls.Add(new Label
            {
                Text = T(
                    "支援 .txt / .tsv / .csv，每行格式：英文<Tab>譯詞1,譯詞2（例如：meeting<Tab>開會,會議）",
                    "支持 .txt / .tsv / .csv，每行格式：英文<Tab>译词1,译词2（例如：meeting<Tab>开会,会议）",
                    "Supports .txt / .tsv / .csv, format: word<Tab>cand1,cand2 (e.g. meeting<Tab>開會,會議)"),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 0, 4, 2)
            }, 1, enHintRow);

            grpBasic.Controls.Add(basicGrid);
            stack.Controls.Add(grpBasic, 0, 1);

            var grpKeys = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("快速鍵與反查", "快捷键与反查", "Shortcut Keys && Lookup"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 6),
                Margin = SPad(2, 0, 2, 4)
            });
            var keyGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            keyGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            keyGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbOneKeyTrigger = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(240) };
            _cmbOneKeyTrigger.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("", T("（停用）", "（禁用）", "(Disabled)")),
                new KeyValuePair<string, string>("`", T("` (反引號，按兩次輸出 `)", "` (反引号，按两次输出 `)", "` (Backtick, press twice for `)")),
                new KeyValuePair<string, string>("~", T("~ (波浪號)", "~ (波浪号)", "~ (Tilde)"))
            });
            _cmbOneKeyTrigger.DisplayMember = "Value";
            AddRow(keyGrid, T("快捷工具列觸發鍵（一點通）：", "快捷工具栏触发键（一点通）：", "Quick Tool Trigger (One-Key):"), _cmbOneKeyTrigger);

            _cmbSimpToggleKey = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbSimpToggleKey.Items.Add(new KeyValuePair<string, string>("", T("（停用）", "（禁用）", "(Disabled)")));
            for (char c = 'a'; c <= 'z'; ++c)
            {
                string k = c.ToString();
                _cmbSimpToggleKey.Items.Add(new KeyValuePair<string, string>(k, "Ctrl + Alt + " + char.ToUpperInvariant(c)));
            }
            for (char d = '0'; d <= '9'; ++d)
            {
                string k = d.ToString();
                _cmbSimpToggleKey.Items.Add(new KeyValuePair<string, string>(k, "Ctrl + Alt + " + d));
            }
            _cmbSimpToggleKey.DisplayMember = "Value";
            _cmbSimpToggleKey.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressDirty) return;
                string simpKey = SelectedComboKey(_cmbSimpToggleKey, "");
                string repKey = SelectedComboKey(_cmbRepeatCommitKey, "");
                if (!string.IsNullOrEmpty(simpKey) && !string.IsNullOrEmpty(repKey) &&
                    string.Equals(simpKey, repKey, StringComparison.OrdinalIgnoreCase))
                {
                    SelectComboByKey(_cmbRepeatCommitKey, "");
                    ShowHotkeyCollisionNotice(
                        T(
                            "快捷鍵衝突：已自動停用「重複上一次輸入內容」原本的 Ctrl + Alt + " + simpKey.ToUpperInvariant() + "。",
                            "快捷键冲突：已自动停用“重复上一次输入内容”原本的 Ctrl + Alt + " + simpKey.ToUpperInvariant() + "。",
                            "Shortcut conflict: cleared Ctrl + Alt + " + simpKey.ToUpperInvariant() + " from \"Repeat last committed text\"."),
                        true);
                }
                else
                {
                    ShowHotkeyCollisionNotice(string.Empty, false);
                }
            };
            AddRow(keyGrid, T("切換繁／簡體中文輸出：", "切换繁／简体中文输出：", "Switch Traditional/Simplified Chinese:"), _cmbSimpToggleKey);

            _cmbRepeatCommitKey = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbRepeatCommitKey.Items.Add(new KeyValuePair<string, string>("", T("（停用）", "（禁用）", "(Disabled)")));
            for (char c = 'a'; c <= 'z'; ++c)
            {
                string k = c.ToString();
                _cmbRepeatCommitKey.Items.Add(new KeyValuePair<string, string>(k, "Ctrl + Alt + " + char.ToUpperInvariant(c)));
            }
            for (char d = '0'; d <= '9'; ++d)
            {
                string k = d.ToString();
                _cmbRepeatCommitKey.Items.Add(new KeyValuePair<string, string>(k, "Ctrl + Alt + " + d));
            }
            _cmbRepeatCommitKey.DisplayMember = "Value";
            _cmbRepeatCommitKey.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressDirty) return;
                string repKey = SelectedComboKey(_cmbRepeatCommitKey, "");
                string simpKey = SelectedComboKey(_cmbSimpToggleKey, "");
                if (!string.IsNullOrEmpty(repKey) && !string.IsNullOrEmpty(simpKey) &&
                    string.Equals(repKey, simpKey, StringComparison.OrdinalIgnoreCase))
                {
                    SelectComboByKey(_cmbSimpToggleKey, "");
                    ShowHotkeyCollisionNotice(
                        T(
                            "快捷鍵衝突：已自動停用「切換繁／簡體中文輸出」原本的 Ctrl + Alt + " + repKey.ToUpperInvariant() + "。",
                            "快捷键冲突：已自动停用“切换繁／简体中文输出”原本的 Ctrl + Alt + " + repKey.ToUpperInvariant() + "。",
                            "Shortcut conflict: cleared Ctrl + Alt + " + repKey.ToUpperInvariant() + " from \"Switch Traditional/Simplified Chinese\"."),
                        true);
                }
                else
                {
                    ShowHotkeyCollisionNotice(string.Empty, false);
                }
            };
            AddRow(keyGrid, T("重複上一次輸入內容：", "重复上一次输入内容：", "Repeat last committed text:"), _cmbRepeatCommitKey);

            _lblHotkeyCollisionNotice = new Label
            {
                Text = string.Empty,
                ForeColor = Color.FromArgb(146, 64, 14),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 0, 4, 4),
                Visible = false
            };
            int collisionRow = keyGrid.RowCount++;
            keyGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            keyGrid.Controls.Add(_lblHotkeyCollisionNotice, 1, collisionRow);

            _cmbReverseLookup = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(280) };
            _cmbReverseLookup.DisplayMember = "Value";
            AddRow(keyGrid, T("字根 / 讀音反查：", "字根 / 读音反查：", "Reverse Lookup:"), _cmbReverseLookup);

            AddRow(keyGrid, null, new Label
            {
                Text = T(
                    "註：「反查」於送出中文字後自動顯示字根／讀音提示；「快捷工具列（一點通）」按觸發鍵後可輸入 c倉頡／速成碼（支援 * / ? 萬用字元）、y粵拼／耶魯、p漢語拼音、b注音、u萬國碼或 =算式。",
                    "注：“反查”在送出中文字后自动显示字根／读音提示；“快捷工具栏（一点通）”按触发键后可输入 c仓颉／速成码（支持 * / ? 通配符）、y粤拼／耶鲁、p汉语拼音、b注音、u统一码或 =算式。",
                    "Note: Reverse Lookup shows a code/reading tooltip after committing Chinese; Quick Tool (One-Key) accepts c<Cangjie/Quick> (* / ? wildcards), y<Cantonese>, p<Pinyin>, b<Bopomofo>, u<Hex>, or =<Math>."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill
            });

            grpKeys.Controls.Add(keyGrid);
            stack.Controls.Add(grpKeys, 0, 2);

            page.Controls.Add(stack);
            return page;
        }

        private void ShowHotkeyCollisionNotice(string message, bool visible)
        {
            _hotkeyCollisionVisible = visible && !string.IsNullOrEmpty(message);
            if (_lblHotkeyCollisionNotice != null && !_lblHotkeyCollisionNotice.IsDisposed)
            {
                _lblHotkeyCollisionNotice.Text = _hotkeyCollisionVisible ? message : string.Empty;
                _lblHotkeyCollisionNotice.Visible = _hotkeyCollisionVisible;
            }
        }

        private void RefreshAlphaToggleDependentStates()
        {
            string mode = _cmbAlphaToggleKey != null ? SelectedComboKey(_cmbAlphaToggleKey, "") : "";
            bool isShift = string.Equals(mode, "Shift", StringComparison.Ordinal);
            if (_chkShiftCommitRawAscii != null)
            {
                _chkShiftCommitRawAscii.Enabled = isShift;
                if (!isShift && _chkShiftCommitRawAscii.Checked)
                {
                    bool prevSup = _suppressDirty;
                    _suppressDirty = true;
                    try
                    {
                        _chkShiftCommitRawAscii.Checked = false;
                    }
                    finally
                    {
                        _suppressDirty = prevSup;
                    }
                }
            }
            RefreshInitialModeControlState();
        }

        private Panel BuildCantoneseTab()
        {
            var page = SuspendBox(new Panel { AutoScroll = true, Padding = SPad(8, 4, 8, 8) });
            var stack = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 4
            });
            stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            stack.Controls.Add(new Label
            {
                Text = T("智慧粵語設定", "智慧粤语设置", "Smart Cantonese Settings"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(4, 2, 4, 6)
            }, 0, 0);

            var grpScheme = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("拼音方案", "拼音方案", "Romanization"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 8),
                Margin = SPad(2, 0, 2, 8)
            });
            var schemeGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            schemeGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            schemeGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbCantoScheme = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(280) };
            _cmbCantoScheme.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("NewYale", T("新耶魯（跨習慣融合，預設）", "新耶鲁（跨习惯融合，默认）", "NewYale (Multi-Habit, Default)")),
                new KeyValuePair<string, string>("Yale", T("耶魯粵語 (Yale)", "耶鲁粤语 (Yale)", "Yale Cantonese")),
                new KeyValuePair<string, string>("SidneyLau", T("劉錫祥拼音 (Sidney Lau)", "刘锡祥拼音 (Sidney Lau)", "Sidney Lau")),
                new KeyValuePair<string, string>("EduHK", T("教育學院拼音 (EduHK)", "教育学院拼音 (EduHK)", "EduHK / ILE")),
                new KeyValuePair<string, string>("Jyutping", T("香港粵拼 (Jyutping)", "香港粤拼 (Jyutping)", "LSHK Jyutping"))
            });
            _cmbCantoScheme.DisplayMember = "Value";
            _cmbCantoScheme.SelectedIndexChanged += (s, e) =>
            {
                RefreshCantoneseToneHint();
                if (_suppressDirty || _autoFillingReading) return;
                if (!_userEditedReading && _txtNewPhrase != null && !string.IsNullOrWhiteSpace(_txtNewPhrase.Text))
                {
                    AutoFillReadingsSilent();
                }
            };
            AddRow(schemeGrid, T("拼音方案：", "拼音方案：", "Scheme:"), _cmbCantoScheme);

            _chkCantoFuzzy = new CheckBox
            {
                Text = T("懶音容錯（n/l、ng/m、gw/g、-n/-ng、-t/-k）", "懒音容错（n/l、ng/m、gw/g、-n/-ng、-t/-k）", "Fuzzy Cantonese pronunciation (n/l, ng/m, gw/g, -n/-ng, -t/-k)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(schemeGrid, null, _chkCantoFuzzy);

            _chkCantoInitialAbbrev = new CheckBox
            {
                Text = T("首字母簡拼（如 mgs → 唔該晒、tst → 尖沙咀、dlc → 凍檸茶）", "首字母简拼（如 mgs → 唔该晒、tst → 尖沙咀、dlc → 冻柠茶）", "Initial abbreviations (e.g. mgs → 唔該晒, tst → 尖沙咀, dlc → 凍檸茶)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(schemeGrid, null, _chkCantoInitialAbbrev);

            _chkCantoMixedAbbrev = new CheckBox
            {
                Text = T("首字母混拼（如 dunglc → 凍檸茶、gwongdw → 廣東話）", "首字母混拼（如 dunglc → 冻柠茶、gwongdw → 广东话）", "Mixed abbreviations (e.g. dunglc → 凍檸茶, gwongdw → 廣東話)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(schemeGrid, null, _chkCantoMixedAbbrev);

            grpScheme.Controls.Add(schemeGrid);
            stack.Controls.Add(grpScheme, 0, 1);

            var grpTyping = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("輸入行為", "输入行为", "Typing"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 8),
                Margin = SPad(2, 0, 2, 6)
            });
            var typingGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            typingGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            typingGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbCantoSelKeys = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbCantoSelKeys.Items.AddRange(new object[] { "1234567890", "123456789", "12345678", "asdfghjkl;", "asdfghjkl", "asdfzxcvb" });
            _cmbCantoSelKeys.SelectedIndexChanged += (s, e) => RefreshCantoneseToneHint();
            AddRow(typingGrid, T("選字按鍵：", "选字按键：", "Selection Keys:"), _cmbCantoSelKeys);

            _cmbCantoSpaceMode = CreateSpaceKeyModeCombo(true);
            AddRow(typingGrid, T("空白鍵功能：", "空格键功能：", "Space Key:"), _cmbCantoSpaceMode);

            var cantoBufFlow = SuspendBox(new FlowLayoutPanel
            {
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                WrapContents = true,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            _numCantoBufferSize = new NumericUpDown { Minimum = 4, Maximum = 40, Value = 15, Width = S(84), Margin = SPad(0, 0, 8, 0) };
            cantoBufFlow.Controls.Add(_numCantoBufferSize);
            cantoBufFlow.Controls.Add(new Label
            {
                Text = T("（達上限自動送出前段）", "（达上限自动送出前段）", "(auto-commits front when full)"),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(0, 4, 0, 0)
            });
            AddRow(typingGrid, T("連續組字上限（字數）：", "连续组字上限（字数）：", "Max Sentence Buffer (chars):"), cantoBufFlow);

            _cmbCantoPunctStyle = CreatePunctuationStyleCombo(280);
            AddRow(typingGrid, T("標點符號樣式：", "标点符号样式：", "Punctuation Style:"), _cmbCantoPunctStyle);

            _chkCantoDynamicFreq = new CheckBox
            {
                Text = T("記憶常用候選字詞順序（常用優先）", "记忆常用候选字词顺序（常用优先）", "Remember frequently chosen candidates (most-used first)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(typingGrid, null, _chkCantoDynamicFreq);

            _chkCantoNumericTones = new CheckBox
            {
                Text = T("以數字鍵 1–6 輸入聲調（新耶魯／耶魯預設可用 v/x/q 標調）", "使用数字键 1–6 输入声调（新耶鲁／耶鲁默认可用 v/x/q 标调）", "Use digits 1–6 for tones (NewYale/Yale also support v/x/q tones)"),
                AutoSize = true,
                UseMnemonic = false
            };
            _chkCantoNumericTones.CheckedChanged += (s, e) => RefreshCantoneseToneHint();
            AddRow(typingGrid, null, _chkCantoNumericTones);

            _lblCantoToneHint = new Label
            {
                Text = string.Empty,
                ForeColor = Color.FromArgb(146, 64, 14),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(20, 0, 4, 4),
                Visible = false
            };
            AddRow(typingGrid, null, _lblCantoToneHint);

            _chkCantoShowPronunciation = new CheckBox
            {
                Text = T("候選字詞旁顯示粵拼與聲調（如 hoeng1 gong2）", "候选字词旁显示粤拼与声调（如 hoeng1 gong2）", "Show Cantonese Jyutping + tone next to candidates (e.g. hoeng1 gong2)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(typingGrid, null, _chkCantoShowPronunciation);

            _chkCantoEscClears = new CheckBox { Text = T("按 Esc 清除整個組字區", "按 Esc 清除整个组字区", "Clear entire composing buffer with Esc."), AutoSize = true, UseMnemonic = false };
            AddRow(typingGrid, null, _chkCantoEscClears);

            _chkCantoShiftUppercase = new CheckBox { Text = T("按 Shift + 字母輸出大寫英文", "按 Shift + 字母输出大写英文", "Shift + Letter outputs uppercase English."), AutoSize = true, UseMnemonic = false };
            AddRow(typingGrid, null, _chkCantoShiftUppercase);

            _chkCantoMoveCursor = new CheckBox
            {
                Text = T("修改句中字詞後，游標自動跳至下一個字", "修改句中字词后，光标自动跳至下一个字", "Move cursor to next word after editing mid-sentence"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(typingGrid, null, _chkCantoMoveCursor);

            grpTyping.Controls.Add(typingGrid);
            stack.Controls.Add(grpTyping, 0, 2);

            stack.Controls.Add(new Label
            {
                Text = T(
                    "小貼士：組字時可按 Tab 手動斷詞 · Shift+Enter 送出英文 · Ctrl+2/3/4 立即存成個人詞彙 · Delete 隱藏錯詞。",
                    "小贴士：组字时可按 Tab 手动分词 · Shift+Enter 送出英文 · Ctrl+2/3/4 立即存成个人词汇 · Delete 隐藏错词。",
                    "Tip: While composing, press Tab to split · Shift+Enter for raw English · Ctrl+2/3/4 to save a phrase · Delete to hide a candidate."),
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(4, 2, 4, 2)
            }, 0, 3);

            page.Controls.Add(stack);
            return page;
        }

        private void RefreshCantoneseToneHint()
        {
            if (_lblCantoToneHint == null || _lblCantoToneHint.IsDisposed) return;
            bool tonesOn = _chkCantoNumericTones != null && _chkCantoNumericTones.Checked;
            _cantoToneHintVisible = tonesOn;
            if (!tonesOn)
            {
                _lblCantoToneHint.Visible = false;
                return;
            }
            string selKeys = (_cmbCantoSelKeys != null && _cmbCantoSelKeys.SelectedItem != null)
                ? _cmbCantoSelKeys.SelectedItem.ToString()
                : "1234567890";
            bool hasDigitOverlap = false;
            for (int i = 0; i < selKeys.Length; ++i)
            {
                if (selKeys[i] >= '1' && selKeys[i] <= '6')
                {
                    hasDigitOverlap = true;
                    break;
                }
            }
            if (hasDigitOverlap)
            {
                _lblCantoToneHint.ForeColor = Color.FromArgb(146, 64, 14);
                _lblCantoToneHint.Text = T(
                    "提示：數字 1–6 將用於標調；選字請按 ↓ 或空白鍵展開清單，或將上方「選字按鍵」改為 asdfghjkl;。",
                    "提示：数字 1–6 将用于标调；选字请按 ↓ 或空格键展开列表，或将上方“选字按键”改为 asdfghjkl;。",
                    "Tip: Digits 1–6 now enter tones. Press ↓ or Space to select candidates, or switch Selection Keys above to asdfghjkl;.");
            }
            else
            {
                _lblCantoToneHint.ForeColor = Color.FromArgb(30, 64, 175);
                _lblCantoToneHint.Text = T(
                    "已使用字母選字鍵，數字鍵 1–6 可直接標調且不衝突。",
                    "已使用字母选字键，数字键 1–6 可直接标调且不冲突。",
                    "Letter selection keys active: digits 1–6 enter tones with zero conflict.");
            }
            _lblCantoToneHint.Visible = true;
        }

        private void SelectPhoneticSubView(string viewKey)
        {
            string norm = string.Equals(viewKey, "SmartBpmf", StringComparison.Ordinal)
                ? "SmartBpmf"
                : (string.Equals(viewKey, "TradBpmf", StringComparison.Ordinal) ? "TradBpmf" : "Pinyin");
            _activePhoneticSubView = norm;
            if (_rbPhoneticPinyin != null && _rbPhoneticPinyin.Checked != (norm == "Pinyin"))
                _rbPhoneticPinyin.Checked = (norm == "Pinyin");
            if (_rbPhoneticSmartBpmf != null && _rbPhoneticSmartBpmf.Checked != (norm == "SmartBpmf"))
                _rbPhoneticSmartBpmf.Checked = (norm == "SmartBpmf");
            if (_rbPhoneticTradBpmf != null && _rbPhoneticTradBpmf.Checked != (norm == "TradBpmf"))
                _rbPhoneticTradBpmf.Checked = (norm == "TradBpmf");

            if (_grpPhoneticPinyin != null) _grpPhoneticPinyin.Visible = (norm == "Pinyin");
            if (_grpPhoneticSmartBpmf != null) _grpPhoneticSmartBpmf.Visible = (norm == "SmartBpmf");
            if (_grpPhoneticTradBpmf != null) _grpPhoneticTradBpmf.Visible = (norm == "TradBpmf");
        }

        private Panel BuildPhoneticTab()
        {
            var page = SuspendBox(new Panel { AutoScroll = true, Padding = SPad(8, 4, 8, 8) });
            var stack = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 5
            });
            stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            stack.Controls.Add(new Label
            {
                Text = T("漢語拼音與注音設定", "汉语拼音与注音设置", "Hanyu Pinyin & Phonetic Settings"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(4, 2, 4, 6)
            }, 0, 0);

            // Top 3-engine segmented view switcher (clean single-engine scope, zero scroll clipping, never marks dirty)
            var switcherBar = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                WrapContents = true,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = SPad(2, 0, 2, 8),
                Padding = new Padding(0)
            });
            _rbPhoneticPinyin = new RadioButton
            {
                Appearance = Appearance.Button,
                Text = T("漢語拼音（普通話繁體）", "汉语拼音（普通话繁体）", "Hanyu Pinyin"),
                AutoSize = true,
                MinimumSize = SSize(128, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = SPad(0, 0, 6, 2),
                UseMnemonic = false,
                TextAlign = ContentAlignment.MiddleCenter
            };
            _rbPhoneticSmartBpmf = new RadioButton
            {
                Appearance = Appearance.Button,
                Text = T("好打注音（智慧整句）", "好打注音（智能整句）", "Smart Phonetic"),
                AutoSize = true,
                MinimumSize = SSize(128, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = SPad(0, 0, 6, 2),
                UseMnemonic = false,
                TextAlign = ContentAlignment.MiddleCenter
            };
            _rbPhoneticTradBpmf = new RadioButton
            {
                Appearance = Appearance.Button,
                Text = T("傳統注音（逐字選字）", "传统注音（逐字选字）", "Traditional Phonetic"),
                AutoSize = true,
                MinimumSize = SSize(128, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = new Padding(0),
                UseMnemonic = false,
                TextAlign = ContentAlignment.MiddleCenter
            };
            _rbPhoneticPinyin.CheckedChanged += (s, e) => { if (_rbPhoneticPinyin.Checked) SelectPhoneticSubView("Pinyin"); };
            _rbPhoneticSmartBpmf.CheckedChanged += (s, e) => { if (_rbPhoneticSmartBpmf.Checked) SelectPhoneticSubView("SmartBpmf"); };
            _rbPhoneticTradBpmf.CheckedChanged += (s, e) => { if (_rbPhoneticTradBpmf.Checked) SelectPhoneticSubView("TradBpmf"); };
            switcherBar.Controls.Add(_rbPhoneticPinyin);
            switcherBar.Controls.Add(_rbPhoneticSmartBpmf);
            switcherBar.Controls.Add(_rbPhoneticTradBpmf);
            stack.Controls.Add(switcherBar, 0, 1);

            // Sub-view 1: Hanyu Pinyin
            _grpPhoneticPinyin = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("漢語拼音（普通話繁體）", "汉语拼音（普通话繁体）", "Hanyu Pinyin (Traditional)"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 10),
                Margin = SPad(2, 0, 2, 6)
            });
            var pinyinGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            pinyinGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            pinyinGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbPinyinSelKeys = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbPinyinSelKeys.Items.AddRange(new object[] { "123456789", "234567890", "asdfghjkl" });
            AddRow(pinyinGrid, T("選字按鍵：", "选字按键：", "Selection Keys:"), _cmbPinyinSelKeys);

            _cmbPinyinSpaceMode = CreateSpaceKeyModeCombo(false);
            AddRow(pinyinGrid, T("空白鍵功能：", "空格键功能：", "Space Key:"), _cmbPinyinSpaceMode);

            _cmbPinyinPunctStyle = CreatePunctuationStyleCombo(280);
            AddRow(pinyinGrid, T("標點符號樣式：", "标点符号样式：", "Punctuation Style:"), _cmbPinyinPunctStyle);

            _chkPinyinNumericTones = new CheckBox
            {
                Text = T("允許按 1–5 輸入聲調篩選候選字（預設按 Tab 循環聲調，數字鍵直接選字）", "允许按 1–5 输入声调筛选候选字（默认按 Tab 循环声调，数字键直接选字）", "Allow digits 1-5 to input tone filters (default: Tab cycles tones, digits select directly)."),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(pinyinGrid, null, _chkPinyinNumericTones);

            _chkPinyinDynamicFreq = new CheckBox
            {
                Text = T("記憶常用候選字詞順序（常用優先）", "记忆常用候选字词顺序（常用优先）", "Remember frequently chosen candidates (most-used first)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(pinyinGrid, null, _chkPinyinDynamicFreq);

            _chkPinyinEscClears = new CheckBox
            {
                Text = T("按 Esc 清除整個組字區", "按 Esc 清除整个组字区", "Clear entire composing buffer with Esc."),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(pinyinGrid, null, _chkPinyinEscClears);

            _chkPinyinShiftUppercase = new CheckBox
            {
                Text = T("按 Shift + 字母輸出大寫英文", "按 Shift + 字母输出大写英文", "Shift + Letter outputs uppercase English."),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(pinyinGrid, null, _chkPinyinShiftUppercase);

            _grpPhoneticPinyin.Controls.Add(pinyinGrid);
            stack.Controls.Add(_grpPhoneticPinyin, 0, 2);

            // Sub-view 2: Smart Phonetic (好打注音)
            _grpPhoneticSmartBpmf = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("好打注音設定（智慧整句）", "好打注音设置（智能整句）", "Smart Phonetic Settings"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 10),
                Margin = SPad(2, 0, 2, 6),
                Visible = false
            });
            var smartGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            smartGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            smartGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbBpmfLayout = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(260) };
            _cmbBpmfLayout.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Standard", T("標準鍵盤 (Standard)", "标准键盘 (Standard)", "Standard")),
                new KeyValuePair<string, string>("ETen", T("倚天鍵盤 (ETen)", "倚天键盘 (ETen)", "ETen")),
                new KeyValuePair<string, string>("Hsu", T("許氏鍵盤 (Hsu)", "许氏键盘 (Hsu)", "Hsu")),
                new KeyValuePair<string, string>("ETen26", T("倚天 26 鍵 (ETen26)", "倚天 26 键 (ETen26)", "ETen 26")),
                new KeyValuePair<string, string>("HanyuPinyin", T("漢語拼音鍵位（注音輸出）", "汉语拼音键位（注音输出）", "Hanyu Pinyin Keys (Bopomofo)"))
            });
            _cmbBpmfLayout.DisplayMember = "Value";
            AddRow(smartGrid, T("注音鍵盤排列：", "注音键盘排列：", "Bopomofo Layout:"), _cmbBpmfLayout);

            _cmbSelKeys = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbSelKeys.Items.AddRange(new object[] { "123456789", "1234567890", "12345678", "asdfghjkl;", "asdfghjkl", "asdfzxcvb" });
            AddRow(smartGrid, T("選字按鍵：", "选字按键：", "Selection Keys:"), _cmbSelKeys);

            var smartBufFlow = SuspendBox(new FlowLayoutPanel
            {
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                WrapContents = true,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            _numBufferSize = new NumericUpDown { Minimum = 4, Maximum = 40, Value = 15, Width = S(84), Margin = SPad(0, 0, 8, 0) };
            smartBufFlow.Controls.Add(_numBufferSize);
            smartBufFlow.Controls.Add(new Label
            {
                Text = T("（達上限自動送出前段）", "（达上限自动送出前段）", "(auto-commits front when full)"),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(0, 4, 0, 0)
            });
            AddRow(smartGrid, T("連續組字上限（字數）：", "连续组字上限（字数）：", "Max Sentence Buffer (chars):"), smartBufFlow);

            _chkSpaceShowsCand = new CheckBox
            {
                Text = T("按空白鍵開啟候選字視窗（未勾選時空白鍵輸入第一聲）", "按空格键打开候选字窗口（未勾选时空格键输入第一声）", "Space opens candidate list (unchecked: Space enters 1st tone)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(smartGrid, null, _chkSpaceShowsCand);

            _chkEscClears = new CheckBox { Text = T("按 Esc 清除整個組字區", "按 Esc 清除整个组字区", "Clear entire composing buffer with Esc."), AutoSize = true, UseMnemonic = false };
            AddRow(smartGrid, null, _chkEscClears);

            _chkShiftUppercase = new CheckBox { Text = T("按 Shift + 字母輸出大寫英文", "按 Shift + 字母输出大写英文", "Shift + Letter outputs uppercase English."), AutoSize = true, UseMnemonic = false };
            AddRow(smartGrid, null, _chkShiftUppercase);

            _chkMoveCursor = new CheckBox
            {
                Text = T("修改句中字詞後，游標自動跳至下一個字", "修改句中字词后，光标自动跳至下一个字", "Move cursor to next word after editing mid-sentence"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(smartGrid, null, _chkMoveCursor);

            _chkBopomofoCorrection = new CheckBox
            {
                Text = T("啟用注音偏誤自動修正（自動容錯相近聲韻鍵位）", "启用注音偏误自动修正（自动容错相近声韵键位）", "Enable Bopomofo typo auto-correction (near-key slips)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(smartGrid, null, _chkBopomofoCorrection);

            _grpPhoneticSmartBpmf.Controls.Add(smartGrid);
            stack.Controls.Add(_grpPhoneticSmartBpmf, 0, 3);

            // Sub-view 3: Traditional Phonetic (傳統注音 — strictly its own real controls!)
            _grpPhoneticTradBpmf = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("傳統注音設定（逐字選字）", "传统注音设置（逐字选字）", "Traditional Phonetic Settings"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 10),
                Margin = SPad(2, 0, 2, 6),
                Visible = false
            });
            var tradGrid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            tradGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            tradGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbTradBpmfLayout = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(260) };
            _cmbTradBpmfLayout.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Standard", T("標準鍵盤 (Standard)", "标准键盘 (Standard)", "Standard")),
                new KeyValuePair<string, string>("ETen", T("倚天鍵盤 (ETen)", "倚天键盘 (ETen)", "ETen")),
                new KeyValuePair<string, string>("Hsu", T("許氏鍵盤 (Hsu)", "许氏键盘 (Hsu)", "Hsu")),
                new KeyValuePair<string, string>("ETen26", T("倚天 26 鍵 (ETen26)", "倚天 26 键 (ETen26)", "ETen 26")),
                new KeyValuePair<string, string>("HanyuPinyin", T("漢語拼音鍵位（注音輸出）", "汉语拼音键位（注音输出）", "Hanyu Pinyin Keys (Bopomofo)"))
            });
            _cmbTradBpmfLayout.DisplayMember = "Value";
            AddRow(tradGrid, T("注音鍵盤排列：", "注音键盘排列：", "Bopomofo Layout:"), _cmbTradBpmfLayout);

            _cmbTradSelKeys = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(220) };
            _cmbTradSelKeys.Items.AddRange(new object[] { "123456789", "1234567890", "12345678", "asdfghjkl;", "asdfghjkl", "asdfzxcvb" });
            AddRow(tradGrid, T("選字按鍵：", "选字按键：", "Selection Keys:"), _cmbTradSelKeys);

            _chkTradAllowNonBig5 = new CheckBox
            {
                Text = T("允許輸出非 Big5 字集文字（全部 Unicode，預設開啟）", "允许输出非 Big5 字符集文字（全部 Unicode，默认开启）", "Allow non-Big5 characters (All Unicode, default ON)"),
                AutoSize = true,
                UseMnemonic = false
            };
            AddRow(tradGrid, null, _chkTradAllowNonBig5);

            _grpPhoneticTradBpmf.Controls.Add(tradGrid);
            stack.Controls.Add(_grpPhoneticTradBpmf, 0, 4);

            SelectPhoneticSubView(_activePhoneticSubView);
            page.Controls.Add(stack);
            return page;
        }

        private ComboBox CreateSpaceKeyModeCombo(bool showCantoneseHint)
        {
            var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(280) };
            string sendLabel = showCantoneseHint
                ? T("送出首選候選字詞（Google 粵語／Rime 習慣）", "送出首选候选字词（Google 粤语／Rime 习惯）", "Send first / highlighted candidate")
                : T("送出首選候選字詞", "送出首选候选字词", "Send first / highlighted candidate");
            cmb.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("NextPage", T("翻到下一頁候選字（預設）", "翻到下一页候选字（默认）", "Next candidate page (Default)")),
                new KeyValuePair<string, string>("SendCandidate", sendLabel)
            });
            cmb.DisplayMember = "Value";
            return cmb;
        }

        private ComboBox CreateAssociatedPhraseModeCombo()
        {
            var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(240) };
            cmb.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Cantonese", T("廣東話口語優先（預設）", "广东话口语优先（默认）", "Cantonese Everyday (Default)")),
                new KeyValuePair<string, string>("Written", T("傳統書面語", "传统书面语", "Traditional Written Chinese"))
            });
            cmb.DisplayMember = "Value";
            return cmb;
        }

        private FlowLayoutPanel BuildCustomAssociatedPhraseRow(out Button btnImport, out Button btnClear, out Label lblStatus)
        {
            var flow = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                WrapContents = true,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });

            btnImport = new Button
            {
                Text = T("匯入詞表...", "导入词表...", "Import..."),
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                MinimumSize = SSize(72, 26),
                Padding = SPad(6, 1, 6, 1),
                UseMnemonic = false,
                Margin = SPad(0, 1, 6, 1)
            };
            btnImport.Click += (s, e) => ImportCustomAssociatedPhrasesInteractive();

            btnClear = new Button
            {
                Text = T("重設", "重置", "Reset"),
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                MinimumSize = SSize(60, 26),
                Padding = SPad(6, 1, 6, 1),
                UseMnemonic = false,
                Margin = SPad(0, 1, 6, 1)
            };
            btnClear.Click += (s, e) => ClearCustomAssociatedPhrasesInteractive();

            lblStatus = new Label
            {
                Text = T("未設定（使用內建詞庫）", "未设置（使用内置词库）", "None (built-in lexicon)"),
                AutoSize = true,
                UseMnemonic = false,
                ForeColor = SystemColors.GrayText,
                Margin = SPad(2, 5, 2, 2)
            };

            flow.Controls.Add(btnImport);
            flow.Controls.Add(btnClear);
            flow.Controls.Add(lblStatus);
            return flow;
        }

        private void RefreshAssociatedPhraseControlsState()
        {
            bool assocOn = _chkAssociatedPhrase != null && _chkAssociatedPhrase.Checked;
            bool hasCustom = _pendingCustomAssocHeadCount > 0 && !string.IsNullOrEmpty(_pendingCustomAssocText);
            bool canClear = hasCustom || _customAssocHasFileOnDisk;

            if (_cmbAssociatedPhraseMode != null) _cmbAssociatedPhraseMode.Enabled = assocOn;
            if (_chkAssociatedPhraseSpacePages != null) _chkAssociatedPhraseSpacePages.Enabled = assocOn;
            if (_btnImportCustomAssoc != null) _btnImportCustomAssoc.Enabled = assocOn;
            if (_btnClearCustomAssoc != null) _btnClearCustomAssoc.Enabled = assocOn && canClear;

            string statusText;
            if (hasCustom)
            {
                statusText = T(
                    "已載入 " + _pendingCustomAssocHeadCount + " 個字頭（" + _pendingCustomAssocTailCount + " 組詞尾，優先套用）",
                    "已加载 " + _pendingCustomAssocHeadCount + " 个字头（" + _pendingCustomAssocTailCount + " 组词尾，优先套用）",
                    _pendingCustomAssocHeadCount + " heads (" + _pendingCustomAssocTailCount + " tails, top priority)");
            }
            else if (_customAssocHasFileOnDisk)
            {
                statusText = T(
                    "偵測到格式無效的自訂檔（可重設）",
                    "检测到格式无效的自定义文件（可重置）",
                    "Invalid custom file on disk (can reset)");
            }
            else
            {
                statusText = T("未設定（使用內建詞庫）", "未设置（使用内置词库）", "None (built-in lexicon)");
            }

            if (_lblCustomAssocStatus != null) _lblCustomAssocStatus.Text = statusText;
        }

        private bool TryStageCustomAssociatedPhrasesFromFile(string sourcePath, out string error)
        {
            error = null;
            if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            {
                error = T("找不到指定的自訂聯想詞檔案。", "找不到指定的自定义联想词文件。", "Selected custom associated-phrase file was not found.");
                return false;
            }
            byte[] bytes;
            try
            {
                FileInfo fi = new FileInfo(sourcePath);
                if (fi.Length > PlistStore.CustomAssociatedPhrasesMaxBytes)
                {
                    error = T("檔案超過 4 MiB 上限。", "文件超过 4 MiB 上限。", "File exceeds the 4 MiB size limit.");
                    return false;
                }
                bytes = File.ReadAllBytes(sourcePath);
            }
            catch (Exception ex)
            {
                error = ex.Message;
                return false;
            }

            string normalized;
            int heads;
            int tails;
            if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(bytes, out normalized, out heads, out tails, out error))
            {
                return false;
            }

            _pendingCustomAssocText = normalized;
            _pendingCustomAssocHeadCount = heads;
            _pendingCustomAssocTailCount = tails;
            _customAssocDirty = true;
            RefreshAssociatedPhraseControlsState();
            MarkDirty();
            return true;
        }

        private void ImportCustomAssociatedPhrasesInteractive()
        {
            using (var ofd = new OpenFileDialog())
            {
                ofd.Title = T("匯入自訂聯想詞表", "导入自定义联想词表", "Import Custom Associated Phrases Table");
                ofd.Filter = T(
                    "文字檔案 (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|所有檔案 (*.*)|*.*",
                    "文本文件 (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|所有文件 (*.*)|*.*",
                    "Text Files (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|All Files (*.*)|*.*");
                ofd.CheckFileExists = true;
                if (ofd.ShowDialog(this) != DialogResult.OK)
                {
                    return;
                }
                string err;
                if (!TryStageCustomAssociatedPhrasesFromFile(ofd.FileName, out err))
                {
                    MessageBox.Show(
                        this,
                        T("無法匯入自訂聯想詞表：", "无法导入自定义联想词表：", "Could not import custom associated-phrase table: ") + err,
                        T("匯入失敗", "导入失败", "Import Failed"),
                        MessageBoxButtons.OK,
                        MessageBoxIcon.Warning);
                }
            }
        }

        private void ClearCustomAssociatedPhrasesInteractive()
        {
            if (_pendingCustomAssocHeadCount == 0 &&
                string.IsNullOrEmpty(_pendingCustomAssocText) &&
                !_customAssocHasFileOnDisk)
            {
                return;
            }
            _pendingCustomAssocText = string.Empty;
            _pendingCustomAssocHeadCount = 0;
            _pendingCustomAssocTailCount = 0;
            _customAssocHasFileOnDisk = false;
            _customAssocDirty = true;
            RefreshAssociatedPhraseControlsState();
            MarkDirty();
        }

        private FlowLayoutPanel BuildCustomEnglishTranslationRow(out Button btnImport, out Button btnClear, out Label lblStatus)
        {
            var flow = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                WrapContents = true,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });

            btnImport = new Button
            {
                Text = T("匯入詞表...", "导入词表...", "Import..."),
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                MinimumSize = SSize(72, 26),
                Padding = SPad(6, 1, 6, 1),
                UseMnemonic = false,
                Margin = SPad(0, 1, 6, 1)
            };
            btnImport.Click += (s, e) => ImportCustomEnglishTranslationInteractive();

            btnClear = new Button
            {
                Text = T("重設", "重置", "Reset"),
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                MinimumSize = SSize(60, 26),
                Padding = SPad(6, 1, 6, 1),
                UseMnemonic = false,
                Margin = SPad(0, 1, 6, 1)
            };
            btnClear.Click += (s, e) => ClearCustomEnglishTranslationInteractive();

            lblStatus = new Label
            {
                Text = T("未設定（使用內建英譯詞庫）", "未设置（使用内置英译词库）", "None (built-in English lexicon)"),
                AutoSize = true,
                UseMnemonic = false,
                ForeColor = SystemColors.GrayText,
                Margin = SPad(2, 5, 2, 2)
            };

            flow.Controls.Add(btnImport);
            flow.Controls.Add(btnClear);
            flow.Controls.Add(lblStatus);
            return flow;
        }

        private void RefreshCustomEnglishTranslationControlsState()
        {
            bool enOn = _chkEnableEnglishTranslation != null && _chkEnableEnglishTranslation.Checked;
            bool hasCustom = _pendingCustomEnglishWordCount > 0 && !string.IsNullOrEmpty(_pendingCustomEnglishText);
            bool canClear = hasCustom || _customEnglishHasFileOnDisk;

            if (_btnImportCustomEnglish != null) _btnImportCustomEnglish.Enabled = enOn;
            if (_btnClearCustomEnglish != null) _btnClearCustomEnglish.Enabled = enOn && canClear;

            string statusText;
            if (hasCustom)
            {
                statusText = T(
                    "已載入 " + _pendingCustomEnglishWordCount + " 個英文詞（" + _pendingCustomEnglishCandCount + " 組譯詞，優先套用）",
                    "已加载 " + _pendingCustomEnglishWordCount + " 个英文词（" + _pendingCustomEnglishCandCount + " 组译词，优先套用）",
                    _pendingCustomEnglishWordCount + " words (" + _pendingCustomEnglishCandCount + " entries, top priority)");
            }
            else if (_customEnglishHasFileOnDisk)
            {
                statusText = T(
                    "偵測到格式無效的自訂檔（可重設）",
                    "检测到格式无效的自定义文件（可重置）",
                    "Invalid custom file on disk (can reset)");
            }
            else
            {
                statusText = T("未設定（使用內建英譯詞庫）", "未设置（使用内置英译词库）", "None (built-in English lexicon)");
            }

            if (_lblCustomEnglishStatus != null) _lblCustomEnglishStatus.Text = statusText;
        }

        private bool TryStageCustomEnglishTranslationFromFile(string sourcePath, out string error)
        {
            error = null;
            if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            {
                error = T("找不到指定的自訂英譯詞表檔案。", "找不到指定的自定义英译词表文件。", "Selected custom English translation file was not found.");
                return false;
            }
            byte[] bytes;
            try
            {
                FileInfo fi = new FileInfo(sourcePath);
                if (fi.Length > PlistStore.CustomEnglishTranslationMaxBytes)
                {
                    error = T("檔案超過 4 MiB 上限。", "文件超过 4 MiB 上限。", "File exceeds the 4 MiB size limit.");
                    return false;
                }
                bytes = File.ReadAllBytes(sourcePath);
            }
            catch (Exception ex)
            {
                error = ex.Message;
                return false;
            }

            string normalized;
            int words;
            int cands;
            if (!PlistStore.TryParseCustomEnglishTranslationBytes(bytes, out normalized, out words, out cands, out error))
            {
                return false;
            }

            _pendingCustomEnglishText = normalized;
            _pendingCustomEnglishWordCount = words;
            _pendingCustomEnglishCandCount = cands;
            _customEnglishDirty = true;
            RefreshCustomEnglishTranslationControlsState();
            MarkDirty();
            return true;
        }

        private void ImportCustomEnglishTranslationInteractive()
        {
            using (var ofd = new OpenFileDialog())
            {
                ofd.Title = T("匯入自訂英譯詞表", "导入自定义英译词表", "Import Custom English Translation Table");
                ofd.Filter = T(
                    "文字檔案 (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|所有檔案 (*.*)|*.*",
                    "文本文件 (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|所有文件 (*.*)|*.*",
                    "Text Files (*.txt;*.tsv;*.csv)|*.txt;*.tsv;*.csv|All Files (*.*)|*.*");
                ofd.CheckFileExists = true;
                if (ofd.ShowDialog(this) != DialogResult.OK)
                {
                    return;
                }
                string err;
                if (!TryStageCustomEnglishTranslationFromFile(ofd.FileName, out err))
                {
                    MessageBox.Show(
                        this,
                        T("無法匯入自訂英譯詞表：", "无法导入自定义英译词表：", "Could not import custom English translation table: ") + err,
                        T("匯入失敗", "导入失败", "Import Failed"),
                        MessageBoxButtons.OK,
                        MessageBoxIcon.Warning);
                }
            }
        }

        private void ClearCustomEnglishTranslationInteractive()
        {
            if (_pendingCustomEnglishWordCount == 0 &&
                string.IsNullOrEmpty(_pendingCustomEnglishText) &&
                !_customEnglishHasFileOnDisk)
            {
                return;
            }
            _pendingCustomEnglishText = string.Empty;
            _pendingCustomEnglishWordCount = 0;
            _pendingCustomEnglishCandCount = 0;
            _customEnglishHasFileOnDisk = false;
            _customEnglishDirty = true;
            RefreshCustomEnglishTranslationControlsState();
            MarkDirty();
        }

        private ComboBox CreatePunctuationStyleCombo(int initialWidthBase = 280)
        {
            var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(initialWidthBase) };
            cmb.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("", T("使用全形標點符號", "使用全角标点符号", "Use full-width punctuations")),
                new KeyValuePair<string, string>("Punctuations-cj-mixedwidth-cin", T("半形標點（逗號與句號除外）", "半角标点（逗号与句号除外）", "Half-width except comma & period")),
                new KeyValuePair<string, string>("Punctuations-cj-halfwidth-cin", T("使用半形標點符號", "使用半角标点符号", "Use half-width punctuations"))
            });
            cmb.DisplayMember = "Value";
            cmb.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressDirty || _loadingGenericPane || cmb.SelectedIndex < 0) return;
                cmb.Tag = null;
            };
            cmb.SizeChanged += (s, e) =>
            {
                for (Control p = cmb.Parent; p != null; p = p.Parent)
                {
                    p.PerformLayout();
                    if (p is ScrollableControl && ((ScrollableControl)p).AutoScroll) break;
                }
            };
            return cmb;
        }

        private ComboBox CreateCharacterSetCombo(int initialWidthBase = 280)
        {
            var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(initialWidthBase) };
            cmb.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("BIG5-HKSCS", T("常用字集（Big5 + 香港 HKSCS，預設）", "常用字符集（Big5 + 香港 HKSCS，默认）", "Big5 + HK HKSCS (Hide Rare, Default)")),
                new KeyValuePair<string, string>("", T("全部 Unicode 字元", "全部 Unicode 字符", "All Unicode Characters")),
                new KeyValuePair<string, string>("BIG-5", T("僅傳統 Big5 字集", "仅传统 Big5 字符集", "Traditional Big5 Only"))
            });
            cmb.DisplayMember = "Value";
            cmb.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressDirty || _loadingGenericPane || cmb.SelectedIndex < 0) return;
                cmb.Tag = null;
            };
            cmb.SizeChanged += (s, e) =>
            {
                for (Control p = cmb.Parent; p != null; p = p.Parent)
                {
                    p.PerformLayout();
                    if (p is ScrollableControl && ((ScrollableControl)p).AutoScroll) break;
                }
            };
            return cmb;
        }

        private static TableModuleKind GetTableModuleKind(string moduleId)
        {
            if (string.Equals(moduleId, "BlendedMixed", StringComparison.OrdinalIgnoreCase))
                return TableModuleKind.BlendedMixed;
            if (string.Equals(moduleId, "Generic-cj-cin", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(moduleId, "Generic-cj5-hk-cin", StringComparison.OrdinalIgnoreCase))
                return TableModuleKind.Cangjie;
            if (string.Equals(moduleId, "Generic-simplex-cin", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(moduleId, "Generic-simplex5-hk-cin", StringComparison.OrdinalIgnoreCase))
                return TableModuleKind.Quick;
            if (string.Equals(moduleId, "Generic-NewYale-cin", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(moduleId, "Generic-Relaxhk-cin", StringComparison.OrdinalIgnoreCase))
                return TableModuleKind.CantoneseCin;
            if (string.Equals(moduleId, "Generic-stroke5-cin", StringComparison.OrdinalIgnoreCase))
                return TableModuleKind.Stroke5;
            return TableModuleKind.CustomCin;
        }

        private Panel BuildMixedAndTablesTab()
        {
            var page = SuspendBox(new Panel());

            var outer = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 2,
                RowCount = 2,
                Padding = SPad(10, 4, 10, 6)
            });
            outer.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, WinFormsDpiHelper.ScaleF(228f, _dpiScale)));
            outer.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            outer.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            outer.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));

            var header = new Label
            {
                Text = T("混合輸入與碼表設定", "混合输入与码表设置", "Mixed Input & Table Settings"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(0, 0, 0, 6)
            };
            outer.SetColumnSpan(header, 2);
            outer.Controls.Add(header, 0, 0);

            // Left pane: canonical v1.2.1 ordered Mixed + built-in .cin + custom .cin list + Import / Remove
            var leftPanel = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                RowCount = 2,
                Margin = SPad(0, 0, 12, 0)
            });
            leftPanel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            leftPanel.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            leftPanel.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _lstGenericModules = new ListBox
            {
                Dock = DockStyle.Fill,
                IntegralHeight = false
            };
            _lstGenericModules.SelectedIndexChanged += OnGenericModuleSelectedIndexChanged;
            leftPanel.Controls.Add(_lstGenericModules, 0, 0);

            var leftButtons = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                Margin = new Padding(0),
                Padding = SPad(0, 6, 0, 0),
                WrapContents = false
            });
            _btnGenericImport = new Button
            {
                Text = T("匯入 .cin...", "导入 .cin...", "Import .cin..."),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(98, 28),
                Padding = SPad(6, 2, 6, 2),
                Margin = SPad(0, 0, 6, 0)
            };
            _btnGenericImport.Click += (s, e) => InstallCinDialog();

            _btnGenericRemove = new Button
            {
                Text = T("移除", "移除", "Remove"),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(72, 28),
                Padding = SPad(6, 2, 6, 2),
                Margin = new Padding(0)
            };
            _btnGenericRemove.Click += (s, e) => RemoveSelectedGenericCinDialog();

            leftButtons.Controls.Add(_btnGenericImport);
            leftButtons.Controls.Add(_btnGenericRemove);
            leftPanel.Controls.Add(leftButtons, 0, 1);
            outer.Controls.Add(leftPanel, 0, 1);

            // Right pane: contextual detail pane driven by TableModuleKind
            var rightScroll = SuspendBox(new Panel
            {
                Dock = DockStyle.Fill,
                AutoScroll = true,
                Margin = new Padding(0)
            });
            var rightPanel = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 7
            });
            rightPanel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 7; ++r)
            {
                rightPanel.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            }

            _lblGenericTitle = new Label
            {
                Text = string.Empty,
                Font = F(10.5f, FontStyle.Bold),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 0, 0, 2)
            };
            rightPanel.Controls.Add(_lblGenericTitle, 0, 0);

            _lblGenericSubtitle = new Label
            {
                Text = string.Empty,
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 0, 0, 8)
            };
            rightPanel.Controls.Add(_lblGenericSubtitle, 0, 1);

            // Contextual Group A (BlendedMixed only)
            _grpBlended = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("混合輸入設定", "混合输入设置", "Mixed Input Settings"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 10),
                Margin = SPad(0, 0, 0, 8),
                Visible = false
            });
            var blendedLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                ColumnCount = 1,
                RowCount = 6
            });
            blendedLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 6; ++r) blendedLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            blendedLayout.Controls.Add(new Label
            {
                Text = T("混合輸入倉頡字碼：", "混合输入仓颉字码：", "Mixed Cangjie Table:"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            }, 0, 0);
            _cmbBlendedCjGen = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(320), Margin = SPad(2, 2, 2, 6) };
            _cmbBlendedCjGen.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("3", T("三代優先（預設，支援三代＋五代字碼）", "三代优先（默认，支持三代＋五代字码）", "Cangjie 3 Priority (Default, CJ3 + CJ5)")),
                new KeyValuePair<string, string>("5", T("五代優先（香港字形，支援五代＋三代字碼）", "五代优先（香港字形，支持五代＋三代字码）", "Cangjie 5 Priority (HK, CJ5 + CJ3)"))
            });
            _cmbBlendedCjGen.DisplayMember = "Value";
            _cmbBlendedCjGen.SelectedIndexChanged += OnGenericOptionChanged;
            blendedLayout.Controls.Add(_cmbBlendedCjGen, 0, 1);

            blendedLayout.Controls.Add(new Label
            {
                Text = T("空白鍵功能：", "空格键功能：", "Space Key:"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            }, 0, 2);
            _cmbBlendedSpaceMode = CreateSpaceKeyModeCombo(false);
            _cmbBlendedSpaceMode.Margin = SPad(2, 2, 2, 8);
            _cmbBlendedSpaceMode.SelectedIndexChanged += OnGenericOptionChanged;
            blendedLayout.Controls.Add(_cmbBlendedSpaceMode, 0, 3);

            _lblBlendedGlobalStatus = new Label
            {
                Text = string.Empty,
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 2, 2, 4)
            };
            blendedLayout.Controls.Add(_lblBlendedGlobalStatus, 0, 4);

            _lnkGeneralAssocEn = new LinkLabel
            {
                Text = T("在「一般」分頁調整聯想詞與英譯設定 →", "在“常规”分页调整联想词与英译设置 →", "Configure Associated Phrases & English Translation in General →"),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 2, 2, 2)
            };
            _lnkGeneralAssocEn.LinkClicked += (s, e) => SelectPage(_tabGeneral);
            blendedLayout.Controls.Add(_lnkGeneralAssocEn, 0, 5);

            _grpBlended.Controls.Add(blendedLayout);
            rightPanel.Controls.Add(_grpBlended, 0, 2);

            // Contextual Group B (visible only for Generic-stroke5-cin): Right-hand UIOJKL & G6 One-Handed Numpad Mode
            _grpGenStroke5Numpad = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("五筆畫鍵位與小鍵盤模式", "五笔画键位与小键盘模式", "5-Stroke Keymap && Numpad Options"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 8),
                Margin = SPad(0, 0, 0, 8),
                Visible = false
            });
            var stroke5NumpadLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                ColumnCount = 1,
                RowCount = 4
            });
            stroke5NumpadLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 4; ++r) stroke5NumpadLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _chkGenStroke5Uiojkl = new CheckBox
            {
                Text = T("右側字母鍵改用 UIOJKL 模式（六碼／T5）", "右侧字母键改用 UIOJKL 模式（六码／T5）", "Use UIOJKL right-hand layout (G6 / T5)"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 2)
            };
            _chkGenStroke5Uiojkl.CheckedChanged += OnGenericOptionChanged;
            _lblGenStroke5UiojklHint = new Label
            {
                Text = T(
                    "啟用後：U I O J K = 一 丨 丿 丶 乛 · L = * 萬用（未勾選時預設為 macOS JKLUIO：J K L U I = 一 丨 丿 丶 乛 · O = * 萬用；標準 hspnz 與 wsadz 均維持不變）。",
                    "启用后：U I O J K = 一 丨 丿 丶 乛 · L = * 万用（未勾选时默认为 macOS JKLUIO：J K L U I = 一 丨 丿 丶 乛 · O = * 万用；标准 hspnz 与 wsadz 均维持不变）。",
                    "When enabled: U I O J K = 一 丨 丿 丶 乛 · L = * wildcard (default unchecked uses macOS JKLUIO: J K L U I = 一 丨 丿 丶 乛 · O = * wildcard; hspnz & wsadz stay active)."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 1, 2, 6)
            };
            _chkGenStroke5Numpad = new CheckBox
            {
                Text = T("啟用數字小鍵盤單手筆畫（需開啟 NumLock）", "启用数字小键盘单手笔画（需开启 NumLock）", "One-handed Numpad strokes (NumLock on)"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 3)
            };
            _chkGenStroke5Numpad.CheckedChanged += OnGenericOptionChanged;
            _lblGenStroke5NumpadHint = new Label
            {
                Text = T(
                    "7 8 9 4 5 = 一 丨 丿 丶 乛 · 6 = * 萬用 · . = 刪筆／返回 · Enter 送出 · 按 0 鎖定後以 1–9 選字、+ / -（或 * /）翻頁。啟用後於五筆畫中文模式下小鍵盤不直接輸出數字。",
                    "7 8 9 4 5 = 一 丨 丿 丶 乛 · 6 = * 万用 · . = 删笔／返回 · Enter 送出 · 按 0 锁定后以 1–9 选字、+ / -（或 * /）翻页。启用后于五笔画中文模式下小键盘不直接输出数字。",
                    "7 8 9 4 5 = 一 丨 丿 丶 乛 · 6 = * wildcard · . = delete / unlock · Enter = commit · 0 = lock for 1–9 selection & + / - (or * /) paging. When enabled, Numpad inputs strokes instead of digits in 5-Stroke Chinese mode."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 2, 2, 2)
            };
            stroke5NumpadLayout.Controls.Add(_chkGenStroke5Uiojkl, 0, 0);
            stroke5NumpadLayout.Controls.Add(_lblGenStroke5UiojklHint, 0, 1);
            stroke5NumpadLayout.Controls.Add(_chkGenStroke5Numpad, 0, 2);
            stroke5NumpadLayout.Controls.Add(_lblGenStroke5NumpadHint, 0, 3);
            _grpGenStroke5Numpad.Controls.Add(stroke5NumpadLayout);
            rightPanel.Controls.Add(_grpGenStroke5Numpad, 0, 3);

            // Contextual Group C: Table & Character Set (all .cin modules)
            _grpGenBasic = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("碼表與字元集", "码表与字符集", "Table && Character Set"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 8),
                Margin = SPad(0, 0, 0, 8)
            });
            var basicLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                ColumnCount = 1,
                RowCount = 8
            });
            basicLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 8; ++r) basicLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _lblGenCharSet = new Label
            {
                Text = T("輸出字元集範圍：", "输出字符集范围：", "Character Set:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left | AnchorStyles.Top,
                Margin = SPad(2, 2, 2, 2)
            };
            basicLayout.Controls.Add(_lblGenCharSet, 0, 0);
            _cmbGenCharSet = CreateCharacterSetCombo(280);
            _cmbGenCharSet.Anchor = AnchorStyles.Left | AnchorStyles.Top;
            _cmbGenCharSet.Margin = SPad(2, 2, 2, 4);
            _cmbGenCharSet.SelectedIndexChanged += OnGenericOptionChanged;
            basicLayout.Controls.Add(_cmbGenCharSet, 0, 1);

            _lblGenMaxLen = new Label
            {
                Text = T("最大字碼長度：", "最大字码长度：", "Maximum code length:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left | AnchorStyles.Top,
                Margin = SPad(2, 4, 2, 2)
            };
            basicLayout.Controls.Add(_lblGenMaxLen, 0, 2);
            _numGenMaxLen = new NumericUpDown
            {
                Minimum = 1,
                Maximum = 100,
                Value = 20,
                Width = S(80),
                Anchor = AnchorStyles.Left | AnchorStyles.Top,
                Margin = SPad(2, 2, 2, 4)
            };
            _numGenMaxLen.ValueChanged += OnGenericOptionChanged;
            basicLayout.Controls.Add(_numGenMaxLen, 0, 3);

            basicLayout.Controls.Add(new Label
            {
                Text = T("空白鍵功能：", "空格键功能：", "Space Key:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left | AnchorStyles.Top,
                Margin = SPad(2, 4, 2, 2)
            }, 0, 4);
            _cmbGenSpaceMode = CreateSpaceKeyModeCombo(false);
            _cmbGenSpaceMode.Anchor = AnchorStyles.Left | AnchorStyles.Top;
            _cmbGenSpaceMode.Margin = SPad(2, 2, 2, 4);
            _cmbGenSpaceMode.SelectedIndexChanged += OnGenericOptionChanged;
            basicLayout.Controls.Add(_cmbGenSpaceMode, 0, 5);

            basicLayout.Controls.Add(new Label
            {
                Text = T("標點符號樣式：", "标点符号样式：", "Punctuation Style:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left | AnchorStyles.Top,
                Margin = SPad(2, 4, 2, 2)
            }, 0, 6);
            _cmbGenPunctStyle = CreatePunctuationStyleCombo(260);
            _cmbGenPunctStyle.Anchor = AnchorStyles.Left | AnchorStyles.Top;
            _cmbGenPunctStyle.Margin = SPad(2, 2, 2, 4);
            _cmbGenPunctStyle.SelectedIndexChanged += OnGenericOptionChanged;
            basicLayout.Controls.Add(_cmbGenPunctStyle, 0, 7);

            _grpGenBasic.Controls.Add(basicLayout);
            rightPanel.Controls.Add(_grpGenBasic, 0, 4);

            // Contextual Group D: Typing & Composing (plain-language 2-way radio choice; zero apology prose)
            _grpGenTyping = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("打字與組字方式", "打字与组字方式", "Typing && Composing"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 8),
                Margin = SPad(0, 0, 0, 8)
            });
            var typingLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 8
            });
            typingLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 8; ++r) typingLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            typingLayout.Controls.Add(new Label
            {
                Text = T("組字顯示方式：", "组字显示方式：", "Compose Display Mode:"),
                AutoSize = true,
                UseMnemonic = false,
                ForeColor = Color.FromArgb(51, 65, 85),
                Margin = SPad(2, 2, 2, 2)
            }, 0, 0);

            _rbGenComposeLive = new RadioButton
            {
                Text = T("邊打邊即時預覽候選字（免按空白鍵）", "边打边实时预览候选字（免按空格键）", "Show candidates live while typing"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(8, 2, 2, 2)
            };
            _rbGenComposeManual = new RadioButton
            {
                Text = T("打完碼後按空白鍵組字（傳統碼表）", "打完码后按空格键组字（传统码表）", "Compose on Space (classic table style)"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(8, 2, 2, 2)
            };
            _chkGenClearOnError = new CheckBox
            {
                Text = T("查無字碼時自動清除字根", "查无字码时自动清除字根", "Clear code automatically when no match"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(26, 0, 2, 4)
            };
            _rbGenComposeLive.CheckedChanged += (s, e) =>
            {
                if (_loadingGenericPane || _suppressDirty || !_rbGenComposeLive.Checked) return;
                UpdateGenericComposeDependentState();
                CommitActiveGenericControlsToDoc();
                MarkDirty();
            };
            _rbGenComposeManual.CheckedChanged += (s, e) =>
            {
                if (_loadingGenericPane || _suppressDirty || !_rbGenComposeManual.Checked) return;
                UpdateGenericComposeDependentState();
                CommitActiveGenericControlsToDoc();
                MarkDirty();
            };
            _chkGenClearOnError.CheckedChanged += OnGenericOptionChanged;

            _chkGenDynamicFreq = new CheckBox
            {
                Text = T("記憶常用候選字順序（常用優先）", "记忆常用候选字顺序（常用优先）", "Remember frequently chosen candidates"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 3)
            };
            _chkGenCommitAtMax = new CheckBox
            {
                Text = T("打滿 5 碼自動送出唯一候選字", "打满 5 码自动送出唯一候选字", "Auto-commit at maximum code length"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 3)
            };
            _chkGenWildcard = new CheckBox
            {
                Text = T("啟用萬用字元 (* / ?，如 a*c)", "启用通配符 (* / ?，如 a*c)", "Enable wildcards (* / ?, e.g. a*c)"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 3)
            };
            _chkGenShiftUppercase = new CheckBox
            {
                Text = T("按 Shift + 字母輸出大寫英文", "按 Shift + 字母输出大写英文", "Shift + Letter outputs uppercase English"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 3, 2, 2)
            };

            _chkGenDynamicFreq.CheckedChanged += OnGenericOptionChanged;
            _chkGenCommitAtMax.CheckedChanged += OnGenericOptionChanged;
            _chkGenWildcard.CheckedChanged += OnGenericWildcardCheckedChanged;
            _chkGenShiftUppercase.CheckedChanged += OnGenericOptionChanged;

            typingLayout.Controls.Add(_rbGenComposeLive, 0, 1);
            typingLayout.Controls.Add(_rbGenComposeManual, 0, 2);
            typingLayout.Controls.Add(_chkGenClearOnError, 0, 3);
            typingLayout.Controls.Add(_chkGenDynamicFreq, 0, 4);
            typingLayout.Controls.Add(_chkGenCommitAtMax, 0, 5);
            typingLayout.Controls.Add(_chkGenWildcard, 0, 6);
            typingLayout.Controls.Add(_chkGenShiftUppercase, 0, 7);
            _grpGenTyping.Controls.Add(typingLayout);
            rightPanel.Controls.Add(_grpGenTyping, 0, 5);

            // Contextual Group E: Custom .cin Wildcard characters (visible ONLY for CustomCin)
            _grpGenWildcard = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("自訂萬用字元", "自定义通配符", "Custom Wildcards"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 6, 10, 8),
                Visible = false
            });
            var wcGrid = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 2,
                RowCount = 2
            });
            wcGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            wcGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            wcGrid.Controls.Add(new Label
            {
                Text = T("單一長度萬用字元：", "单一长度通配符：", "Match one char:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left,
                Margin = SPad(2, 6, 10, 6)
            }, 0, 0);
            _txtGenMatchOne = new TextBox { MaxLength = 1, Width = S(56), Margin = SPad(2, 3, 2, 3) };
            _txtGenMatchOne.MouseDown += (s, e) => _txtGenMatchOne.SelectAll();
            _txtGenMatchOne.TextChanged += OnGenericOptionChanged;
            wcGrid.Controls.Add(_txtGenMatchOne, 1, 0);

            wcGrid.Controls.Add(new Label
            {
                Text = T("不限長度萬用字元：", "不限长度通配符：", "Match zero or more:"),
                AutoSize = true,
                UseMnemonic = false,
                Anchor = AnchorStyles.Left,
                Margin = SPad(2, 6, 10, 6)
            }, 0, 1);
            _txtGenMatchMore = new TextBox { MaxLength = 1, Width = S(56), Margin = SPad(2, 3, 2, 3) };
            _txtGenMatchMore.MouseDown += (s, e) => _txtGenMatchMore.SelectAll();
            _txtGenMatchMore.TextChanged += OnGenericOptionChanged;
            wcGrid.Controls.Add(_txtGenMatchMore, 1, 1);

            _grpGenWildcard.Controls.Add(wcGrid);
            rightPanel.Controls.Add(_grpGenWildcard, 0, 6);

            rightScroll.Controls.Add(rightPanel);
            outer.Controls.Add(rightScroll, 1, 1);
            page.Controls.Add(outer);
            return page;
        }

        private void UpdateGenericComposeDependentState()
        {
            if (_chkGenClearOnError != null && _rbGenComposeManual != null)
            {
                _chkGenClearOnError.Enabled = _rbGenComposeManual.Checked;
            }
        }

        internal static bool TryParseCandidateColorValue(string raw, out Color color)
        {
            color = Color.Empty;
            if (string.IsNullOrWhiteSpace(raw)) return false;
            string trimmed = raw.Trim();

            // Support legacy Yahoo! KeyKey 1.1.2528 serialized forms:
            //   "Color <signed_or_unsigned_32bit_argb>" (e.g. "Color -16711936")
            //   "Color <r> <g> <b>" (decimal 0..255 triplet)
            string[] tokens = trimmed.Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
            if (tokens.Length == 2 && string.Equals(tokens[0], "Color", StringComparison.OrdinalIgnoreCase))
            {
                long argbSigned;
                if (long.TryParse(tokens[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out argbSigned) &&
                    argbSigned >= int.MinValue && argbSigned <= uint.MaxValue)
                {
                    uint argb = unchecked((uint)argbSigned);
                    color = Color.FromArgb(255, (int)((argb >> 16) & 0xFF), (int)((argb >> 8) & 0xFF), (int)(argb & 0xFF));
                    return true;
                }
            }
            else if (tokens.Length == 4 && string.Equals(tokens[0], "Color", StringComparison.OrdinalIgnoreCase))
            {
                int r, g, b;
                if (int.TryParse(tokens[1], NumberStyles.None, CultureInfo.InvariantCulture, out r) &&
                    int.TryParse(tokens[2], NumberStyles.None, CultureInfo.InvariantCulture, out g) &&
                    int.TryParse(tokens[3], NumberStyles.None, CultureInfo.InvariantCulture, out b) &&
                    r <= 255 && g <= 255 && b <= 255)
                {
                    color = Color.FromArgb(255, r, g, b);
                    return true;
                }
            }

            string compact = trimmed.Replace(" ", string.Empty).Replace("\t", string.Empty);
            if (compact.Length == 0 ||
                string.Equals(compact, "default", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(compact, "auto", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(compact, "themedefault", StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            if (compact.StartsWith("#", StringComparison.Ordinal) && compact.Length == 4)
            {
                int rgbShort;
                if (int.TryParse(compact.Substring(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out rgbShort))
                {
                    int rNib = (rgbShort >> 8) & 0xF;
                    int gNib = (rgbShort >> 4) & 0xF;
                    int bNib = rgbShort & 0xF;
                    color = Color.FromArgb(255, (rNib << 4) | rNib, (gNib << 4) | gNib, (bNib << 4) | bNib);
                    return true;
                }
            }
            if (compact.StartsWith("#", StringComparison.Ordinal) && compact.Length == 7)
            {
                int rgb;
                if (int.TryParse(compact.Substring(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out rgb))
                {
                    color = Color.FromArgb(255, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
                    return true;
                }
            }
            if (string.Equals(compact, "Purple", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(128, 0, 128); return true; }
            if (string.Equals(compact, "Blue", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(37, 99, 235); return true; }
            if (string.Equals(compact, "Green", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(22, 163, 74); return true; }
            if (string.Equals(compact, "Red", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(220, 38, 38); return true; }
            if (string.Equals(compact, "Orange", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(234, 88, 12); return true; }
            if (string.Equals(compact, "Yellow", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(202, 138, 4); return true; }
            if (string.Equals(compact, "Black", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(24, 24, 28); return true; }
            if (string.Equals(compact, "DarkGray", StringComparison.OrdinalIgnoreCase) || string.Equals(compact, "DarkGrey", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(51, 51, 58); return true; }
            if (string.Equals(compact, "LightGray", StringComparison.OrdinalIgnoreCase) || string.Equals(compact, "LightGrey", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(226, 232, 240); return true; }
            if (string.Equals(compact, "Gray", StringComparison.OrdinalIgnoreCase) || string.Equals(compact, "Grey", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(82, 84, 92); return true; }
            if (string.Equals(compact, "White", StringComparison.OrdinalIgnoreCase)) { color = Color.FromArgb(252, 252, 254); return true; }
            return false;
        }

        private static string FormatHexColor(Color c)
        {
            return string.Format(CultureInfo.InvariantCulture, "#{0:X2}{1:X2}{2:X2}", c.R, c.G, c.B);
        }

        private ComboBox CreateCandidateColorCombo()
        {
            var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(150) };
            cmb.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("", T("跟隨主題預設", "跟随主题默认", "Theme Default")),
                new KeyValuePair<string, string>("Purple", T("紫色 (Purple)", "紫色 (Purple)", "Purple")),
                new KeyValuePair<string, string>("Blue", T("藍色 (Blue)", "蓝色 (Blue)", "Blue")),
                new KeyValuePair<string, string>("Green", T("綠色 (Green)", "绿色 (Green)", "Green")),
                new KeyValuePair<string, string>("Red", T("紅色 (Red)", "红色 (Red)", "Red")),
                new KeyValuePair<string, string>("Orange", T("橙色 (Orange)", "橙色 (Orange)", "Orange")),
                new KeyValuePair<string, string>("Yellow", T("黃色 (Yellow)", "黄色 (Yellow)", "Yellow")),
                new KeyValuePair<string, string>("Black", T("黑色 (Black)", "黑色 (Black)", "Black")),
                new KeyValuePair<string, string>("DarkGray", T("深灰 (DarkGray)", "深灰 (DarkGray)", "Dark Gray")),
                new KeyValuePair<string, string>("LightGray", T("淺灰 (LightGray)", "浅灰 (LightGray)", "Light Gray")),
                new KeyValuePair<string, string>("White", T("白色 (White)", "白色 (White)", "White"))
            });
            cmb.DisplayMember = "Value";
            cmb.SizeChanged += (s, e) =>
            {
                for (Control p = cmb.Parent; p != null; p = p.Parent)
                {
                    p.PerformLayout();
                    if (p is ScrollableControl && ((ScrollableControl)p).AutoScroll) break;
                }
            };
            return cmb;
        }

        private FlowLayoutPanel CreateCandidateColorPickerRow(
            ComboBox cmb,
            out ColorSwatchButton swatch,
            Func<string> getPrev,
            Action<string> setPrev)
        {
            var row = SuspendBox(new FlowLayoutPanel
            {
                AutoSize = true,
                AutoSizeMode = AutoSizeMode.GrowAndShrink,
                WrapContents = false,
                FlowDirection = FlowDirection.LeftToRight,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });

            cmb.Anchor = AnchorStyles.Left;
            cmb.Margin = SPad(0, 1, 6, 1);

            var localSwatch = new ColorSwatchButton(
                () => EffectiveCandidateColorKey(cmb),
                () => T("自動", "自动", "Auto"),
                () => _dpiScale)
            {
                Size = SSize(52, 24),
                Anchor = AnchorStyles.Left,
                Margin = SPad(0, 1, 0, 1),
                AccessibleName = T("自訂色彩調色盤", "自定义色彩调色盘", "Custom Color Picker")
            };

            cmb.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressDirty || _suppressColorDialog)
                {
                    localSwatch.Invalidate();
                    if (_previewPanel != null) _previewPanel.Invalidate();
                    return;
                }
                if (cmb.SelectedIndex < 0) return;
                string key = SelectedComboKey(cmb, string.Empty);
                bool changed = !string.Equals(getPrev(), key, StringComparison.OrdinalIgnoreCase);
                cmb.Tag = null;
                setPrev(key);
                localSwatch.Invalidate();
                if (_previewPanel != null) _previewPanel.Invalidate();
                if (changed) MarkDirty();
            };
            localSwatch.Click += (s, e) => OpenCustomCandidateColorDialog(cmb, localSwatch, getPrev, setPrev);

            row.Controls.Add(cmb);
            row.Controls.Add(localSwatch);
            swatch = localSwatch;
            return row;
        }

        private void OpenCustomCandidateColorDialog(
            ComboBox cmb,
            ColorSwatchButton swatch,
            Func<string> getPrev,
            Action<string> setPrev)
        {
            if (_suppressDirty || _suppressColorDialog) return;
            Color initial;
            if (!TryParseCandidateColorValue(EffectiveCandidateColorKey(cmb), out initial) &&
                !TryParseCandidateColorValue(getPrev(), out initial))
            {
                initial = Color.FromArgb(128, 0, 128);
            }
            using (var dlg = new ColorDialog
            {
                FullOpen = true,
                AnyColor = true,
                Color = initial
            })
            {
                if (dlg.ShowDialog(this) == DialogResult.OK)
                {
                    string hex = FormatHexColor(dlg.Color);
                    bool changed = !string.Equals(getPrev(), hex, StringComparison.OrdinalIgnoreCase);
                    SelectCandidateColorCombo(cmb, swatch, hex, setPrev);
                    if (_previewPanel != null) _previewPanel.Invalidate();
                    if (changed) MarkDirty();
                }
                else
                {
                    SelectCandidateColorCombo(cmb, swatch, getPrev(), setPrev);
                    if (_previewPanel != null) _previewPanel.Invalidate();
                }
            }
        }

        private void SelectCandidateColorCombo(ComboBox cmb, ColorSwatchButton swatch, string raw, Action<string> setPrev)
        {
            if (cmb == null) return;
            bool prevSuppress = _suppressColorDialog;
            _suppressColorDialog = true;
            try
            {
                string trimmed = (raw ?? string.Empty).Trim();
                if (trimmed.Length == 0 ||
                    string.Equals(trimmed, "default", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(trimmed, "auto", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(trimmed, "themedefault", StringComparison.OrdinalIgnoreCase))
                {
                    cmb.Tag = null;
                    SelectComboByKey(cmb, string.Empty);
                    if (setPrev != null) setPrev(string.Empty);
                    return;
                }

                for (int i = 0; i < cmb.Items.Count; ++i)
                {
                    if (cmb.Items[i] is KeyValuePair<string, string>)
                    {
                        var kv = (KeyValuePair<string, string>)cmb.Items[i];
                        if (string.Equals(kv.Key, trimmed, StringComparison.OrdinalIgnoreCase))
                        {
                            cmb.Tag = null;
                            cmb.SelectedIndex = i;
                            if (setPrev != null) setPrev(kv.Key);
                            return;
                        }
                    }
                }

                Color parsed;
                if (TryParseCandidateColorValue(trimmed, out parsed))
                {
                    string hex = FormatHexColor(parsed);
                    cmb.Tag = hex;
                    cmb.SelectedIndex = -1;
                    if (setPrev != null) setPrev(hex);
                    return;
                }

                cmb.Tag = null;
                SelectComboByKey(cmb, string.Empty);
                if (setPrev != null) setPrev(string.Empty);
            }
            finally
            {
                _suppressColorDialog = prevSuppress;
                if (swatch != null) swatch.Invalidate();
            }
        }

        private static string EffectiveCandidateColorKey(ComboBox cmb)
        {
            if (cmb == null) return string.Empty;
            string custom = cmb.Tag as string;
            if (!string.IsNullOrEmpty(custom))
            {
                return custom;
            }
            return SelectedComboKey(cmb, string.Empty);
        }

        private void RefreshFloatingBarDependentState()
        {
            if (_chkTransparentBar != null && _chkShowFloatingBar != null)
            {
                _chkTransparentBar.Enabled = _chkShowFloatingBar.Checked;
            }
        }

        private Panel BuildAppearanceTab()
        {
            var page = SuspendBox(new Panel { AutoScroll = true, Padding = SPad(8, 2, 8, 4) });
            var stack = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 3
            });
            stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            stack.Controls.Add(new Label
            {
                Text = T("外觀與提示回饋", "外观与提示反馈", "Appearance & Feedback"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(4, 1, 4, 6)
            }, 0, 0);

            // Top band: side-by-side 2-column Candidate Window Style (left) | Sticky Live Preview (right)
            var topBand = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 2,
                RowCount = 1,
                Margin = SPad(0, 0, 0, 8),
                Padding = new Padding(0)
            });
            topBand.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 62f));
            topBand.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 38f));
            topBand.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            var grpStyle = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("候選字視窗樣式", "候选字窗口样式", "Candidate Window Style"),
                Dock = DockStyle.Fill,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 8),
                Margin = SPad(2, 0, 8, 0)
            });
            var grid = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2 });
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            _cmbCandOrientation = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(200) };
            _cmbCandOrientation.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("vertical", T("直式候選窗（經典）", "竖式候选窗（经典）", "Vertical (Classic KeyKey)")),
                new KeyValuePair<string, string>("horizontal", T("橫式候選窗（Win11）", "横式候选窗（Win11）", "Horizontal (Win11)"))
            });
            _cmbCandOrientation.DisplayMember = "Value";
            AddRow(grid, T("排列方向：", "排列方向：", "Layout:"), _cmbCandOrientation);

            _cmbTheme = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(200) };
            _cmbTheme.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Auto", T("跟隨 Windows 主題", "跟随 Windows 主题", "Follow Windows Theme")),
                new KeyValuePair<string, string>("Dark", T("深色 Fluent 主題", "深色 Fluent 主题", "Dark Fluent")),
                new KeyValuePair<string, string>("Light", T("淺色 Fluent 主題", "浅色 Fluent 主题", "Light Fluent")),
                new KeyValuePair<string, string>("Classic", T("經典 KeyKey 紫黑", "经典 KeyKey 紫黑", "Classic Purple Dark"))
            });
            _cmbTheme.DisplayMember = "Value";
            AddRow(grid, T("配色主題：", "配色主题：", "Theme:"), _cmbTheme);

            _numFontSize = new NumericUpDown { Minimum = 11, Maximum = 28, Value = 14, Width = S(84) };
            AddRow(grid, T("字體大小 (pt)：", "字体大小 (pt)：", "Font Size (pt):"), _numFontSize);

            _cmbHighlightColor = CreateCandidateColorCombo();
            AddRow(
                grid,
                T("選取反白：", "选中高亮：", "Highlight:"),
                CreateCandidateColorPickerRow(
                    _cmbHighlightColor,
                    out _swatchHighlightColor,
                    () => _prevHighlightColorKey,
                    v => _prevHighlightColorKey = v));

            _cmbCandBgColor = CreateCandidateColorCombo();
            AddRow(
                grid,
                T("視窗背景：", "窗口背景：", "Background:"),
                CreateCandidateColorPickerRow(
                    _cmbCandBgColor,
                    out _swatchCandBgColor,
                    () => _prevCandBgColorKey,
                    v => _prevCandBgColorKey = v));

            _cmbCandTextColor = CreateCandidateColorCombo();
            AddRow(
                grid,
                T("候選文字：", "候选文字：", "Text Color:"),
                CreateCandidateColorPickerRow(
                    _cmbCandTextColor,
                    out _swatchCandTextColor,
                    () => _prevCandTextColorKey,
                    v => _prevCandTextColorKey = v));

            AddRow(grid, null, new Label
            {
                Text = T("點選右側色塊可開啟調色盤自訂色彩。", "点击右侧色块可打开调色盘自定义色彩。", "Click a swatch on the right to pick any custom color."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill
            });

            grpStyle.Controls.Add(grid);
            topBand.Controls.Add(grpStyle, 0, 0);

            var grpPreview = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("即時候選字預覽", "实时候选字预览", "Live Preview"),
                Dock = DockStyle.Fill,
                Padding = SPad(8, 6, 8, 8),
                Margin = SPad(0, 0, 2, 0)
            });
            _previewPanel = new CandidatePreviewPanel
            {
                Dock = DockStyle.Fill,
                MinimumSize = SSize(190, 165),
                GetThemeMode = () => SelectedComboKey(_cmbTheme, "Auto"),
                GetHorizontal = () => string.Equals(SelectedComboKey(_cmbCandOrientation, "vertical"), "horizontal", StringComparison.Ordinal),
                GetFontSize = () => (int)_numFontSize.Value,
                GetDpiScale = () => _dpiScale,
                GetHighlightColor = () => EffectiveCandidateColorKey(_cmbHighlightColor),
                GetBackgroundColor = () => EffectiveCandidateColorKey(_cmbCandBgColor),
                GetTextColor = () => EffectiveCandidateColorKey(_cmbCandTextColor)
            };
            _cmbCandOrientation.SelectedIndexChanged += (s, e) => _previewPanel.Invalidate();
            _cmbTheme.SelectedIndexChanged += (s, e) => _previewPanel.Invalidate();
            _numFontSize.ValueChanged += (s, e) => _previewPanel.Invalidate();
            grpPreview.Controls.Add(_previewPanel);
            topBand.Controls.Add(grpPreview, 1, 0);

            stack.Controls.Add(topBand, 0, 1);

            // Bottom full-width band: Floating Bar, On-Screen Notifications, Punctuation Keyboard & Alert Sound
            var grpFeedback = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("浮動列與提示回饋", "浮动栏与提示反馈", "Floating Bar && Feedback"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 8),
                Margin = SPad(2, 0, 2, 4)
            });
            var fbGrid = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 6
            });
            fbGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            for (int r = 0; r < 6; ++r) fbGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _chkShowFloatingBar = new CheckBox
            {
                Text = T("顯示桌面浮動語言列（切換輸入法、中／英、全／半形與設定）", "显示桌面浮动语言栏（切换输入法、中／英、全／半角与设置）", "Show desktop floating language bar (IM, width, settings)."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            };
            _chkShowFloatingBar.CheckedChanged += (s, e) => RefreshFloatingBarDependentState();

            _chkTransparentBar = new CheckBox
            {
                Text = T("使用半透明浮動語言列（游標移上時恢復不透明）", "使用半透明浮动语言栏（鼠标悬停时恢复不透明）", "Use transparent floating bar (opaque on hover)."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(22, 0, 2, 4)
            };

            _chkShowNotify = new CheckBox
            {
                Text = T("切換輸入法或中／英模式時顯示畫面提示視窗", "切换输入法或中／英模式时显示画面提示窗口", "Show on-screen toast when switching input method or mode."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            };

            _chkFloatingInputBuffer = new CheckBox
            {
                Text = T("在游標旁獨立小視窗顯示組字區（不支援內嵌組字的程式會自動啟用）", "在光标旁独立小窗口显示组字区（不支持内嵌组字的程序会自动启用）", "Show composing text in a floating box near cursor (auto-enabled when needed)."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            };

            _chkKeyboardFollowCursor = new CheckBox
            {
                Text = T("螢幕標點符號鍵盤跟隨游標位置 (Ctrl + Alt + ,)", "屏幕标点符号键盘跟随光标位置 (Ctrl + Alt + ,)", "Screen punctuation keyboard follows cursor position (Ctrl + Alt + ,)."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            };

            _chkPlayErrorSound = new CheckBox
            {
                Text = T("打字錯誤或組字無效時發出提示音", "打字错误或组字无效时发出提示音", "Play alert sound on typing error."),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            };

            fbGrid.Controls.Add(_chkShowFloatingBar, 0, 0);
            fbGrid.Controls.Add(_chkTransparentBar, 0, 1);
            fbGrid.Controls.Add(_chkShowNotify, 0, 2);
            fbGrid.Controls.Add(_chkFloatingInputBuffer, 0, 3);
            fbGrid.Controls.Add(_chkKeyboardFollowCursor, 0, 4);
            fbGrid.Controls.Add(_chkPlayErrorSound, 0, 5);
            grpFeedback.Controls.Add(fbGrid);
            stack.Controls.Add(grpFeedback, 0, 2);

            page.Controls.Add(stack);
            return page;
        }

        private void UpdatePhraseSelectionButtons()
        {
            bool hasSel = _phraseGrid != null && _phraseGrid.SelectedRows.Count > 0;
            if (_btnPhraseEdit != null) _btnPhraseEdit.Enabled = hasSel;
            if (_btnPhraseDelete != null) _btnPhraseDelete.Enabled = hasSel;
        }

        private Panel BuildPhrasesTab()
        {
            var page = SuspendBox(new Panel { Padding = SPad(8, 4, 8, 8) });
            var layout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                RowCount = 6,
                Padding = SPad(4)
            });
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            layout.Controls.Add(new Label
            {
                Text = T("個人詞庫", "个人词库", "User Phrases"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 2)
            }, 0, 0);

            _lblPhraseScopeNote = new Label
            {
                Text = T(
                    "適用於「智慧粵語」、「漢語拼音」及「好打注音」整句詞庫；此頁變更會即時儲存至本機詞庫，無需按「套用」。",
                    "适用于“智慧粤语”、“汉语拼音”及“好打注音”整句词库；此页更改会实时保存至本地词库，无需按“应用”。",
                    "Applies to Smart Cantonese, Hanyu Pinyin & Smart Phonetic. Changes here save immediately to the local database without clicking Apply."),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(2, 0, 2, 6)
            };
            layout.Controls.Add(_lblPhraseScopeNote, 0, 1);

            var topBar = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, ColumnCount = 1, RowCount = 2, Margin = SPad(0, 0, 0, 6) });
            topBar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            topBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            topBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            var searchRow = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, ColumnCount = 3, RowCount = 1, Margin = SPad(0, 0, 0, 4) });
            searchRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            searchRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            searchRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            searchRow.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            searchRow.Controls.Add(new Label { Text = T("搜尋：", "搜索：", "Filter:"), AutoSize = true, UseMnemonic = false, Anchor = AnchorStyles.Left, Margin = SPad(2, 4, 6, 2) }, 0, 0);
            _txtPhraseFilter = new TextBox { Dock = DockStyle.Fill, Margin = SPad(0, 2, 8, 2) };
            WinFormsDpiHelper.SetCueBanner(_txtPhraseFilter, T("輸入詞彙或讀音篩選...", "输入词汇或读音筛选...", "Filter by phrase or reading..."));
            _txtPhraseFilter.TextChanged += (s, e) => { if (_activeLayoutBatch != null) return; RefreshPhraseGrid(); };
            searchRow.Controls.Add(_txtPhraseFilter, 1, 0);
            _lblPhraseCount = new Label { AutoSize = true, UseMnemonic = false, Anchor = AnchorStyles.Left, ForeColor = Color.FromArgb(100, 116, 139), Margin = SPad(2, 4, 4, 2) };
            searchRow.Controls.Add(_lblPhraseCount, 2, 0);
            topBar.Controls.Add(searchRow, 0, 0);

            var toolsFlow = SuspendBox(new FlowLayoutPanel { Dock = DockStyle.Top, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, WrapContents = false, Margin = new Padding(0) });
            _btnPhraseEdit = new Button { Text = T("編輯...", "编辑...", "Edit..."), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(66, 28), Padding = SPad(6, 2, 6, 2), Enabled = false };
            _btnPhraseDelete = new Button { Text = T("刪除選取", "删除选中", "Delete"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(80, 28), Padding = SPad(6, 2, 6, 2), Enabled = false };
            var btnImport = new Button { Text = T("匯入...", "导入...", "Import..."), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(68, 28), Padding = SPad(6, 2, 6, 2) };
            var btnExport = new Button { Text = T("匯出...", "导出...", "Export..."), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(68, 28), Padding = SPad(6, 2, 6, 2) };
            var btnExclusions = new Button { Text = T("排斥詞...", "排斥词...", "Excluded..."), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(82, 28), Padding = SPad(6, 2, 6, 2) };
            _btnPhraseEdit.Click += (s, e) => ShowEditPhraseDialog();
            _btnPhraseDelete.Click += (s, e) => DeleteSelectedPhrase();
            btnImport.Click += (s, e) => ImportPhrases();
            btnExport.Click += (s, e) => ExportPhrases();
            btnExclusions.Click += (s, e) => ShowExcludedPhrasesDialog();
            toolsFlow.Controls.Add(_btnPhraseEdit);
            toolsFlow.Controls.Add(_btnPhraseDelete);
            toolsFlow.Controls.Add(btnImport);
            toolsFlow.Controls.Add(btnExport);
            toolsFlow.Controls.Add(btnExclusions);
            topBar.Controls.Add(toolsFlow, 0, 1);
            layout.Controls.Add(topBar, 0, 2);

            _lblPhraseStatus = new Label
            {
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                ForeColor = Color.DarkRed,
                Visible = false,
                Padding = SPad(2, 2, 2, 4)
            };
            layout.Controls.Add(_lblPhraseStatus, 0, 3);

            _phraseGrid = new DataGridView
            {
                Dock = DockStyle.Fill,
                ReadOnly = true,
                AllowUserToAddRows = false,
                AllowUserToDeleteRows = false,
                SelectionMode = DataGridViewSelectionMode.FullRowSelect,
                AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
                ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize,
                MultiSelect = false,
                BackgroundColor = Color.White,
                BorderStyle = BorderStyle.FixedSingle,
                RowHeadersVisible = false,
                EnableHeadersVisualStyles = false,
                GridColor = Color.FromArgb(226, 232, 240),
                ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle.Single,
                ColumnHeadersDefaultCellStyle = new DataGridViewCellStyle
                {
                    BackColor = Color.FromArgb(241, 245, 249),
                    ForeColor = Color.FromArgb(30, 41, 59),
                    Font = F(9.0f, FontStyle.Bold),
                    SelectionBackColor = Color.FromArgb(241, 245, 249),
                    SelectionForeColor = Color.FromArgb(30, 41, 59)
                },
                DefaultCellStyle = new DataGridViewCellStyle
                {
                    SelectionBackColor = Color.FromArgb(219, 234, 254),
                    SelectionForeColor = Color.FromArgb(15, 23, 42)
                }
            };
            _phraseGrid.RowTemplate.Height = Math.Max(24, S(28));
            _phraseGrid.Columns.Add("Phrase", T("詞彙", "词汇", "Phrase"));
            _phraseGrid.Columns.Add("Reading", T("讀音", "读音", "Reading"));
            _phraseGrid.SelectionChanged += (s, e) => UpdatePhraseSelectionButtons();
            _phraseGrid.CellDoubleClick += (s, e) =>
            {
                if (e.RowIndex >= 0)
                {
                    ShowEditPhraseDialog();
                }
            };
            _phraseGrid.KeyDown += (s, e) =>
            {
                if (e.KeyCode == Keys.Delete && _phraseGrid.SelectedRows.Count > 0)
                {
                    DeleteSelectedPhrase();
                    e.Handled = true;
                }
                else if (e.KeyCode == Keys.Enter && _phraseGrid.SelectedRows.Count > 0)
                {
                    ShowEditPhraseDialog();
                    e.Handled = true;
                }
                else if (e.Control && e.KeyCode == Keys.C && _phraseGrid.SelectedRows.Count > 0)
                {
                    DataGridViewRow row = _phraseGrid.SelectedRows[0];
                    string phraseText = Convert.ToString(row.Cells[0].Value) ?? string.Empty;
                    string readingText = Convert.ToString(row.Cells[1].Value) ?? string.Empty;
                    if (!string.IsNullOrEmpty(phraseText))
                    {
                        try { Clipboard.SetText(phraseText + "\t" + readingText); } catch { }
                    }
                    e.Handled = true;
                }
            };
            EnableDoubleBuffering(_phraseGrid);
            layout.Controls.Add(_phraseGrid, 0, 4);

            var grpAdd = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("新增詞彙", "新增词汇", "Add Phrase"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(8, 4, 8, 8),
                Margin = SPad(0, 8, 0, 0)
            });
            var addBar = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 6,
                RowCount = 1,
                Margin = new Padding(0)
            });
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 40f));
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 60f));
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            addBar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            addBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _txtNewPhrase = new TextBox { Anchor = AnchorStyles.Left | AnchorStyles.Right, Margin = SPad(0, 3, 8, 3) };
            WinFormsDpiHelper.SetCueBanner(_txtNewPhrase, T("例如：唔該晒", "例如：唔该晒", "e.g. 唔該晒"));
            _txtNewReading = new TextBox { Anchor = AnchorStyles.Left | AnchorStyles.Right, Margin = SPad(0, 3, 8, 3) };
            WinFormsDpiHelper.SetCueBanner(_txtNewReading, T("自動帶入（可手動修改）", "自动带入（可手动修改）", "Auto-filled (editable)"));
            _cmbPhraseReadingMode = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = S(104), Anchor = AnchorStyles.Left, Margin = SPad(0, 3, 8, 3) };
            _cmbPhraseReadingMode.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Cantonese", T("粵語", "粤语", "Cantonese")),
                new KeyValuePair<string, string>("Pinyin", T("漢語拼音", "汉语拼音", "Hanyu Pinyin")),
                new KeyValuePair<string, string>("Bopomofo", T("注音", "注音", "Bopomofo"))
            });
            _cmbPhraseReadingMode.DisplayMember = "Value";
            _cmbPhraseReadingMode.SelectedIndex = 0;

            _txtNewPhrase.TextChanged += (s, e) =>
            {
                if (_autoFillingReading) return;
                if (string.IsNullOrWhiteSpace(_txtNewPhrase.Text))
                {
                    _userEditedReading = false;
                    _autoFilledCantoScheme = null;
                    _autoFillingReading = true;
                    try { _txtNewReading.Clear(); }
                    finally { _autoFillingReading = false; }
                    return;
                }
                if (!_userEditedReading)
                {
                    AutoFillReadingsSilent();
                }
            };
            _txtNewReading.TextChanged += (s, e) =>
            {
                if (!_autoFillingReading)
                {
                    _userEditedReading = !string.IsNullOrWhiteSpace(_txtNewReading.Text);
                    if (_userEditedReading)
                    {
                        _autoFilledCantoScheme = null;
                    }
                }
            };
            _cmbPhraseReadingMode.SelectedIndexChanged += (s, e) =>
            {
                if (_autoFillingReading) return;
                _userEditedReading = false;
                if (!string.IsNullOrWhiteSpace(_txtNewPhrase.Text))
                {
                    AutoFillReadingsSilent();
                }
            };

            var btnAdd = new Button { Text = T("新增", "新增", "Add"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(72, 28), Padding = SPad(8, 2, 8, 2), Margin = SPad(0, 2, 0, 2), Anchor = AnchorStyles.Left };
            btnAdd.Click += (s, e) => AddUserPhrase();

            addBar.Controls.Add(new Label { Text = T("詞彙：", "词汇：", "Phrase:"), AutoSize = true, UseMnemonic = false, Anchor = AnchorStyles.Left, Margin = SPad(2, 0, 4, 0) }, 0, 0);
            addBar.Controls.Add(_txtNewPhrase, 1, 0);
            addBar.Controls.Add(new Label { Text = T("讀音：", "读音：", "Reading:"), AutoSize = true, UseMnemonic = false, Anchor = AnchorStyles.Left, Margin = SPad(0, 0, 4, 0) }, 2, 0);
            addBar.Controls.Add(_txtNewReading, 3, 0);
            addBar.Controls.Add(_cmbPhraseReadingMode, 4, 0);
            addBar.Controls.Add(btnAdd, 5, 0);
            grpAdd.Controls.Add(addBar);
            layout.Controls.Add(grpAdd, 0, 5);

            page.Controls.Add(layout);
            return page;
        }

        private Panel BuildSnippetsTab()
        {
            var page = SuspendBox(new Panel { Padding = SPad(8, 4, 8, 8) });
            var outer = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 2,
                RowCount = 4,
                Padding = SPad(4)
            });
            outer.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 42f));
            outer.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 58f));
            outer.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            outer.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            outer.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            outer.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));

            var header = new Label
            {
                Text = T("符號與常用文字  (Ctrl + Alt + .)", "符号与常用文字  (Ctrl + Alt + .)", "Symbols & Snippets  (Ctrl + Alt + .)"),
                Font = F(11.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(30, 41, 59),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 2, 2, 6)
            };
            outer.SetColumnSpan(header, 2);
            outer.Controls.Add(header, 0, 0);

            // Explicit K-LAW-06 warning banner when built-in lexicon failed to load
            _lblSnippetLexiconWarning = new Label
            {
                Text = string.Empty,
                BackColor = Color.FromArgb(254, 243, 199),
                ForeColor = Color.FromArgb(146, 64, 14),
                BorderStyle = BorderStyle.FixedSingle,
                Padding = SPad(8, 5, 8, 5),
                Margin = SPad(2, 0, 2, 6),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Visible = false
            };
            outer.SetColumnSpan(_lblSnippetLexiconWarning, 2);
            outer.Controls.Add(_lblSnippetLexiconWarning, 0, 1);

            // Explicit guidance banner when a built-in read-only category is selected
            _lblSnippetReadOnlyInfo = new Label
            {
                Text = T(
                    "此為內建符號分類（唯讀）。請在左下角輸入個人分類名稱並按「新增」，即可自由新增、刪除與排序常用文字。",
                    "此为内置符号分类（只读）。请在左下角输入个人分类名称并按“新增”，即可自由新增、删除与排序常用文字。",
                    "Built-in category (read-only). Enter a personal category name at bottom-left and click Add to create, edit, and reorder your own snippets."),
                BackColor = Color.FromArgb(239, 246, 255),
                ForeColor = Color.FromArgb(30, 64, 175),
                BorderStyle = BorderStyle.FixedSingle,
                Padding = SPad(8, 5, 8, 5),
                Margin = SPad(2, 0, 2, 6),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Visible = false
            };
            outer.SetColumnSpan(_lblSnippetReadOnlyInfo, 2);
            outer.Controls.Add(_lblSnippetReadOnlyInfo, 0, 2);

            var grpCat = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("分類", "分类", "Categories"),
                Dock = DockStyle.Fill,
                Padding = SPad(8, 6, 8, 8),
                Margin = SPad(2, 0, 6, 2)
            });
            var left = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4 });
            left.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            left.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            left.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            left.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            left.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _lstSnippetCategories = new ListBox { Dock = DockStyle.Fill, IntegralHeight = false };
            _lstSnippetCategories.SelectedIndexChanged += (s, e) => RefreshSelectedSnippetCategory();
            left.Controls.Add(_lstSnippetCategories, 0, 0);

            _chkSnippetButtonGrid = new CheckBox
            {
                Text = T("以符號方格排列", "以符号方格排列", "Show as symbol grid"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(2, 4, 2, 1)
            };
            _chkSnippetButtonGrid.CheckedChanged += (s, e) =>
            {
                if (_loadingSnippetPane) return;
                var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
                if (cat != null && !cat.IsBuiltIn)
                {
                    cat.IsButtonList = _chkSnippetButtonGrid.Checked;
                    _userCannedDirty = true;
                }
            };
            left.Controls.Add(_chkSnippetButtonGrid, 0, 1);

            left.Controls.Add(new Label
            {
                Text = T("適合單一符號；取消勾選則以長句清單顯示", "适合单一符号；取消勾选则以长句列表显示", "Best for single symbols; unchecked shows a text list"),
                ForeColor = SystemColors.GrayText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(20, 0, 2, 4)
            }, 0, 2);

            var catBar = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 3,
                Margin = new Padding(0)
            });
            catBar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            catBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            catBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            catBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            catBar.Controls.Add(new Label
            {
                Text = T("新增個人分類名稱：", "新增个人分类名称：", "New personal category:"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(0, 2, 0, 2)
            }, 0, 0);
            _txtNewSnippetCategory = new TextBox { Dock = DockStyle.Fill, Margin = SPad(0, 0, 0, 4) };
            WinFormsDpiHelper.SetCueBanner(_txtNewSnippetCategory, T("例如：常用電郵、地址...", "例如：常用邮箱、地址...", "e.g. Emails, Addresses..."));
            var catBtns = SuspendBox(new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, WrapContents = true, Margin = new Padding(0) });
            var btnAddCat = new Button { Text = T("新增", "新增", "Add"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(60, 28), Padding = SPad(6, 2, 6, 2), Margin = SPad(0, 0, 6, 0) };
            _btnSnippetRemCat = new Button { Text = T("刪除", "删除", "Remove"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(68, 28), Padding = SPad(6, 2, 6, 2), Margin = new Padding(0) };
            btnAddCat.Click += (s, e) => AddSnippetCategory();
            _btnSnippetRemCat.Click += (s, e) => RemoveSelectedSnippetCategory();
            catBtns.Controls.Add(btnAddCat);
            catBtns.Controls.Add(_btnSnippetRemCat);
            catBar.Controls.Add(_txtNewSnippetCategory, 0, 1);
            catBar.Controls.Add(catBtns, 0, 2);
            left.Controls.Add(catBar, 0, 3);
            grpCat.Controls.Add(left);
            outer.Controls.Add(grpCat, 0, 3);

            var grpItems = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("項目", "项目", "Items"),
                Dock = DockStyle.Fill,
                Padding = SPad(8, 6, 8, 8),
                Margin = SPad(6, 0, 2, 2)
            });
            var right = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 2 });
            right.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            right.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            right.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _lstSnippetItems = new ListBox { Dock = DockStyle.Fill, IntegralHeight = false };
            _lstSnippetItems.SelectedIndexChanged += (s, e) => UpdateSnippetItemActionButtons();
            right.Controls.Add(_lstSnippetItems, 0, 0);

            var itemBar = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 3,
                Margin = new Padding(0)
            });
            itemBar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            itemBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            itemBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            itemBar.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            itemBar.Controls.Add(new Label
            {
                Text = T("新增符號或常用文字：", "新增符号或常用文字：", "New symbol or snippet:"),
                AutoSize = true,
                UseMnemonic = false,
                Margin = SPad(0, 2, 0, 2)
            }, 0, 0);
            _txtNewSnippetItem = new TextBox { Dock = DockStyle.Fill, Margin = SPad(0, 0, 0, 4) };
            WinFormsDpiHelper.SetCueBanner(_txtNewSnippetItem, T("輸入要新增的符號或常用文字...", "输入要新增的符号或常用文字...", "Enter a symbol or snippet..."));
            var itemBtns = SuspendBox(new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, WrapContents = true, Margin = new Padding(0) });
            _btnSnippetAddItem = new Button { Text = T("新增", "新增", "Add"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(60, 28), Padding = SPad(6, 2, 6, 2), Margin = SPad(0, 0, 6, 0) };
            _btnSnippetDelItem = new Button { Text = T("刪除", "删除", "Delete"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(64, 28), Padding = SPad(6, 2, 6, 2), Margin = SPad(0, 0, 6, 0) };
            _btnSnippetUpItem = new Button { Text = T("上移", "上移", "Up"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(56, 28), Padding = SPad(6, 2, 6, 2), Margin = SPad(0, 0, 6, 0) };
            _btnSnippetDnItem = new Button { Text = T("下移", "下移", "Down"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(60, 28), Padding = SPad(6, 2, 6, 2), Margin = new Padding(0) };
            _btnSnippetAddItem.Click += (s, e) => AddSnippetItem();
            _btnSnippetDelItem.Click += (s, e) => RemoveSelectedSnippetItem();
            _btnSnippetUpItem.Click += (s, e) => MoveSelectedSnippetItem(-1);
            _btnSnippetDnItem.Click += (s, e) => MoveSelectedSnippetItem(1);
            itemBtns.Controls.Add(_btnSnippetAddItem);
            itemBtns.Controls.Add(_btnSnippetDelItem);
            itemBtns.Controls.Add(_btnSnippetUpItem);
            itemBtns.Controls.Add(_btnSnippetDnItem);
            itemBar.Controls.Add(_txtNewSnippetItem, 0, 1);
            itemBar.Controls.Add(itemBtns, 0, 2);
            right.Controls.Add(itemBar, 0, 1);
            grpItems.Controls.Add(right);
            outer.Controls.Add(grpItems, 1, 3);

            page.Controls.Add(outer);
            return page;
        }

        private static readonly Dictionary<string, string> s_builtInCannedCache = new Dictionary<string, string>(StringComparer.Ordinal);
        private static readonly Dictionary<string, string[]> s_charReadingsCache = new Dictionary<string, string[]>(StringComparer.Ordinal);

        private string[] LookupCharReadingsCached(string query)
        {
            if (string.IsNullOrEmpty(_systemDbPath) || string.IsNullOrEmpty(query) || !File.Exists(_systemDbPath))
            {
                return new string[0];
            }
            string cacheKey = _systemDbPath + "|" + query;
            string[] cached;
            if (s_charReadingsCache.TryGetValue(cacheKey, out cached))
            {
                return cached;
            }
            string[] fetched = PhraseNative.LookupReadingsForChar(_systemDbPath, query) ?? new string[0];
            s_charReadingsCache[cacheKey] = fetched;
            return fetched;
        }

        private void LoadBuiltInCannedCategories()
        {
            _builtInCannedCategories.Clear();
            if (string.IsNullOrEmpty(_systemDbPath) || !File.Exists(_systemDbPath))
            {
                return;
            }
            string cacheKey = _systemDbPath + "|" + _lang;
            string raw;
            if (!s_builtInCannedCache.TryGetValue(cacheKey, out raw))
            {
                raw = PhraseNative.LookupRawData(_systemDbPath, "@CANNED:" + _lang, 32768);
                if (!string.IsNullOrEmpty(raw))
                {
                    s_builtInCannedCache[cacheKey] = raw;
                }
            }
            if (string.IsNullOrEmpty(raw))
            {
                return;
            }
            string prefix = T("[內建] ", "[内置] ", "[Built-in] ");
            string[] catRecords = raw.Split(new[] { '\x1E' }, StringSplitOptions.RemoveEmptyEntries);
            for (int i = 0; i < catRecords.Length; ++i)
            {
                string[] fields = catRecords[i].Split('\x1F');
                if (fields.Length < 2 || string.IsNullOrEmpty(fields[0]))
                {
                    continue;
                }
                bool isBtn = fields[1] == "1";
                var items = new List<string>();
                for (int j = 2; j < fields.Length; ++j)
                {
                    if (!string.IsNullOrEmpty(fields[j]))
                    {
                        items.Add(fields[j]);
                    }
                }
                _builtInCannedCategories.Add(new CannedCategoryEntry(fields[0], isBtn, items)
                {
                    IsBuiltIn = true,
                    DisplayPrefix = prefix
                });
            }
        }

        private void EnsureBuiltInSnippetsLoaded()
        {
            if (!_builtInSnippetsLoaded)
            {
                _builtInSnippetsLoaded = true;
                LoadBuiltInCannedCategories();
            }
        }

        private void EnsureSnippetsPopulated()
        {
            if (!_builtInSnippetsLoaded || !_snippetsListPopulated)
            {
                PopulateSnippetsList(null);
            }
        }

        private void PopulateSnippetsList(string selectCategoryName = null)
        {
            EnsureBuiltInSnippetsLoaded();
            _snippetsListPopulated = true;
            _loadingSnippetPane = true;
            try
            {
                _lstSnippetCategories.Items.Clear();
                int selIdx = -1;
                for (int i = 0; i < _userCannedCategories.Count; ++i)
                {
                    CannedCategoryEntry c = _userCannedCategories[i];
                    int addedIdx = _lstSnippetCategories.Items.Add(c);
                    if (!string.IsNullOrEmpty(selectCategoryName) &&
                        string.Equals(c.Name, selectCategoryName, StringComparison.Ordinal))
                    {
                        selIdx = addedIdx;
                    }
                }
                for (int i = 0; i < _builtInCannedCategories.Count; ++i)
                {
                    CannedCategoryEntry b = _builtInCannedCategories[i];
                    int addedIdx = _lstSnippetCategories.Items.Add(b);
                    if (selIdx < 0 && !string.IsNullOrEmpty(selectCategoryName) &&
                        string.Equals(b.Name, selectCategoryName, StringComparison.Ordinal))
                    {
                        selIdx = addedIdx;
                    }
                }
                if (_lstSnippetCategories.Items.Count > 0)
                {
                    _lstSnippetCategories.SelectedIndex = selIdx >= 0 ? selIdx : 0;
                }
            }
            finally
            {
                _loadingSnippetPane = false;
            }
            RefreshSelectedSnippetCategory();
        }

        private void RefreshSnippetDiagnosticBanners(CannedCategoryEntry selectedCat)
        {
            bool lexiconMissing = _builtInSnippetsLoaded && _builtInCannedCategories.Count == 0;
            _snippetLexiconWarningVisible = lexiconMissing;
            if (_lblSnippetLexiconWarning != null && !_lblSnippetLexiconWarning.IsDisposed)
            {
                if (lexiconMissing)
                {
                    string displayPath = string.IsNullOrEmpty(_systemDbPath)
                        ? T("(未設定)", "(未设置)", "(not set)")
                        : _systemDbPath;
                    _lblSnippetLexiconWarning.Text = T(
                        "無法載入內建符號詞庫（找不到系統詞庫或無內建分類：" + displayPath + "）。您仍可於下方建立並使用個人分類與常用文字。",
                        "无法加载内置符号词库（找不到系统词库或无内置分类：" + displayPath + "）。您仍可在下方建立并使用个人分类与常用文字。",
                        "Built-in symbol lexicon could not be loaded (" + displayPath + "). You can still create and use personal categories below.");
                }
                _lblSnippetLexiconWarning.Visible = lexiconMissing;
            }

            bool isBuiltInSel = selectedCat != null && selectedCat.IsBuiltIn;
            _snippetReadOnlyInfoVisible = isBuiltInSel;
            if (_lblSnippetReadOnlyInfo != null && !_lblSnippetReadOnlyInfo.IsDisposed)
            {
                _lblSnippetReadOnlyInfo.Visible = isBuiltInSel;
            }
        }

        private void UpdateSnippetItemActionButtons()
        {
            var cat = _lstSnippetCategories != null ? (_lstSnippetCategories.SelectedItem as CannedCategoryEntry) : null;
            bool editable = (cat != null && !cat.IsBuiltIn);
            int idx = _lstSnippetItems != null ? _lstSnippetItems.SelectedIndex : -1;
            int cnt = _lstSnippetItems != null ? _lstSnippetItems.Items.Count : 0;
            if (_btnSnippetDelItem != null) _btnSnippetDelItem.Enabled = editable && idx >= 0 && idx < cnt;
            if (_btnSnippetUpItem != null) _btnSnippetUpItem.Enabled = editable && idx > 0 && idx < cnt;
            if (_btnSnippetDnItem != null) _btnSnippetDnItem.Enabled = editable && idx >= 0 && idx < cnt - 1;
        }

        private void RefreshSelectedSnippetCategory()
        {
            _loadingSnippetPane = true;
            try
            {
                _lstSnippetItems.Items.Clear();
                var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
                bool editable = (cat != null && !cat.IsBuiltIn);
                if (cat == null)
                {
                    _chkSnippetButtonGrid.Checked = false;
                    _chkSnippetButtonGrid.Enabled = false;
                }
                else
                {
                    _chkSnippetButtonGrid.Enabled = editable;
                    _chkSnippetButtonGrid.Checked = cat.IsButtonList;
                    for (int i = 0; i < cat.Items.Count; ++i)
                    {
                        _lstSnippetItems.Items.Add(cat.Items[i]);
                    }
                }
                if (_btnSnippetRemCat != null) _btnSnippetRemCat.Enabled = editable;
                if (_txtNewSnippetItem != null) _txtNewSnippetItem.Enabled = editable;
                if (_btnSnippetAddItem != null) _btnSnippetAddItem.Enabled = editable;
                RefreshSnippetDiagnosticBanners(cat);
                UpdateSnippetItemActionButtons();
            }
            finally
            {
                _loadingSnippetPane = false;
            }
        }

        private void AddSnippetCategory()
        {
            EnsureSnippetsPopulated();
            string name = (_txtNewSnippetCategory.Text ?? string.Empty).Trim();
            if (string.IsNullOrEmpty(name))
                name = T("自訂常用文字", "自定义常用文字", "Custom Snippets");
            for (int i = 0; i < _userCannedCategories.Count; ++i)
            {
                if (string.Equals(_userCannedCategories[i].Name, name, StringComparison.Ordinal))
                {
                    _lstSnippetCategories.SelectedIndex = i;
                    return;
                }
            }
            _userCannedCategories.Add(new CannedCategoryEntry(name, false));
            _userCannedDirty = true;
            MarkDirty();
            _txtNewSnippetCategory.Clear();
            PopulateSnippetsList(name);
        }

        private void RemoveSelectedSnippetCategory()
        {
            EnsureSnippetsPopulated();
            var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
            if (cat == null || cat.IsBuiltIn) return;
            int idx = _userCannedCategories.IndexOf(cat);
            if (idx < 0) return;
            _userCannedCategories.RemoveAt(idx);
            _userCannedDirty = true;
            MarkDirty();
            PopulateSnippetsList(null);
        }

        private void AddSnippetItem()
        {
            EnsureSnippetsPopulated();
            string val = (_txtNewSnippetItem.Text ?? string.Empty).Trim();
            if (string.IsNullOrEmpty(val)) return;
            var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
            if (cat != null && cat.IsBuiltIn) return;
            if (cat == null)
            {
                string defaultName = T("自訂常用文字", "自定义常用文字", "Custom Snippets");
                cat = new CannedCategoryEntry(defaultName, false);
                _userCannedCategories.Add(cat);
                PopulateSnippetsList(defaultName);
            }
            cat.Items.Add(val);
            _userCannedDirty = true;
            MarkDirty();
            _txtNewSnippetItem.Clear();
            RefreshSelectedSnippetCategory();
            if (_lstSnippetItems.Items.Count > 0)
                _lstSnippetItems.SelectedIndex = _lstSnippetItems.Items.Count - 1;
        }

        private void RemoveSelectedSnippetItem()
        {
            EnsureSnippetsPopulated();
            var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
            int idx = _lstSnippetItems.SelectedIndex;
            if (cat == null || cat.IsBuiltIn || idx < 0 || idx >= cat.Items.Count) return;
            cat.Items.RemoveAt(idx);
            _userCannedDirty = true;
            MarkDirty();
            RefreshSelectedSnippetCategory();
        }

        private void MoveSelectedSnippetItem(int delta)
        {
            EnsureSnippetsPopulated();
            var cat = _lstSnippetCategories.SelectedItem as CannedCategoryEntry;
            int idx = _lstSnippetItems.SelectedIndex;
            if (cat == null || cat.IsBuiltIn || idx < 0 || idx >= cat.Items.Count) return;
            int next = idx + delta;
            if (next < 0 || next >= cat.Items.Count) return;
            string tmp = cat.Items[idx];
            cat.Items[idx] = cat.Items[next];
            cat.Items[next] = tmp;
            _userCannedDirty = true;
            MarkDirty();
            RefreshSelectedSnippetCategory();
            _lstSnippetItems.SelectedIndex = next;
        }

        private void ShowEditPhraseDialog()
        {
            if (_phraseGrid == null || _phraseGrid.SelectedRows.Count == 0) return;
            var key = _phraseGrid.SelectedRows[0].Tag as PhraseRowKey;
            if (key == null || string.IsNullOrEmpty(key.Phrase)) return;
            using (Form dlg = CreateEditPhraseDialog(key))
            {
                if (dlg.ShowDialog(this) == DialogResult.OK)
                {
                    RefreshPhraseGrid();
                    PlistStore.SignalConfigReload(_userDir);
                }
            }
        }

        private static List<string> SplitGlyphs(string text)
        {
            var glyphs = new List<string>();
            if (string.IsNullOrEmpty(text)) return glyphs;
            for (int i = 0; i < text.Length; ++i)
            {
                if (char.IsHighSurrogate(text[i]) && i + 1 < text.Length && char.IsLowSurrogate(text[i + 1]))
                {
                    glyphs.Add(text.Substring(i, 2));
                    ++i;
                }
                else
                {
                    glyphs.Add(text[i].ToString());
                }
            }
            return glyphs;
        }

        internal Form CreateEditPhraseDialog(PhraseRowKey existing)
        {
            string phrase = existing != null ? (existing.Phrase ?? string.Empty) : string.Empty;
            string rawReading = existing != null ? (existing.Reading ?? string.Empty) : string.Empty;
            bool isCantoToned = rawReading.StartsWith("\u7CB5\u8ABF:", StringComparison.Ordinal);
            bool isCantoNewYale = rawReading.StartsWith("\u7CB5\u8036:", StringComparison.Ordinal);
            bool isCanto = !isCantoToned && !isCantoNewYale && rawReading.StartsWith("\u7CB5:", StringComparison.Ordinal);
            bool isPinyinToned = rawReading.StartsWith("\u62FC\u8ABF:", StringComparison.Ordinal);
            bool isPinyin = !isPinyinToned && rawReading.StartsWith("\u62FC:", StringComparison.Ordinal);
            string activeScheme = GetActiveCantoneseScheme();
            string body = isCantoToned || isCantoNewYale || isPinyinToned
                ? rawReading.Substring(3).Trim()
                : ((isCanto || isPinyin) ? rawReading.Substring(2) : rawReading);
            string[] existingParts = body.Split(new[] { ',', ' ' }, StringSplitOptions.RemoveEmptyEntries);
            if (isCanto && existingParts.Length > 0)
            {
                string[] converted = PhraseNative.LookupReadingsForChar(
                    _systemDbPath ?? string.Empty,
                    "@CANTO_CONVERT:" + activeScheme + ":" + body);
                if (converted != null && converted.Length == existingParts.Length)
                {
                    existingParts = converted;
                }
            }
            List<string> glyphs = SplitGlyphs(phrase);

            var dlgFonts = new WinFormsDpiHelper.DpiFontBag();
            float dlgScale = _dpiScale;
            Icon dlgIcon = TryExtractAppIcon();
            var dlg = new SimulatedTestAwareForm(_testDpiScale.HasValue)
            {
                Text = T("編輯詞彙讀音", "编辑词汇读音", "Edit Phrase Reading"),
                AutoScaleMode = AutoScaleMode.None,
                Font = dlgFonts.Create("Microsoft JhengHei UI", 9.5f, dlgScale),
                BackColor = Color.FromArgb(248, 250, 252),
                FormBorderStyle = FormBorderStyle.Sizable,
                StartPosition = FormStartPosition.CenterParent,
                Size = WinFormsDpiHelper.ClampToWorkingArea(SSize(500, 360), dlgScale, _testDpiScale.HasValue),
                MinimumSize = WinFormsDpiHelper.ClampToWorkingArea(SSize(420, 280), dlgScale, _testDpiScale.HasValue)
            };
            if (dlgIcon != null)
            {
                dlg.Icon = dlgIcon;
            }
            dlg.DpiChanged += (s, e) =>
            {
                if (_testDpiScale.HasValue) return;
                WinFormsDpiHelper.HandleFormDpiChanged(dlg, e, ref dlgScale, dlgFonts, 420, 280, null);
            };
            dlg.Disposed += (s, e) =>
            {
                if (dlgIcon != null)
                {
                    dlgIcon.Dispose();
                    dlgIcon = null;
                }
                dlgFonts.Dispose();
            };

            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4, Padding = SPad(12) };
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            string schemeDisplay = GetCantoneseSchemeDisplayName(activeScheme);
            string editPromptText = isCanto
                ? T(
                    "為每個字選擇或輸入正確讀音（目前粵語方案：" + schemeDisplay + "；破音字可由下拉選單點選）：",
                    "为每个字选择或输入正确读音（当前粤语方案：" + schemeDisplay + "；多音字可由下拉菜单点选）：",
                    "Choose or type the reading for each character (active Cantonese scheme: " + schemeDisplay + "; pick polyphones from dropdown):")
                : T(
                    "為每個字選擇或輸入正確讀音（破音字可由下拉選單點選）：",
                    "为每个字选择或输入正确读音（多音字可由下拉菜单点选）：",
                    "Choose or type the reading for each character (select polyphones from the dropdown):");
            layout.Controls.Add(new Label
            {
                Text = editPromptText,
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 8)
            }, 0, 0);

            var scroll = new Panel { Dock = DockStyle.Fill, AutoScroll = true, BorderStyle = BorderStyle.FixedSingle, BackColor = Color.White, Padding = SPad(8) };
            var charGrid = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 2 };
            charGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            charGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));

            var combos = new List<ComboBox>();
            if (isCantoToned || isCantoNewYale)
            {
                int row = charGrid.RowCount++;
                charGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                charGrid.Controls.Add(new Label
                {
                    Text = phrase,
                    Font = dlgFonts.Create("Microsoft JhengHei UI", 12.0f, dlgScale, FontStyle.Bold),
                    AutoSize = true,
                    UseMnemonic = false,
                    Anchor = AnchorStyles.Left,
                    Margin = SPad(4, 4, 14, 4)
                }, 0, row);

                var cmb = new ComboBox
                {
                    DropDownStyle = ComboBoxStyle.DropDown,
                    Width = S(220),
                    Margin = SPad(4, 4, 4, 4)
                };
                if (!string.IsNullOrEmpty(body))
                {
                    cmb.Items.Add(body);
                    cmb.Text = body;
                }
                combos.Add(cmb);
                charGrid.Controls.Add(cmb, 1, row);
            }
            else
            {
                for (int i = 0; i < glyphs.Count; ++i)
                {
                    string glyph = glyphs[i];
                    string curSyl = (i < existingParts.Length) ? existingParts[i] : string.Empty;
                    int row = charGrid.RowCount++;
                    charGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                    charGrid.Controls.Add(new Label
                    {
                        Text = glyph,
                        Font = dlgFonts.Create("Microsoft JhengHei UI", 12.0f, dlgScale, FontStyle.Bold),
                        AutoSize = true,
                        UseMnemonic = false,
                        Anchor = AnchorStyles.Left,
                        Margin = SPad(4, 4, 14, 4)
                    }, 0, row);

                    var cmb = new ComboBox
                    {
                        DropDownStyle = ComboBoxStyle.DropDown,
                        Width = S(220),
                        Margin = SPad(4, 4, 4, 4)
                    };
                    if (File.Exists(_systemDbPath))
                    {
                        string[] cands = isCanto
                            ? LookupCharReadingsCached("@CANTO_SCHEME:" + activeScheme + ":" + glyph)
                            : (isPinyin || isPinyinToned
                                ? LookupCharReadingsCached("@PINYIN:" + glyph)
                                : LookupCharReadingsCached(glyph));
                        if (isCanto && cands.Length == 0)
                        {
                            cands = LookupCharReadingsCached("@CANTO:" + glyph);
                        }
                        for (int j = 0; j < cands.Length; ++j)
                        {
                            string item = cands[j];
                            if (item.StartsWith("\u7CB5:", StringComparison.Ordinal)) item = item.Substring(2);
                            if (!string.IsNullOrEmpty(item) && !cmb.Items.Contains(item))
                            {
                                cmb.Items.Add(item);
                            }
                        }
                    }
                    if (!string.IsNullOrEmpty(curSyl) && !cmb.Items.Contains(curSyl))
                    {
                        cmb.Items.Insert(0, curSyl);
                    }
                    cmb.Text = curSyl;
                    combos.Add(cmb);
                    charGrid.Controls.Add(cmb, 1, row);
                }
            }
            scroll.Controls.Add(charGrid);
            layout.Controls.Add(scroll, 0, 1);

            var lblErr = new Label
            {
                AutoSize = true,
                UseMnemonic = false,
                ForeColor = Color.DarkRed,
                Visible = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 6, 0, 0)
            };
            layout.Controls.Add(lblErr, 0, 2);

            var bar = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.RightToLeft, AutoSize = true, WrapContents = false, Padding = SPad(0, 8, 0, 0) };
            var btnCancel = new Button { Text = T("取消", "取消", "Cancel"), AutoSize = true, MinimumSize = SSize(88, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0), DialogResult = DialogResult.Cancel };
            var btnSave = new Button { Text = T("儲存", "保存", "Save"), AutoSize = true, MinimumSize = SSize(88, 30), Padding = SPad(8, 2, 8, 2), Margin = new Padding(0) };
            btnSave.Click += (s, e) =>
            {
                var updatedParts = new List<string>();
                for (int i = 0; i < combos.Count; ++i)
                {
                    string part = (combos[i].Text ?? string.Empty).Trim();
                    if (string.IsNullOrEmpty(part))
                    {
                        lblErr.Text = T("每個字皆需填寫讀音。", "每个字均需填写读音。", "Every character must have a reading.");
                        lblErr.Visible = true;
                        return;
                    }
                    updatedParts.Add(part);
                }
                string acceptedReading;
                int ok;
                if (isCantoToned)
                {
                    acceptedReading = "\u7CB5\u8ABF:" + updatedParts[0];
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                }
                else if (isCantoNewYale)
                {
                    acceptedReading = "\u7CB5\u8036:" + updatedParts[0];
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                }
                else if (isPinyinToned)
                {
                    acceptedReading = "\u62FC\u8ABF:" + string.Join(",", updatedParts.ToArray());
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                }
                else if (isPinyin)
                {
                    acceptedReading = "pinyin:" + string.Join(",", updatedParts.ToArray());
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                }
                else if (isCanto)
                {
                    // Parse with the user's active Cantonese scheme FIRST so overlapping Yale syllables
                    // (e.g. Yale `jan` = 真 vs Jyutping `jan` = 人) never corrupt `@C:zan-...` to `@C:jan-...`.
                    string joined = string.Join(",", updatedParts.ToArray());
                    string schemeReading = activeScheme.ToLowerInvariant() + ":" + joined;
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, schemeReading);
                    if (ok != 0)
                    {
                        acceptedReading = schemeReading;
                    }
                    else
                    {
                        acceptedReading = "\u7CB5:" + joined;
                        ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                    }
                }
                else
                {
                    acceptedReading = string.Join(",", updatedParts.ToArray());
                    ok = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                }

                if (ok != 0)
                {
                    if (!string.IsNullOrEmpty(rawReading))
                    {
                        PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, phrase, rawReading);
                        // Re-assert acceptedReading so scheme-equivalent keys (e.g. "粵:zan,hai" vs "yale:jan,hai")
                        // remain persisted under their canonical SQLite key without ever deleting the row.
                        PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, acceptedReading);
                    }
                    dlg.DialogResult = DialogResult.OK;
                    if (dlg.Modal) dlg.Close();
                }
                else
                {
                    lblErr.Text = T("讀音格式無效或無法寫入詞庫。", "读音格式无效或无法写入词库。", "Invalid reading format or unable to save phrase.");
                    lblErr.Visible = true;
                }
            };
            bar.Controls.Add(btnCancel);
            bar.Controls.Add(btnSave);
            layout.Controls.Add(bar, 0, 3);
            dlg.Controls.Add(layout);
            dlg.AcceptButton = btnSave;
            dlg.CancelButton = btnCancel;
            return dlg;
        }

        private void ShowExcludedPhrasesDialog()
        {
            using (Form dlg = CreateExcludedPhrasesDialog())
            {
                dlg.ShowDialog(this);
            }
        }

        internal Form CreateExcludedPhrasesDialog()
        {
            WinFormsDpiHelper.DpiFontBag unusedFonts;
            return CreateExcludedPhrasesDialog(out unusedFonts);
        }

        internal Form CreateExcludedPhrasesDialog(out WinFormsDpiHelper.DpiFontBag outFonts)
        {
            var dlgFonts = new WinFormsDpiHelper.DpiFontBag();
            outFonts = dlgFonts;
            float dlgScale = _dpiScale;
            Icon dlgIcon = TryExtractAppIcon();
            var dlg = new SimulatedTestAwareForm(_testDpiScale.HasValue)
            {
                Text = T("已排斥詞彙管理", "已排斥词汇管理", "Excluded Phrases"),
                AutoScaleMode = AutoScaleMode.None,
                Font = dlgFonts.Create("Microsoft JhengHei UI", 9.5f, dlgScale),
                BackColor = Color.FromArgb(248, 250, 252),
                FormBorderStyle = FormBorderStyle.Sizable,
                StartPosition = FormStartPosition.CenterParent,
                Size = WinFormsDpiHelper.ClampToWorkingArea(SSize(540, 420), dlgScale, _testDpiScale.HasValue),
                MinimumSize = WinFormsDpiHelper.ClampToWorkingArea(SSize(460, 320), dlgScale, _testDpiScale.HasValue)
            };
            if (dlgIcon != null)
            {
                dlg.Icon = dlgIcon;
            }
            dlg.DpiChanged += (s, e) =>
            {
                if (_testDpiScale.HasValue) return;
                WinFormsDpiHelper.HandleFormDpiChanged(dlg, e, ref dlgScale, dlgFonts, 460, 320, null);
            };
            dlg.Disposed += (s, e) =>
            {
                if (dlgIcon != null)
                {
                    dlgIcon.Dispose();
                    dlgIcon = null;
                }
                dlgFonts.Dispose();
            };

            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4, Padding = SPad(12) };
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            layout.Controls.Add(new Label
            {
                Text = T(
                    "在候選字視窗按 Delete 或 Ctrl+Backspace 排斥的詞彙會列於此處，可隨時還原。",
                    "在候选字窗口按 Delete 或 Ctrl+Backspace 排斥的词汇会列于此处，可随时还原。",
                    "Candidates excluded via Delete or Ctrl+Backspace in the candidate panel appear below."),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 6)
            }, 0, 0);

            var lblEmpty = new Label
            {
                Text = T(
                    "目前沒有已排斥的詞彙。輸入時若曾按 Delete 或 Ctrl+Backspace 隱藏候選詞，將會顯示於此處。",
                    "当前没有已排斥的词汇。输入时若曾按 Delete 或 Ctrl+Backspace 隐藏候选词，将会显示于此处。",
                    "No excluded phrases yet. Any candidate you hide with Delete or Ctrl+Backspace while typing will appear here."),
                ForeColor = Color.FromArgb(71, 85, 105),
                BackColor = Color.FromArgb(241, 245, 249),
                BorderStyle = BorderStyle.FixedSingle,
                Padding = SPad(8, 6, 8, 6),
                Margin = SPad(0, 0, 0, 6),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Visible = false
            };
            layout.Controls.Add(lblEmpty, 0, 1);

            var grid = new DataGridView
            {
                Dock = DockStyle.Fill,
                ReadOnly = true,
                AllowUserToAddRows = false,
                AllowUserToDeleteRows = false,
                SelectionMode = DataGridViewSelectionMode.FullRowSelect,
                AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
                ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize,
                MultiSelect = false,
                BackgroundColor = Color.White,
                BorderStyle = BorderStyle.FixedSingle,
                RowHeadersVisible = false,
                EnableHeadersVisualStyles = false,
                GridColor = Color.FromArgb(226, 232, 240),
                ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle.Single,
                ColumnHeadersDefaultCellStyle = new DataGridViewCellStyle
                {
                    BackColor = Color.FromArgb(241, 245, 249),
                    ForeColor = Color.FromArgb(30, 41, 59),
                    Font = dlgFonts.Create("Microsoft JhengHei UI", 9.0f, dlgScale, FontStyle.Bold),
                    SelectionBackColor = Color.FromArgb(241, 245, 249),
                    SelectionForeColor = Color.FromArgb(30, 41, 59)
                },
                DefaultCellStyle = new DataGridViewCellStyle
                {
                    SelectionBackColor = Color.FromArgb(219, 234, 254),
                    SelectionForeColor = Color.FromArgb(15, 23, 42)
                }
            };
            grid.RowTemplate.Height = Math.Max(24, S(28));
            grid.Columns.Add("Phrase", T("已排斥詞彙", "已排斥词汇", "Excluded Phrase"));
            grid.Columns.Add("Reading", T("讀音（粵語／拼音／注音）", "读音（粤语／拼音／注音）", "Reading (Canto / Pinyin / Bopomofo)"));
            grid.Columns[0].FillWeight = 35f;
            grid.Columns[1].FillWeight = 65f;
            EnableDoubleBuffering(grid);
            layout.Controls.Add(grid, 0, 2);

            var bar = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.RightToLeft, AutoSize = true, WrapContents = false, Padding = SPad(0, 8, 0, 0) };
            var btnClose = new Button { Text = T("關閉", "关闭", "Close"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(92, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0), DialogResult = DialogResult.OK };
            var btnRestoreAll = new Button { Text = T("全部還原", "全部还原", "Restore All"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(96, 30), Padding = SPad(8, 2, 8, 2), Margin = SPad(6, 0, 0, 0) };
            var btnRestore = new Button { Text = T("還原選取", "还原选中", "Restore Selected"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(112, 30), Padding = SPad(8, 2, 8, 2), Margin = new Padding(0) };

            Action updateExclButtons = () =>
            {
                bool hasRows = grid.Rows.Count > 0;
                lblEmpty.Visible = !hasRows;
                btnRestoreAll.Enabled = hasRows;
                btnRestore.Enabled = hasRows && grid.SelectedRows.Count > 0;
            };

            Action reloadExclusions = () =>
            {
                grid.Rows.Clear();
                int cnt = PhraseNative.KeyKeyPhrase_GetExclusionCount(_userPhraseDbPath);
                var pBuf = new StringBuilder(256);
                var rBuf = new StringBuilder(512);
                for (int i = 0; i < cnt; ++i)
                {
                    pBuf.Clear();
                    rBuf.Clear();
                    if (PhraseNative.KeyKeyPhrase_GetExclusionRow(_userPhraseDbPath, i, pBuf, pBuf.Capacity, rBuf, rBuf.Capacity) != 0)
                    {
                        string p = pBuf.ToString();
                        string r = rBuf.ToString();
                        int idx = grid.Rows.Add(p, FormatHumanReading(r));
                        grid.Rows[idx].Tag = new PhraseRowKey(p, r);
                    }
                }
                updateExclButtons();
            };
            grid.SelectionChanged += (s, e) => updateExclButtons();
            reloadExclusions();

            btnRestore.Click += (s, e) =>
            {
                if (grid.SelectedRows.Count == 0) return;
                var key = grid.SelectedRows[0].Tag as PhraseRowKey;
                if (key != null && PhraseNative.KeyKeyPhrase_RemoveExclusion(_userPhraseDbPath, key.Phrase, key.Reading) != 0)
                {
                    reloadExclusions();
                    PlistStore.SignalConfigReload(_userDir);
                }
            };
            btnRestoreAll.Click += (s, e) =>
            {
                bool changed = false;
                for (int i = 0; i < grid.Rows.Count; ++i)
                {
                    var key = grid.Rows[i].Tag as PhraseRowKey;
                    if (key != null && PhraseNative.KeyKeyPhrase_RemoveExclusion(_userPhraseDbPath, key.Phrase, key.Reading) != 0)
                        changed = true;
                }
                if (changed)
                {
                    reloadExclusions();
                    PlistStore.SignalConfigReload(_userDir);
                }
            };

            bar.Controls.Add(btnClose);
            bar.Controls.Add(btnRestoreAll);
            bar.Controls.Add(btnRestore);
            layout.Controls.Add(bar, 0, 3);
            dlg.Controls.Add(layout);
            dlg.CancelButton = btnClose;
            return dlg;
        }

        private Panel BuildAboutTab()
        {
            var page = SuspendBox(new Panel { AutoScroll = true, Padding = SPad(12, 6, 12, 8) });
            var stack = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 5
            });
            stack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            stack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            var hero = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 2, RowCount = 1, Margin = SPad(0, 0, 0, 8) });
            hero.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            hero.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            hero.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            _aboutEmblem = null;
            _picAboutEmblem = new PictureBox { Size = SSize(64, 64), SizeMode = PictureBoxSizeMode.Zoom, Margin = SPad(0, 0, 14, 0) };
            var heroText = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 1, RowCount = 3, Margin = new Padding(0) });
            heroText.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            heroText.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            heroText.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            heroText.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            heroText.Controls.Add(new Label
            {
                Text = "KeyKey  " + UpdateChecker.GetCurrentVersion(),
                Font = F(13.5f, FontStyle.Bold),
                ForeColor = Color.FromArgb(88, 28, 135),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 2, 0, 2)
            }, 0, 0);
            heroText.Controls.Add(new Label
            {
                Text = T(
                    "粵語優先、齊備全套繁體中文輸入法，承襲經典 KeyKey 的流暢體驗。",
                    "粤语优先、齐备全套繁体中文输入法，承袭经典 KeyKey 的流畅体验。",
                    "Cantonese-first Traditional Chinese IME suite, carrying forward classic KeyKey."),
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 2)
            }, 0, 1);
            string authorPrefix = T(
                "KeyKeyWin 由 Keith Li 創作，歡迎於 ",
                "KeyKeyWin 由 Keith Li 创作，欢迎在 ",
                "KeyKeyWin created by Keith Li, follow me on ");
            string linkedInDisplay = "LinkedIn";
            string authorMid = T(" 或 ", " 或 ", " or ");
            string siteDisplay = "keithli.com";
            string authorSuffix = T(" 追蹤我", " 关注我", "");
            string fullAuthorText = authorPrefix + linkedInDisplay + authorMid + siteDisplay + authorSuffix;
            _lnkAuthorCredit = new LinkLabel
            {
                Text = fullAuthorText,
                LinkColor = Color.FromArgb(109, 40, 217),
                ActiveLinkColor = Color.FromArgb(88, 28, 135),
                VisitedLinkColor = Color.FromArgb(109, 40, 217),
                ForeColor = Color.FromArgb(51, 65, 85),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 2, 0, 2)
            };
            _lnkAuthorCredit.Links.Clear();
            _lnkAuthorCredit.Links.Add(authorPrefix.Length, linkedInDisplay.Length, "https://www.linkedin.com/in/keithlihk/");
            _lnkAuthorCredit.Links.Add(authorPrefix.Length + linkedInDisplay.Length + authorMid.Length, siteDisplay.Length, "https://keithli.com/");
            _lnkAuthorCredit.LinkClicked += (s, e) =>
            {
                string url = e.Link != null ? (e.Link.LinkData as string) : null;
                if (!string.IsNullOrEmpty(url))
                {
                    try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true }); }
                    catch { }
                }
            };
            heroText.Controls.Add(_lnkAuthorCredit, 0, 2);
            hero.Controls.Add(_picAboutEmblem, 0, 0);
            hero.Controls.Add(heroText, 1, 0);
            stack.Controls.Add(hero, 0, 0);

            _grpUpdate = SuspendBox(new WinFormsDpiHelper.WidthAwareGroupBox
            {
                Text = T("版本更新", "版本更新", "Software Update"),
                Dock = DockStyle.Top,
                AutoSize = true,
                Padding = SPad(10, 4, 10, 8),
                Margin = SPad(0, 0, 0, 8)
            });
            var updLayout = SuspendBox(new TableLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                ColumnCount = 1,
                RowCount = 3,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            updLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            updLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            updLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            updLayout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _lblUpdateStatus = new Label
            {
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                ForeColor = Color.FromArgb(51, 65, 85),
                Margin = SPad(0, 0, 0, 6)
            };
            _prgUpdate = new ProgressBar
            {
                Dock = DockStyle.Top,
                Height = S(10),
                Style = ProgressBarStyle.Marquee,
                Visible = false,
                Margin = SPad(0, 0, 0, 6)
            };
            var updBtnRow = SuspendBox(new FlowLayoutPanel
            {
                Dock = DockStyle.Top,
                AutoSize = true,
                WrapContents = true,
                Margin = new Padding(0),
                Padding = new Padding(0)
            });
            _btnCheckUpdate = new Button
            {
                Text = T("檢查更新", "检查更新", "Check for Updates"),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(112, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = SPad(0, 0, 8, 2)
            };
            _btnCheckUpdate.Click += (s, e) =>
            {
                if (_updateBusy)
                {
                    RequestUserCancelUpdate();
                }
                else
                {
                    TriggerUserUpdateCheck();
                }
            };
            _btnInstallUpdate = new Button
            {
                Text = T("下載並立即升級", "下载并立即升级", "Download and Upgrade Now"),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(156, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = SPad(0, 0, 8, 2),
                Visible = false
            };
            _btnInstallUpdate.Click += (s, e) => { BeginDownloadAndUpgradeAsync(); };
            _btnReleaseNotes = new Button
            {
                Text = T("查看更新內容", "查看更新内容", "View Release Notes"),
                UseMnemonic = false,
                AutoSize = true,
                MinimumSize = SSize(124, 30),
                Padding = SPad(10, 2, 10, 2),
                Margin = SPad(0, 0, 0, 2),
                Visible = false
            };
            _btnReleaseNotes.Click += (s, e) => { OpenValidatedReleaseNotesUrl(); };

            updBtnRow.Controls.Add(_btnCheckUpdate);
            updBtnRow.Controls.Add(_btnInstallUpdate);
            updBtnRow.Controls.Add(_btnReleaseNotes);
            updLayout.Controls.Add(_lblUpdateStatus, 0, 0);
            updLayout.Controls.Add(_prgUpdate, 0, 1);
            updLayout.Controls.Add(updBtnRow, 0, 2);
            _grpUpdate.Controls.Add(updLayout);
            ApplyUpdateIdleUi();
            stack.Controls.Add(_grpUpdate, 0, 1);

            stack.Controls.Add(new Label
            {
                Text = T(
                    "內建智慧粵語（新耶魯預設、耶魯、劉錫祥、教院、粵拼）、混合輸入（倉頡＋粵語＋英譯）、新耶魯（單字碼表）、鬆馳耶魯 (RelaxHK，Keith Li 個人修訂耶魯 .cin)、" +
                    "速成三代、倉頡三代、速成五代（香港）、倉頡五代（香港）、五筆畫、漢語拼音、好打注音與傳統注音，並支援全域英譯、自訂 .cin 表格與繁簡轉換。\n\n" +
                    "開放原始碼詞庫致謝（MIT License，詳見 THIRD_PARTY_NOTICES.md）：\n" +
                    "• RelaxHK / NewYale (Keith Li, MIT / CC-BY-4.0)  • OpenVanilla (MIT)  • Rime Cantonese / CanCLID (CC-BY-4.0)\n" +
                    "• YuetYam (CC0-1.0)  • Jackchows Cangjie5 HK (MIT)  • Unicode 16.0.0 Unihan (Unicode-3.0)\n" +
                    "• McBopomofo (MIT)  • OpenFormosa / ChiaKey-Lexicon (CC0-1.0 / CC-BY-4.0)  • OpenCC (Apache-2.0)",
                    "内置智慧粤语（新耶鲁默认、耶鲁、刘锡祥、教院、粤拼）、混合输入（仓颉＋粤语＋英译）、新耶鲁（单字码表）、松驰耶鲁 (RelaxHK，Keith Li 个人修订耶鲁 .cin)、" +
                    "速成三代、仓颉三代、速成五代（香港）、仓颉五代（香港）、五笔画、汉语拼音、好打注音与传统注音，并支持全局英译、自定义 .cin 码表与繁简转换。\n\n" +
                    "开源词库致谢（MIT License，详见 THIRD_PARTY_NOTICES.md）：\n" +
                    "• RelaxHK / NewYale (Keith Li, MIT / CC-BY-4.0)  • OpenVanilla (MIT)  • Rime Cantonese / CanCLID (CC-BY-4.0)\n" +
                    "• YuetYam (CC0-1.0)  • Jackchows Cangjie5 HK (MIT)  • Unicode 16.0.0 Unihan (Unicode-3.0)\n" +
                    "• McBopomofo (MIT)  • OpenFormosa / ChiaKey-Lexicon (CC0-1.0 / CC-BY-4.0)  • OpenCC (Apache-2.0)",
                    "Includes Smart Cantonese (NewYale default, Yale, Sidney Lau, EduHK, Jyutping), Mixed (Cangjie + Cantonese + EN), NewYale (Single-Char Table), RelaxHK Cantonese (Keith Li's Yale-derived .cin), " +
                    "Quick 3, Cangjie 3, Quick 5 (HK), Cangjie 5 (HK), 5-Stroke, Hanyu Pinyin, Smart Phonetic & Traditional Phonetic, plus global English translation and custom .cin tables.\n\n" +
                    "Open-Source Lexicon Attributions (MIT License, see THIRD_PARTY_NOTICES.md):\n" +
                    "• RelaxHK / NewYale (Keith Li, MIT / CC-BY-4.0)  • OpenVanilla (MIT)  • Rime Cantonese / CanCLID (CC-BY-4.0)\n" +
                    "• YuetYam (CC0-1.0)  • Jackchows Cangjie5 HK (MIT)  • Unicode 16.0.0 Unihan (Unicode-3.0)\n" +
                    "• McBopomofo (MIT)  • OpenFormosa / ChiaKey-Lexicon (CC0-1.0 / CC-BY-4.0)  • OpenCC (Apache-2.0)"),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 8)
            }, 0, 2);

            var metaStack = SuspendBox(new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 1, RowCount = 3, Margin = SPad(0, 0, 0, 8) });
            metaStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            metaStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            metaStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            metaStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            metaStack.Controls.Add(new Label
            {
                Text = T("使用者設定目錄：", "用户设置目录：", "User Data Directory: ") + _userDir,
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 2)
            }, 0, 0);
            metaStack.Controls.Add(new Label
            {
                Text = T("系統詞庫路徑：", "系统词库路径：", "System Lexicon: ") + _systemDbPath,
                ForeColor = Color.FromArgb(71, 85, 105),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 0, 0, 4)
            }, 0, 1);
            var lnkRelease = new LinkLabel
            {
                Text = T("GitHub 專案首頁與最新版本 (github.com/keithligh/KeyKeyWin/releases)", "GitHub 项目主页与最新版本 (github.com/keithligh/KeyKeyWin/releases)", "GitHub Project & Latest Releases (github.com/keithligh/KeyKeyWin/releases)"),
                AutoSize = true,
                UseMnemonic = false,
                Dock = DockStyle.Fill,
                Margin = SPad(0, 2, 0, 2)
            };
            lnkRelease.LinkClicked += (s, e) =>
            {
                try { Process.Start(new ProcessStartInfo("https://github.com/keithligh/KeyKeyWin/releases") { UseShellExecute = true }); }
                catch { }
            };
            metaStack.Controls.Add(lnkRelease, 0, 2);
            stack.Controls.Add(metaStack, 0, 3);

            var actionRow = SuspendBox(new FlowLayoutPanel { Dock = DockStyle.Top, AutoSize = true, WrapContents = false });
            var btnOpenDir = new Button { Text = T("開啟設定資料夾", "打开设置文件夹", "Open User Data Folder"), UseMnemonic = false, AutoSize = true, MinimumSize = SSize(140, 30), Padding = SPad(8, 2, 8, 2) };
            btnOpenDir.Click += (s, e) =>
            {
                try
                {
                    Directory.CreateDirectory(_userDir);
                    Process.Start(new ProcessStartInfo("explorer.exe", "\"" + _userDir + "\"") { UseShellExecute = true });
                }
                catch (Exception ex)
                {
                    MessageBox.Show(
                        this,
                        T("無法開啟設定資料夾：", "无法打开设置文件夹：", "Unable to open user data folder: ") + ex.Message,
                        Text,
                        MessageBoxButtons.OK,
                        MessageBoxIcon.Warning);
                }
            };
            actionRow.Controls.Add(btnOpenDir);
            stack.Controls.Add(actionRow, 0, 4);

            page.Controls.Add(stack);
            return page;
        }

        // Signals user-initiated cancellation without disposing or detaching _updateCts,
        // letting the active async task unwind cleanly and restore the right UI state
        // (Idle after a canceled check, UpdateAvailable after a canceled download) before
        // its own finally block disposes the CancellationTokenSource.
        private void RequestUserCancelUpdate()
        {
            CancellationTokenSource active = _updateCts;
            if (active == null)
            {
                _updateBusy = false;
                if (_pendingUpdate != null && _pendingUpdate.Status == UpdateCheckStatus.UpdateAvailable)
                {
                    ApplyUpdateAvailableUi(_pendingUpdate);
                }
                else
                {
                    ApplyUpdateIdleUi();
                }
                return;
            }
            if (_btnCheckUpdate != null && !_btnCheckUpdate.IsDisposed)
            {
                _btnCheckUpdate.Enabled = false;
            }
            try { active.Cancel(); } catch { }
        }

        // Detaches and cancels any active update operation during form teardown, locale rebuild,
        // or starting a fresh request. Never calls Dispose() here; the owning async method's
        // finally block disposes its own CancellationTokenSource once execution unwinds.
        private void AbortAndDetachUpdateOperation()
        {
            CancellationTokenSource active = _updateCts;
            _updateCts = null;
            _updateBusy = false;
            if (active != null)
            {
                try { active.Cancel(); } catch { }
            }
        }

        private void ApplyUpdateIdleUi()
        {
            if (_lblUpdateStatus == null || _lblUpdateStatus.IsDisposed) return;
            string curVer = UpdateChecker.GetCurrentVersion();
            _lblUpdateStatus.ForeColor = Color.FromArgb(51, 65, 85);
            _lblUpdateStatus.Text = T(
                "目前安裝版本：v" + curVer + "。輸入法引擎 100% 離線，僅在點按「檢查更新」時透過 HTTPS 連線至 GitHub Releases。",
                "当前安装版本：v" + curVer + "。输入法引擎 100% 离线，仅在点击“检查更新”时通过 HTTPS 连接至 GitHub Releases。",
                "Installed version: v" + curVer + ". The IME engine is 100% offline; GitHub Releases is contacted over HTTPS only when you click Check for Updates.");
            if (_prgUpdate != null) _prgUpdate.Visible = false;
            if (_btnCheckUpdate != null)
            {
                _btnCheckUpdate.Text = T("檢查更新", "检查更新", "Check for Updates");
                _btnCheckUpdate.Enabled = true;
            }
            if (_btnInstallUpdate != null)
            {
                _btnInstallUpdate.Visible = false;
                _btnInstallUpdate.Enabled = true;
            }
            if (_btnReleaseNotes != null) _btnReleaseNotes.Visible = false;
            _pendingUpdate = null;
        }

        private void ApplyUpdateAvailableUi(UpdateCheckResult info)
        {
            if (info == null || _lblUpdateStatus == null || _lblUpdateStatus.IsDisposed) return;
            _pendingUpdate = info;
            string curVer = string.IsNullOrEmpty(info.CurrentVersion) ? UpdateChecker.GetCurrentVersion() : info.CurrentVersion;
            string newVer = info.LatestVersion ?? "";
            _lblUpdateStatus.ForeColor = Color.FromArgb(88, 28, 135);
            _lblUpdateStatus.Text = T(
                "發現新版本 v" + newVer + "（目前已安裝 v" + curVer + "）。下載後會驗證 SHA-256 校驗值，升級將完整保留您的個人詞庫、粵語詞頻、自訂 .cin 碼表與偏好設定。安裝完成後請重新啟動 Windows，以確保 KeyKeyWin 正常運作。",
                "发现新版本 v" + newVer + "（当前已安装 v" + curVer + "）。下载后会验证 SHA-256 校验值，升级将完整保留您的个人词库、粤语词频、自定义 .cin 码表与偏好设置。安装完成后请重新启动 Windows，以确保 KeyKeyWin 正常运作。",
                "New version v" + newVer + " is available (installed: v" + curVer + "). The installer is verified against SHA-256 before launch and preserves all user phrases, Cantonese frequencies, custom .cin tables, and preferences. Please reboot Windows after installing so KeyKeyWin operates properly.");
            if (_prgUpdate != null) _prgUpdate.Visible = false;
            if (_btnCheckUpdate != null)
            {
                _btnCheckUpdate.Text = T("重新檢查", "重新检查", "Check Again");
                _btnCheckUpdate.Enabled = true;
            }
            if (_btnInstallUpdate != null)
            {
                _btnInstallUpdate.Text = T(
                    "下載並立即升級 (v" + newVer + ")",
                    "下载并立即升级 (v" + newVer + ")",
                    "Download and Upgrade (v" + newVer + ")");
                _btnInstallUpdate.Visible = true;
                _btnInstallUpdate.Enabled = true;
            }
            if (_btnReleaseNotes != null)
            {
                _btnReleaseNotes.Visible = !string.IsNullOrEmpty(info.ReleasePageUrl);
            }
        }

        private void OpenValidatedReleaseNotesUrl()
        {
            string url = (_pendingUpdate != null && !string.IsNullOrEmpty(_pendingUpdate.ReleasePageUrl))
                ? _pendingUpdate.ReleasePageUrl
                : UpdateChecker.ReleasesFallbackWebUrl;
            Uri parsed;
            if (!Uri.TryCreate(url, UriKind.Absolute, out parsed) || !UpdateChecker.IsTrustedGitHubHtmlReleaseUri(parsed))
            {
                url = UpdateChecker.ReleasesFallbackWebUrl;
            }
            try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true }); }
            catch { }
        }

        private void TriggerUserUpdateCheck()
        {
            if (OnUpdateCheckTriggeredForTest != null)
            {
                OnUpdateCheckTriggeredForTest();
                return;
            }
            BeginCheckForUpdatesAsync();
        }

        private async void BeginCheckForUpdatesAsync()
        {
            if (IsDisposed || Disposing || _updateBusy) return;
            AbortAndDetachUpdateOperation();
            _updateBusy = true;
            _pendingUpdate = null;
            var cts = new CancellationTokenSource();
            _updateCts = cts;

            if (_lblUpdateStatus != null)
            {
                _lblUpdateStatus.ForeColor = Color.FromArgb(51, 65, 85);
                _lblUpdateStatus.Text = T(
                    "正在透過 HTTPS 檢查 GitHub 最新版本...",
                    "正在通过 HTTPS 检查 GitHub 最新版本...",
                    "Checking GitHub Releases over HTTPS...");
            }
            if (_prgUpdate != null)
            {
                _prgUpdate.Style = ProgressBarStyle.Marquee;
                _prgUpdate.Visible = true;
            }
            if (_btnCheckUpdate != null)
            {
                _btnCheckUpdate.Text = T("取消", "取消", "Cancel");
                _btnCheckUpdate.Enabled = true;
            }
            if (_btnInstallUpdate != null) _btnInstallUpdate.Visible = false;
            if (_btnReleaseNotes != null) _btnReleaseNotes.Visible = false;

            try
            {
                UpdateCheckResult res = await UpdateChecker.CheckLatestReleaseAsync(cts.Token);
                if (IsDisposed || Disposing || _updateCts != cts) return;

                _updateBusy = false;
                if (_prgUpdate != null) _prgUpdate.Visible = false;

                if (res.Status == UpdateCheckStatus.UpToDate)
                {
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.ForeColor = Color.FromArgb(22, 101, 52);
                        _lblUpdateStatus.Text = T(
                            "您目前已是最新版本（v" + res.CurrentVersion + "）。",
                            "您当前已是最新版本（v" + res.CurrentVersion + "）。",
                            "KeyKeyWin is up to date (v" + res.CurrentVersion + ").");
                    }
                    if (_btnCheckUpdate != null)
                    {
                        _btnCheckUpdate.Text = T("檢查更新", "检查更新", "Check for Updates");
                        _btnCheckUpdate.Enabled = true;
                    }
                    if (_btnReleaseNotes != null)
                    {
                        _pendingUpdate = res;
                        _btnReleaseNotes.Visible = !string.IsNullOrEmpty(res.ReleasePageUrl);
                    }
                }
                else if (res.Status == UpdateCheckStatus.UpdateAvailable)
                {
                    ApplyUpdateAvailableUi(res);
                }
                else
                {
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.ForeColor = Color.FromArgb(185, 28, 28);
                        _lblUpdateStatus.Text = T(
                            "檢查更新失敗：" + (res.ErrorMessage ?? "無法連線至 GitHub。"),
                            "检查更新失败：" + (res.ErrorMessage ?? "无法连接至 GitHub。"),
                            "Update check failed: " + (res.ErrorMessage ?? "Unable to reach GitHub Releases."));
                    }
                    if (_btnCheckUpdate != null)
                    {
                        _btnCheckUpdate.Text = T("重試檢查", "重试检查", "Retry");
                        _btnCheckUpdate.Enabled = true;
                    }
                    if (_btnReleaseNotes != null) _btnReleaseNotes.Visible = true;
                }
            }
            catch (OperationCanceledException)
            {
                if (!IsDisposed && !Disposing && _updateCts == cts)
                {
                    _updateBusy = false;
                    ApplyUpdateIdleUi();
                }
            }
            catch (Exception ex)
            {
                if (!IsDisposed && !Disposing && _updateCts == cts)
                {
                    _updateBusy = false;
                    if (_prgUpdate != null) _prgUpdate.Visible = false;
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.ForeColor = Color.FromArgb(185, 28, 28);
                        _lblUpdateStatus.Text = T(
                            "檢查更新發生錯誤：" + ex.Message,
                            "检查更新发生错误：" + ex.Message,
                            "Update check error: " + ex.Message);
                    }
                    if (_btnCheckUpdate != null)
                    {
                        _btnCheckUpdate.Text = T("重試檢查", "重试检查", "Retry");
                        _btnCheckUpdate.Enabled = true;
                    }
                    if (_btnReleaseNotes != null) _btnReleaseNotes.Visible = true;
                }
            }
            finally
            {
                if (_updateCts == cts)
                {
                    _updateCts = null;
                }
                try { cts.Dispose(); } catch { }
            }
        }

        private Func<UpdateCheckResult, IProgress<UpdateDownloadProgress>, CancellationToken, Task<VerifiedInstallerResult>> _updateDownloadOverrideForTest;

        private Task<VerifiedInstallerResult> DownloadUpdateInstallerForUiAsync(
            UpdateCheckResult targetUpdate,
            IProgress<UpdateDownloadProgress> progress,
            CancellationToken ct)
        {
            if (_updateDownloadOverrideForTest != null)
            {
                return _updateDownloadOverrideForTest(targetUpdate, progress, ct);
            }
            return UpdateChecker.DownloadAndVerifyInstallerAsync(targetUpdate, progress, ct);
        }

        private async void BeginDownloadAndUpgradeAsync()
        {
            await BeginDownloadAndUpgradeCoreAsync();
        }

        private async Task BeginDownloadAndUpgradeCoreAsync()
        {
            if (IsDisposed || Disposing || _updateBusy || _pendingUpdate == null || _pendingUpdate.Status != UpdateCheckStatus.UpdateAvailable)
            {
                return;
            }

            if (_isDirty)
            {
                DialogResult saveChoice = MessageBox.Show(
                    this,
                    T(
                        "您在偏好設定中有尚未儲存的變更。要在下載並升級前先儲存嗎？\n\n按「是」儲存變更並繼續升級，按「否」略過未儲存變更並繼續，或按「取消」返回。",
                        "您在偏好设置中有尚未保存的更改。要在下载并升级前先保存吗？\n\n按“是”保存更改并继续升级，按“否”忽略未保存更改并继续，或按“取消”返回。",
                        "You have unsaved changes in Preferences. Save them before downloading and upgrading?\n\nClick Yes to save and continue, No to discard unsaved edits and continue, or Cancel to stay."),
                    Text,
                    MessageBoxButtons.YesNoCancel,
                    MessageBoxIcon.Question);
                if (saveChoice == DialogResult.Cancel)
                {
                    return;
                }
                if (saveChoice == DialogResult.Yes)
                {
                    SaveSettings(false);
                }
            }

            UpdateCheckResult targetUpdate = _pendingUpdate;
            AbortAndDetachUpdateOperation();
            _updateBusy = true;
            var cts = new CancellationTokenSource();
            _updateCts = cts;

            if (_btnInstallUpdate != null) _btnInstallUpdate.Enabled = false;
            if (_btnCheckUpdate != null)
            {
                _btnCheckUpdate.Text = T("取消下載", "取消下载", "Cancel Download");
                _btnCheckUpdate.Enabled = true;
            }
            if (_prgUpdate != null)
            {
                _prgUpdate.Style = ProgressBarStyle.Continuous;
                _prgUpdate.Minimum = 0;
                _prgUpdate.Maximum = 100;
                _prgUpdate.Value = 0;
                _prgUpdate.Visible = true;
            }
            if (_lblUpdateStatus != null)
            {
                _lblUpdateStatus.ForeColor = Color.FromArgb(51, 65, 85);
                _lblUpdateStatus.Text = T(
                    "正在下載 SHA256SUMS.txt 並準備下載 KeyKeyWin-Setup-" + targetUpdate.LatestVersion + ".exe...",
                    "正在下载 SHA256SUMS.txt 并准备下载 KeyKeyWin-Setup-" + targetUpdate.LatestVersion + ".exe...",
                    "Downloading SHA256SUMS.txt and preparing KeyKeyWin-Setup-" + targetUpdate.LatestVersion + ".exe...");
            }

            var progress = new Progress<UpdateDownloadProgress>(p =>
            {
                if (IsDisposed || Disposing || _updateCts != cts || p == null) return;
                if (p.VerifyingHash)
                {
                    if (_prgUpdate != null) _prgUpdate.Style = ProgressBarStyle.Marquee;
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.Text = T(
                            "正在驗證安裝程式 SHA-256 數位雜湊...",
                            "正在验证安装程序 SHA-256 校验值...",
                            "Verifying installer SHA-256 digest...");
                    }
                    return;
                }
                double recvMb = p.BytesReceived / (1024.0 * 1024.0);
                double totalMb = p.TotalBytes / (1024.0 * 1024.0);
                int pct = (p.TotalBytes > 0) ? (int)Math.Max(0, Math.Min(100, (p.BytesReceived * 100L) / p.TotalBytes)) : 0;
                if (_prgUpdate != null && _prgUpdate.Style == ProgressBarStyle.Continuous)
                {
                    _prgUpdate.Value = pct;
                }
                if (_lblUpdateStatus != null)
                {
                    _lblUpdateStatus.Text = (p.TotalBytes > 0)
                        ? T(
                            string.Format(CultureInfo.InvariantCulture, "正在下載 v{0}（{1:0.0} / {2:0.0} MiB，{3}%）...", targetUpdate.LatestVersion, recvMb, totalMb, pct),
                            string.Format(CultureInfo.InvariantCulture, "正在下载 v{0}（{1:0.0} / {2:0.0} MiB，{3}%）...", targetUpdate.LatestVersion, recvMb, totalMb, pct),
                            string.Format(CultureInfo.InvariantCulture, "Downloading v{0} ({1:0.0} / {2:0.0} MiB, {3}%)...", targetUpdate.LatestVersion, recvMb, totalMb, pct))
                        : T(
                            string.Format(CultureInfo.InvariantCulture, "正在下載 v{0}（{1:0.0} MiB）...", targetUpdate.LatestVersion, recvMb),
                            string.Format(CultureInfo.InvariantCulture, "正在下载 v{0}（{1:0.0} MiB）...", targetUpdate.LatestVersion, recvMb),
                            string.Format(CultureInfo.InvariantCulture, "Downloading v{0} ({1:0.0} MiB)...", targetUpdate.LatestVersion, recvMb));
                }
            });

            VerifiedInstallerResult verified;
            try
            {
                verified = await DownloadUpdateInstallerForUiAsync(targetUpdate, progress, cts.Token);
                if (IsDisposed || Disposing || _updateCts != cts) return;
            }
            catch (OperationCanceledException)
            {
                if (!IsDisposed && !Disposing && _updateCts == cts)
                {
                    _updateBusy = false;
                    ApplyUpdateAvailableUi(targetUpdate);
                }
                return;
            }
            catch (Exception ex)
            {
                if (!IsDisposed && !Disposing && _updateCts == cts)
                {
                    _updateBusy = false;
                    if (_prgUpdate != null) _prgUpdate.Visible = false;
                    if (_btnInstallUpdate != null) _btnInstallUpdate.Enabled = true;
                    if (_btnCheckUpdate != null)
                    {
                        _btnCheckUpdate.Text = T("重新檢查", "重新检查", "Check Again");
                        _btnCheckUpdate.Enabled = true;
                    }
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.ForeColor = Color.FromArgb(185, 28, 28);
                        _lblUpdateStatus.Text = T(
                            "下載或 SHA-256 驗證失敗（已自動刪除暫存檔）：" + ex.Message,
                            "下载或 SHA-256 验证失败（已自动删除临时文件）：" + ex.Message,
                            "Download or SHA-256 verification failed (temporary file deleted): " + ex.Message);
                    }
                }
                return;
            }
            finally
            {
                if (_updateCts == cts)
                {
                    _updateCts = null;
                }
                try { cts.Dispose(); } catch { }
            }

            _updateBusy = false;
            if (_prgUpdate != null) _prgUpdate.Visible = false;
            if (_lblUpdateStatus != null)
            {
                _lblUpdateStatus.ForeColor = Color.FromArgb(22, 101, 52);
                _lblUpdateStatus.Text = T(
                    "SHA-256 驗證通過，正在啟動升級安裝程式...",
                    "SHA-256 验证通过，正在启动升级安装程序...",
                    "SHA-256 verified. Launching upgrade installer...");
            }

            if (_isDirty)
            {
                DialogResult saveLate = MessageBox.Show(
                    this,
                    T("偏好設定有未儲存的變更，要在啟動升級前儲存嗎？", "偏好设置中有未保存的更改，要在启动升级前保存吗？", "Save unsaved Preferences edits before launching the upgrade installer?"),
                    Text,
                    MessageBoxButtons.YesNoCancel,
                    MessageBoxIcon.Question);
                if (IsDisposed || Disposing) return;
                if (saveLate == DialogResult.Cancel)
                {
                    ApplyUpdateAvailableUi(targetUpdate);
                    return;
                }
                if (saveLate == DialogResult.Yes)
                {
                    SaveSettings(false);
                }
            }

            try
            {
                Process.Start(new ProcessStartInfo
                {
                    FileName = verified.InstallerPath,
                    Arguments = "--upgrade",
                    WorkingDirectory = verified.StageDirectory,
                    UseShellExecute = true
                });
                _suppressUnsavedClosePrompt = true;
                Close();
            }
            catch (Exception launchEx)
            {
                if (!IsDisposed && !Disposing)
                {
                    if (_btnInstallUpdate != null) _btnInstallUpdate.Enabled = true;
                    if (_btnCheckUpdate != null)
                    {
                        _btnCheckUpdate.Text = T("重新檢查", "重新检查", "Check Again");
                        _btnCheckUpdate.Enabled = true;
                    }
                    if (_lblUpdateStatus != null)
                    {
                        _lblUpdateStatus.ForeColor = Color.FromArgb(185, 28, 28);
                        _lblUpdateStatus.Text = T(
                            "安裝程式已通過 SHA-256 驗證，但無法自動啟動：" + launchEx.Message,
                            "安装程序已通过 SHA-256 验证，但无法自动启动：" + launchEx.Message,
                            "Installer passed SHA-256 verification, but could not be launched: " + launchEx.Message);
                    }
                }
            }
        }

        private static void SelectComboByKey(ComboBox cmb, string key)
        {
            for (int i = 0; i < cmb.Items.Count; ++i)
            {
                if (cmb.Items[i] is KeyValuePair<string, string>)
                {
                    var kv = (KeyValuePair<string, string>)cmb.Items[i];
                    if (string.Equals(kv.Key, key, StringComparison.Ordinal))
                    {
                        cmb.SelectedIndex = i;
                        return;
                    }
                }
            }
            if (cmb.Items.Count > 0) cmb.SelectedIndex = 0;
        }

        private static string SelectedComboKey(ComboBox cmb, string fallback)
        {
            if (cmb.SelectedItem is KeyValuePair<string, string>)
            {
                return ((KeyValuePair<string, string>)cmb.SelectedItem).Key;
            }
            return fallback;
        }

        private static void SelectPunctuationStyleCombo(ComboBox cmb, string key)
        {
            if (cmb == null) return;
            string norm = key ?? string.Empty;
            for (int i = 0; i < cmb.Items.Count; ++i)
            {
                if (cmb.Items[i] is KeyValuePair<string, string>)
                {
                    var kv = (KeyValuePair<string, string>)cmb.Items[i];
                    if (string.Equals(kv.Key, norm, StringComparison.Ordinal))
                    {
                        cmb.Tag = null;
                        cmb.SelectedIndex = i;
                        return;
                    }
                }
            }
            // Preserve custom non-preset UseOverrideTable values in Tag without mutating ComboBox.Items
            // (keeping DPI ComboBox width verification deterministic) and leave SelectedIndex = -1 so
            // selecting any of the 3 presets (including index 0) fires SelectedIndexChanged and clears Tag.
            cmb.SelectedIndex = -1;
            cmb.Tag = norm;
        }

        private static string EffectivePunctuationStyleKey(ComboBox cmb)
        {
            if (cmb != null)
            {
                string custom = cmb.Tag as string;
                if (!string.IsNullOrEmpty(custom))
                {
                    return custom;
                }
            }
            return SelectedComboKey(cmb, string.Empty);
        }

        private static void SelectCharacterSetCombo(ComboBox cmb, string key)
        {
            if (cmb == null) return;
            string raw = (key ?? string.Empty).Trim();
            string norm = raw;
            if (string.Equals(raw, "BIG5-HKSCS", StringComparison.OrdinalIgnoreCase))
            {
                norm = "BIG5-HKSCS";
            }
            else if (string.Equals(raw, "BIG-5", StringComparison.OrdinalIgnoreCase))
            {
                norm = "BIG-5";
            }
            for (int i = 0; i < cmb.Items.Count; ++i)
            {
                if (cmb.Items[i] is KeyValuePair<string, string>)
                {
                    var kv = (KeyValuePair<string, string>)cmb.Items[i];
                    if (string.Equals(kv.Key, norm, StringComparison.Ordinal))
                    {
                        cmb.Tag = null;
                        cmb.SelectedIndex = i;
                        return;
                    }
                }
            }
            // Preserve custom non-preset UseCharactersSupportedByEncoding values in Tag without mutating ComboBox.Items.
            cmb.Tag = raw;
            cmb.SelectedIndex = -1;
        }

        private static string EffectiveCharacterSetKey(ComboBox cmb)
        {
            if (cmb != null)
            {
                string custom = cmb.Tag as string;
                if (!string.IsNullOrEmpty(custom))
                {
                    return custom;
                }
            }
            return SelectedComboKey(cmb, string.Empty);
        }

        private string GetBuiltInModuleDisplayName(string moduleId)
        {
            switch (moduleId)
            {
                case "SmartCantonese": return T("智慧粵語（新耶魯／耶魯）", "智慧粤语（新耶鲁／耶鲁）", "Smart Cantonese (NewYale / Yale)");
                case "BlendedMixed": return T("混合輸入（倉頡＋粵語＋英譯）", "混合输入（仓颉＋粤语＋英译）", "Mixed (Cangjie + Cantonese + EN)");
                case "Generic-NewYale-cin": return T("新耶魯（單字碼表）", "新耶鲁（单字码表）", "NewYale (Single-Char Table)");
                case "Generic-Relaxhk-cin": return T("鬆馳耶魯 (RelaxHK)", "松驰耶鲁 (RelaxHK)", "RelaxHK Cantonese (鬆馳耶魯)");
                case "Generic-simplex-cin": return T("速成三代", "速成三代", "Quick 3");
                case "Generic-cj-cin": return T("倉頡三代", "仓颉三代", "Cangjie 3");
                case "Generic-simplex5-hk-cin": return T("速成五代（香港）", "速成五代（香港）", "Quick 5 (HK)");
                case "Generic-cj5-hk-cin": return T("倉頡五代（香港）", "仓颉五代（香港）", "Cangjie 5 (HK)");
                case "Generic-stroke5-cin": return T("五筆畫", "五笔画", "5-Stroke");
                case "HanyuPinyin": return T("漢語拼音", "汉语拼音", "Hanyu Pinyin");
                case "SmartMandarin": return T("好打注音", "好打注音", "Smart Phonetic");
                case "TraditionalMandarin": return T("傳統注音", "传统注音", "Traditional Phonetic");
                default: return moduleId;
            }
        }

        private List<ModuleListItem> BuildAllModuleItems()
        {
            var list = new List<ModuleListItem>();
            var seen = new HashSet<string>(StringComparer.Ordinal);
            Action<string, string> add = (id, name) =>
            {
                if (!string.IsNullOrEmpty(id) && seen.Add(id))
                {
                    list.Add(new ModuleListItem(id, name));
                }
            };

            for (int i = 0; i < CinHelper.BuiltInOrderedModuleIds.Length; ++i)
            {
                string id = CinHelper.BuiltInOrderedModuleIds[i];
                add(id, GetBuiltInModuleDisplayName(id));
            }

            for (int i = 0; i < _installedGenericCins.Count; ++i)
            {
                CinTableInfo cin = _installedGenericCins[i];
                add(cin.ModuleId, cin.GetLocalizedName(_lang));
            }
            return list;
        }

        private void PopulateModuleManagementList()
        {
            _populatingModules = true;
            try
            {
                _chkModules.Items.Clear();
                _moduleListIds.Clear();

                bool hasSuppressedKey = _generalDoc.Arrays.ContainsKey("ModulesSuppressedFromUI");
                List<string> suppressed = _generalDoc.GetArray("ModulesSuppressedFromUI");
                var suppressedSet = new HashSet<string>(suppressed, StringComparer.OrdinalIgnoreCase);
                if (!hasSuppressedKey)
                {
                    string persistedPrimary = _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod);
                    if (string.IsNullOrEmpty(persistedPrimary)) persistedPrimary = PlistStore.DefaultPrimaryInputMethod;
                    if (!string.Equals(persistedPrimary, "Generic-NewYale-cin", StringComparison.OrdinalIgnoreCase))
                    {
                        suppressedSet.Add("Generic-NewYale-cin");
                    }
                }
                List<ModuleListItem> items = BuildAllModuleItems();

                int checkedCount = 0;
                for (int i = 0; i < items.Count; ++i)
                {
                    ModuleListItem item = items[i];
                    bool isSuppressed = suppressedSet.Contains(item.Id) ||
                                        (item.Id == "TraditionalMandarin" && suppressedSet.Contains("TraditionalMandarins"));
                    bool isChecked = !isSuppressed;
                    if (isChecked) checkedCount++;
                    _moduleListIds.Add(item.Id);
                    _chkModules.Items.Add(item, isChecked);
                }

                // Guarantee at least one module stays checked (matches PanelGeneral.cs:372).
                if (checkedCount == 0 && _chkModules.Items.Count > 0)
                {
                    _chkModules.SetItemChecked(0, true);
                }
            }
            finally
            {
                _populatingModules = false;
            }

            SyncPrimaryImDropdownFromCheckedModules(-1, CheckState.Indeterminate);
        }

        private void OnModuleItemCheck(object sender, ItemCheckEventArgs e)
        {
            if (_populatingModules) return;

            if (e.NewValue == CheckState.Unchecked && _chkModules.CheckedItems.Count <= 1)
            {
                e.NewValue = CheckState.Checked;
                return;
            }

            SyncPrimaryImDropdownFromCheckedModules(e.Index, e.NewValue);
            MarkDirty();
        }

        private void SyncPrimaryImDropdownFromCheckedModules(int pendingIndex, CheckState pendingState)
        {
            string prevSelected = SelectedComboKey(_cmbPrimaryIm, _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod));
            _cmbPrimaryIm.Items.Clear();

            string firstEnabledId = null;
            for (int i = 0; i < _chkModules.Items.Count; ++i)
            {
                bool isChecked = (i == pendingIndex)
                    ? (pendingState == CheckState.Checked)
                    : _chkModules.GetItemChecked(i);
                if (!isChecked) continue;

                var item = _chkModules.Items[i] as ModuleListItem;
                if (item == null) continue;
                if (firstEnabledId == null) firstEnabledId = item.Id;
                _cmbPrimaryIm.Items.Add(new KeyValuePair<string, string>(item.Id, item.DisplayName));
            }

            if (_cmbPrimaryIm.Items.Count == 0 && _chkModules.Items.Count > 0)
            {
                var fallbackItem = _chkModules.Items[0] as ModuleListItem;
                if (fallbackItem != null)
                {
                    firstEnabledId = fallbackItem.Id;
                    _cmbPrimaryIm.Items.Add(new KeyValuePair<string, string>(fallbackItem.Id, fallbackItem.DisplayName));
                }
            }

            bool foundPrev = false;
            for (int i = 0; i < _cmbPrimaryIm.Items.Count; ++i)
            {
                var kv = (KeyValuePair<string, string>)_cmbPrimaryIm.Items[i];
                if (string.Equals(kv.Key, prevSelected, StringComparison.Ordinal))
                {
                    _cmbPrimaryIm.SelectedIndex = i;
                    foundPrev = true;
                    break;
                }
            }
            if (!foundPrev && !string.IsNullOrEmpty(firstEnabledId))
            {
                SelectComboByKey(_cmbPrimaryIm, firstEnabledId);
            }
            if (_activeLayoutBatch == null)
            {
                WinFormsDpiHelper.FitComboBoxWidth(_cmbPrimaryIm, _dpiScale, 260, 440, Font);
            }
        }

        private void PopulateReverseLookupItems(string desiredSelection, Graphics measureGraphics = null)
        {
            _cmbReverseLookup.Items.Clear();
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("", T("停用字根反查", "停用字根反查", "Disabled")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Generic-NewYale-cin", T("反查新耶魯 (NewYale)", "反查新耶鲁 (NewYale)", "Reverse Lookup: NewYale Cantonese")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Cantonese-Yale", T("反查粵語耶魯拼音 (Yale)", "反查粤语耶鲁拼音 (Yale)", "Reverse Lookup: Cantonese Yale")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Cantonese-SidneyLau", T("反查劉錫祥拼音 (Sidney Lau)", "反查刘锡祥拼音 (Sidney Lau)", "Reverse Lookup: Sidney Lau")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Cantonese-EduHK", T("反查教育學院拼音 (EduHK)", "反查教育学院拼音 (EduHK)", "Reverse Lookup: EduHK / ILE")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Generic-Relaxhk-cin", T("反查鬆馳耶魯 (RelaxHK)", "反查松驰耶鲁 (RelaxHK)", "Reverse Lookup: RelaxHK Cantonese")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Generic-cj-cin", T("反查倉頡三代", "反查仓颉三代", "Reverse Lookup: Cangjie 3")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Generic-cj5-hk-cin", T("反查倉頡五代（香港）", "反查仓颉五代（香港）", "Reverse Lookup: Cangjie 5 (HK)")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Generic-stroke5-cin", T("反查五筆畫", "反查五笔画", "Reverse Lookup: 5-Stroke")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Mandarin-bpmf-cin", T("反查注音讀音", "反查注音读音", "Reverse Lookup: Bopomofo")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin", T("反查漢語拼音", "反查汉语拼音", "Reverse Lookup: Hanyu Pinyin")));
            _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>("ReverseLookup-Cantonese-Jyutping", T("反查粵語粵拼 (Jyutping)", "反查粤语粤拼 (Jyutping)", "Reverse Lookup: Cantonese Jyutping")));

            for (int i = 0; i < _installedGenericCins.Count; ++i)
            {
                CinTableInfo cin = _installedGenericCins[i];
                string revKey = "ReverseLookup-" + cin.ModuleId;
                string revLabel = T("反查：", "反查：", "Reverse Lookup: ") + cin.GetLocalizedName(_lang);
                _cmbReverseLookup.Items.Add(new KeyValuePair<string, string>(revKey, revLabel));
            }
            SelectComboByKey(_cmbReverseLookup, desiredSelection ?? string.Empty);
            WinFormsDpiHelper.FitComboBoxWidth(_cmbReverseLookup, _dpiScale, 260, 440, Font, measureGraphics);
        }

        private void PopulateGenericTabList(string selectModuleId)
        {
            _loadingGenericPane = true;
            try
            {
                _lstGenericModules.Items.Clear();

                // Canonical v1.2.1 order: #2 BlendedMixed first, then built-in .cin modules, then custom .cin tables.
                _lstGenericModules.Items.Add(new ModuleListItem("BlendedMixed", GetBuiltInModuleDisplayName("BlendedMixed")));

                List<CinTableInfo> allGeneric = GetAllConfigurableGenericModules();
                for (int i = 0; i < allGeneric.Count; ++i)
                {
                    CinTableInfo cin = allGeneric[i];
                    if (!_genericDocs.ContainsKey(cin.ModuleId))
                    {
                        _genericDocs[cin.ModuleId] = CinHelper.LoadOrCreateDefaultGenericPlist(_userDir, cin.ModuleId);
                    }
                    _lstGenericModules.Items.Add(new ModuleListItem(cin.ModuleId, cin.GetLocalizedName(_lang)));
                }

                string desiredId = selectModuleId;
                if (string.IsNullOrEmpty(desiredId) && _generalDoc != null)
                {
                    string primaryId = _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod);
                    if (!string.IsNullOrEmpty(primaryId))
                    {
                        desiredId = primaryId;
                    }
                }

                int targetIdx = -1;
                if (!string.IsNullOrEmpty(desiredId))
                {
                    for (int i = 0; i < _lstGenericModules.Items.Count; ++i)
                    {
                        var item = _lstGenericModules.Items[i] as ModuleListItem;
                        if (item != null && string.Equals(item.Id, desiredId, StringComparison.OrdinalIgnoreCase))
                        {
                            targetIdx = i;
                            break;
                        }
                    }
                }

                if (_lstGenericModules.Items.Count > 0)
                {
                    _lstGenericModules.SelectedIndex = targetIdx >= 0 ? targetIdx : 0;
                }
                else
                {
                    _activeGenericModuleId = null;
                }
            }
            finally
            {
                _loadingGenericPane = false;
            }
            LoadSelectedGenericPane();
        }

        private void OnGenericModuleSelectedIndexChanged(object sender, EventArgs e)
        {
            if (_loadingGenericPane || _suppressDirty) return;
            CommitActiveGenericControlsToDoc();
            LoadSelectedGenericPane();
        }

        private void OnGenericOptionChanged(object sender, EventArgs e)
        {
            if (_loadingGenericPane || _suppressDirty) return;
            CommitActiveGenericControlsToDoc();
        }

        private void OnGenericWildcardCheckedChanged(object sender, EventArgs e)
        {
            if (_loadingGenericPane || _suppressDirty) return;
            _genWildcardTouched = true;
            CommitActiveGenericControlsToDoc();
        }

        private void RefreshBlendedGlobalStatusLabel()
        {
            if (_lblBlendedGlobalStatus == null || _lblBlendedGlobalStatus.IsDisposed) return;
            bool assocOn = _chkAssociatedPhrase != null && _chkAssociatedPhrase.Checked;
            bool enOn = _chkEnableEnglishTranslation != null && _chkEnableEnglishTranslation.Checked;
            string onTxt = T("已開啟", "已开启", "ON");
            string offTxt = T("已關閉", "已关闭", "OFF");
            _lblBlendedGlobalStatus.Text = T(
                "目前全域設定：聯想詞（" + (assocOn ? onTxt : offTxt) + "） · 英譯中／粵候選（" + (enOn ? onTxt : offTxt) + "）",
                "当前全局设置：联想词（" + (assocOn ? onTxt : offTxt) + "） · 英译中／粤候选（" + (enOn ? onTxt : offTxt) + "）",
                "Global switches: Associated Phrases (" + (assocOn ? onTxt : offTxt) + ") · English Translation (" + (enOn ? onTxt : offTxt) + ")");
        }

        private void CommitActiveGenericControlsToDoc()
        {
            if (string.IsNullOrEmpty(_activeGenericModuleId)) return;
            TableModuleKind kind = GetTableModuleKind(_activeGenericModuleId);
            if (kind == TableModuleKind.BlendedMixed)
            {
                if (_blendedMixedDoc != null)
                {
                    if (_cmbBlendedCjGen != null)
                    {
                        string blendedGen = string.Equals(SelectedComboKey(_cmbBlendedCjGen, "3"), "5", StringComparison.Ordinal) ? "5" : "3";
                        _blendedMixedDoc.SetString("CangjieGeneration", blendedGen);
                    }
                    if (_cmbBlendedSpaceMode != null)
                    {
                        string defKey = PlistStore.DefaultUseSpaceAsFirstCandidate ? "SendCandidate" : "NextPage";
                        _blendedMixedDoc.SetBool("UseSpaceAsFirstCandidateSelectionKey",
                            string.Equals(SelectedComboKey(_cmbBlendedSpaceMode, defKey), "SendCandidate", StringComparison.Ordinal));
                    }
                }
                return;
            }

            PlistDocument doc;
            if (!_genericDocs.TryGetValue(_activeGenericModuleId, out doc) || doc == null) return;

            // Lossless write: only persist keys owned by the controls visible for this TableModuleKind.
            doc.SetString("UseOverrideTable", EffectivePunctuationStyleKey(_cmbGenPunctStyle));
            if (_cmbGenSpaceMode != null)
            {
                string defSpaceKey = PlistStore.DefaultUseSpaceAsFirstCandidate ? "SendCandidate" : "NextPage";
                doc.SetBool("UseSpaceAsFirstCandidateSelectionKey",
                    string.Equals(SelectedComboKey(_cmbGenSpaceMode, defSpaceKey), "SendCandidate", StringComparison.Ordinal));
            }
            doc.SetBool("UseDynamicFrequency", _chkGenDynamicFreq.Checked);
            bool liveCompose = _rbGenComposeLive != null && _rbGenComposeLive.Checked;
            doc.SetBool("ComposeWhileTyping", liveCompose);
            doc.SetBool("ClearReadingBufferAtCompositionError", !liveCompose && _chkGenClearOnError != null && _chkGenClearOnError.Checked);
            doc.SetBool("ShiftKeyAlwaysCommitUppercaseCharacters", _chkGenShiftUppercase != null && _chkGenShiftUppercase.Checked);

            if (_genCharSetVisible && _cmbGenCharSet != null)
            {
                doc.SetString("UseCharactersSupportedByEncoding", EffectiveCharacterSetKey(_cmbGenCharSet));
            }
            if (_genMaxLenVisible && _numGenMaxLen != null)
            {
                doc.SetString("MaximumRadicalLength", ((int)_numGenMaxLen.Value).ToString());
            }
            if (_genCommitAtMaxVisible && _chkGenCommitAtMax != null)
            {
                doc.SetBool("ShouldCommitAtMaximumRadicalLength", _chkGenCommitAtMax.Checked);
            }
            if (_genWildcardCheckVisible && _chkGenWildcard != null)
            {
                if (_genWildcardTouched)
                {
                    doc.SetString("MatchOneChar", _chkGenWildcard.Checked ? "?" : string.Empty);
                    doc.SetString("MatchZeroOrMoreChar", _chkGenWildcard.Checked ? "*" : string.Empty);
                }
            }
            else if (_genWildcardGroupVisible && _txtGenMatchOne != null && _txtGenMatchMore != null)
            {
                doc.SetString("MatchOneChar", _txtGenMatchOne.Text ?? string.Empty);
                doc.SetString("MatchZeroOrMoreChar", _txtGenMatchMore.Text ?? string.Empty);
            }
            if (_stroke5NumpadVisible)
            {
                doc.SetBool("UseNumpadStrokeKeys", _chkGenStroke5Numpad != null && _chkGenStroke5Numpad.Checked);
                doc.SetBool("UseUiojklStrokeKeys", _chkGenStroke5Uiojkl != null && _chkGenStroke5Uiojkl.Checked);
            }
        }

        private void LoadSelectedGenericPane()
        {
            _loadingGenericPane = true;
            try
            {
                _genWildcardTouched = false;
                ModuleListItem selected = _lstGenericModules.SelectedItem as ModuleListItem;
                if (selected == null)
                {
                    _activeGenericModuleId = null;
                    _btnGenericRemove.Enabled = false;
                    _blendedGroupVisible = false;
                    _stroke5NumpadVisible = false;
                    _genCharSetVisible = false;
                    _genMaxLenVisible = false;
                    _genCommitAtMaxVisible = false;
                    _genWildcardCheckVisible = false;
                    _genWildcardGroupVisible = false;
                    if (_grpBlended != null) _grpBlended.Visible = false;
                    if (_grpGenStroke5Numpad != null) { _grpGenStroke5Numpad.Visible = false; _grpGenStroke5Numpad.Enabled = false; }
                    if (_grpGenBasic != null) _grpGenBasic.Visible = false;
                    if (_grpGenTyping != null) _grpGenTyping.Visible = false;
                    if (_grpGenWildcard != null) _grpGenWildcard.Visible = false;
                    _lblGenericTitle.Text = T("尚未選擇輸入法或碼表", "尚未选择输入法或码表", "No table selected");
                    _lblGenericSubtitle.Text = T(
                        "從左側列表選擇輸入法，或點擊「匯入 .cin...」安裝自訂表格。",
                        "从左侧列表选择输入法，或点击“导入 .cin...”安装自定义码表。",
                        "Select an input method on the left, or click \"Import .cin...\" to add a custom table.");
                    return;
                }

                _activeGenericModuleId = selected.Id;
                TableModuleKind kind = GetTableModuleKind(selected.Id);
                bool isBlended = (kind == TableModuleKind.BlendedMixed);
                bool isStroke5 = (kind == TableModuleKind.Stroke5);
                bool isCangjie = (kind == TableModuleKind.Cangjie);
                bool isQuick = (kind == TableModuleKind.Quick);
                bool isCantoCin = (kind == TableModuleKind.CantoneseCin);
                bool isCustomCin = (kind == TableModuleKind.CustomCin);

                _blendedGroupVisible = isBlended;
                _stroke5NumpadVisible = isStroke5;
                _genCharSetVisible = isCangjie || isQuick;
                _genMaxLenVisible = isCustomCin;
                _genCommitAtMaxVisible = isCangjie || isStroke5 || isCustomCin;
                _genWildcardCheckVisible = isCangjie;
                _genWildcardGroupVisible = isCustomCin;

                _lblGenericTitle.Text = selected.DisplayName;

                if (isBlended)
                {
                    _btnGenericRemove.Enabled = false;
                    _lblGenericSubtitle.Text = T(
                        "單一輸入模式同時支援倉頡（三代／五代雙碼）、廣東話拼音及英文單字直出，無需手動切換中英文或碼表。",
                        "单一输入模式同时支持仓颉（三代／五代双码）、广东话拼音及英文单词直出，无需手动切换中英文或码表。",
                        "Single input mode blending Cangjie (CJ3 + CJ5 dual-code), Cantonese, and English translation without switching modes.");
                    if (_grpBlended != null) _grpBlended.Visible = true;
                    if (_grpGenStroke5Numpad != null) { _grpGenStroke5Numpad.Visible = false; _grpGenStroke5Numpad.Enabled = false; }
                    if (_grpGenBasic != null) _grpGenBasic.Visible = false;
                    if (_grpGenTyping != null) _grpGenTyping.Visible = false;
                    if (_grpGenWildcard != null) _grpGenWildcard.Visible = false;

                    if (_blendedMixedDoc != null)
                    {
                        string blendedGen = string.Equals(_blendedMixedDoc.GetString("CangjieGeneration", "3").Trim(), "5", StringComparison.Ordinal) ? "5" : "3";
                        SelectComboByKey(_cmbBlendedCjGen, blendedGen);
                        bool blendedSpaceSends = _blendedMixedDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
                        SelectComboByKey(_cmbBlendedSpaceMode, blendedSpaceSends ? "SendCandidate" : "NextPage");
                    }
                    RefreshBlendedGlobalStatusLabel();
                    return;
                }

                if (_grpBlended != null) _grpBlended.Visible = false;
                if (_grpGenStroke5Numpad != null)
                {
                    _grpGenStroke5Numpad.Visible = isStroke5;
                    _grpGenStroke5Numpad.Enabled = isStroke5;
                }
                if (_lblGenCharSet != null) _lblGenCharSet.Visible = _genCharSetVisible;
                if (_cmbGenCharSet != null) _cmbGenCharSet.Visible = _genCharSetVisible;
                if (_lblGenMaxLen != null) _lblGenMaxLen.Visible = _genMaxLenVisible;
                if (_numGenMaxLen != null) _numGenMaxLen.Visible = _genMaxLenVisible;
                if (_grpGenBasic != null)
                {
                    _grpGenBasic.Visible = true;
                    _grpGenBasic.Enabled = true;
                    _grpGenBasic.Text = _genCharSetVisible
                        ? T("碼表與字元集", "码表与字符集", "Table && Character Set")
                        : (_genMaxLenVisible
                            ? T("碼表設定", "码表设置", "Table Options")
                            : T("空白鍵與標點符號", "空格键与标点符号", "Space Key && Punctuation"));
                    if (_grpGenBasic.Controls.Count > 0)
                    {
                        _grpGenBasic.Controls[0].PerformLayout();
                    }
                    _grpGenBasic.PerformLayout();
                }
                if (_grpGenTyping != null) { _grpGenTyping.Visible = true; _grpGenTyping.Enabled = true; }
                if (_chkGenCommitAtMax != null)
                {
                    _chkGenCommitAtMax.Visible = _genCommitAtMaxVisible;
                    _chkGenCommitAtMax.Text = isCangjie
                        ? T("打滿 5 碼自動送出唯一候選字", "打满 5 码自动送出唯一候选字", "Auto-commit when 5th radical is entered")
                        : T("打到最大碼長時自動送出", "打到最大码长时自动送出", "Auto-commit at maximum code length");
                }
                if (_chkGenWildcard != null) _chkGenWildcard.Visible = _genWildcardCheckVisible;
                if (_grpGenWildcard != null) { _grpGenWildcard.Visible = _genWildcardGroupVisible; _grpGenWildcard.Enabled = _genWildcardGroupVisible; }

                CinTableInfo info = null;
                List<CinTableInfo> allGeneric = GetAllConfigurableGenericModules();
                for (int i = 0; i < allGeneric.Count; ++i)
                {
                    if (string.Equals(allGeneric[i].ModuleId, selected.Id, StringComparison.Ordinal))
                    {
                        info = allGeneric[i];
                        break;
                    }
                }
                bool isBuiltIn = (info != null && info.IsBuiltIn) || CinHelper.IsBuiltInGenericModule(selected.Id);
                bool hasUserFile = CinHelper.HasUserInstalledCinFile(_userDir, selected.Id);
                _btnGenericRemove.Enabled = hasUserFile;

                if (isBuiltIn && hasUserFile)
                {
                    _lblGenericSubtitle.Text = T(
                        "使用者自訂覆寫表格（點擊「移除」可還原為內建表格）",
                        "用户自定义覆盖码表（点击“移除”可还原为内置码表）",
                        "User .cin override active (click Remove to restore built-in table)");
                }
                else if (isBuiltIn)
                {
                    if (string.Equals(selected.Id, "Generic-Relaxhk-cin", StringComparison.OrdinalIgnoreCase))
                    {
                        _lblGenericSubtitle.Text = T(
                            "Keith Li 基於耶魯個人修訂的 .cin 碼表，提供寬鬆拼法容錯，接受多種常見廣東話懶音變體。",
                            "Keith Li 基于耶鲁个人修订的 .cin 码表，提供宽松拼法容错，接受多种常见广东话懒音变体。",
                            "Keith Li's personal Yale-derived Cantonese .cin table with relaxed spelling tolerance accepting common lazy-sound (懶音) variants.");
                    }
                    else if (string.Equals(selected.Id, "Generic-NewYale-cin", StringComparison.OrdinalIgnoreCase))
                    {
                        _lblGenericSubtitle.Text = T(
                            "跨習慣單字香港粵語 .cin 碼表，融合耶魯、劉錫祥、傳統香港人名／地名、教院、廣東拼音（粵拼排最後）並具懶音容錯。",
                            "跨习惯单字香港粤语 .cin 码表，融合耶鲁、刘锡祥、传统香港人名／地名、教院、广东拼音（粤拼排最后）并具懒音容错。",
                            "Multi-habit Hong Kong Cantonese single-character .cin table uniting Yale, Sidney Lau, traditional HK personal/place-name spellings, EduHK, Guangdong, and Jyutping (lowest priority) with lazy-sound tolerance.");
                    }
                    else if (isStroke5)
                    {
                        _lblGenericSubtitle.Text = T(
                            "內建香港五筆畫表格，支援標準 hspnz、粵語順手 wsadz，以及右側字母鍵 macOS jklui（預設）或六碼／T5 uiojkl 模式與數字小鍵盤單手模式。",
                            "内置香港五笔画码表，支持标准 hspnz、粤语顺手 wsadz，以及右侧字母键 macOS jklui（默认）或六码／T5 uiojkl 模式与数字小键盘单手模式。",
                            "Built-in Hong Kong 5-Stroke table supporting hspnz, Cantonese wsadz, right-hand macOS jklui (default) or G6/T5 uiojkl mode, plus G6 one-handed Numpad mode below.");
                    }
                    else if (isCangjie || isQuick)
                    {
                        _lblGenericSubtitle.Text = T(
                            "內建香港／經典字形碼表（可在「一般」分頁勾選啟用或停用）",
                            "内置香港／经典字形码表（可在“常规”分页勾选启用或停用）",
                            "Built-in shape-based table (enable or disable in the General tab)");
                    }
                    else
                    {
                        _lblGenericSubtitle.Text = T(
                            "內建輸入法表格（可在「一般」分頁勾選啟用或停用）",
                            "内置输入法码表（可在“常规”分页勾选启用或停用）",
                            "Built-in Input Method Table (enable or disable in General tab)");
                    }
                }
                else
                {
                    _lblGenericSubtitle.Text = info != null
                        ? info.FileName + " (" + info.EntryCount + T(" 筆字根定義", " 条码表定义", " entries") + ")"
                        : selected.Id;
                }

                PlistDocument doc;
                if (!_genericDocs.TryGetValue(selected.Id, out doc) || doc == null)
                {
                    doc = CinHelper.LoadOrCreateDefaultGenericPlist(_userDir, selected.Id, info);
                    _genericDocs[selected.Id] = doc;
                }

                int maxLen = doc.GetInt("MaximumRadicalLength", (info != null && info.MaxKeystroke.HasValue) ? info.MaxKeystroke.Value : 20);
                bool defaultAuto = (!isBuiltIn)
                    ? ((info != null && info.AutoCompose.HasValue) ? info.AutoCompose.Value : false)
                    : (isCantoCin || isStroke5);
                bool autoComp = doc.GetBool("ComposeWhileTyping", defaultAuto);
                bool clearErr = doc.GetBool("ClearReadingBufferAtCompositionError", !defaultAuto && (isCangjie || isQuick));
                if (autoComp && clearErr)
                {
                    clearErr = false;
                    doc.SetBool("ClearReadingBufferAtCompositionError", false);
                }

                if (_genCharSetVisible && _cmbGenCharSet != null)
                {
                    string defEnc = CinHelper.IsBuiltInCangjieOrQuickModule(selected.Id) ? "BIG5-HKSCS" : string.Empty;
                    SelectCharacterSetCombo(_cmbGenCharSet, doc.GetString("UseCharactersSupportedByEncoding", defEnc));
                }
                _numGenMaxLen.Value = Math.Max(_numGenMaxLen.Minimum, Math.Min(_numGenMaxLen.Maximum, maxLen));
                SelectPunctuationStyleCombo(_cmbGenPunctStyle, doc.GetString("UseOverrideTable", string.Empty));
                bool genSpaceSends = doc.GetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
                SelectComboByKey(_cmbGenSpaceMode, genSpaceSends ? "SendCandidate" : "NextPage");

                if (_rbGenComposeLive != null) _rbGenComposeLive.Checked = autoComp;
                if (_rbGenComposeManual != null) _rbGenComposeManual.Checked = !autoComp;
                _chkGenClearOnError.Checked = clearErr;
                UpdateGenericComposeDependentState();

                bool defaultDynFreq = !(isCangjie || string.Equals(selected.Id, "Generic-simplex-cin", StringComparison.OrdinalIgnoreCase));
                _chkGenDynamicFreq.Checked = doc.GetBool("UseDynamicFrequency", defaultDynFreq);
                _chkGenCommitAtMax.Checked = doc.GetBool("ShouldCommitAtMaximumRadicalLength", isQuick);
                string matchOne = doc.GetString("MatchOneChar", isCangjie ? "?" : string.Empty);
                string matchMore = doc.GetString("MatchZeroOrMoreChar", isCangjie ? "*" : string.Empty);
                if (_chkGenWildcard != null)
                {
                    _chkGenWildcard.Checked = !string.IsNullOrEmpty(matchOne) || !string.IsNullOrEmpty(matchMore);
                }
                _txtGenMatchOne.Text = matchOne;
                _txtGenMatchMore.Text = matchMore;
                if (_chkGenShiftUppercase != null)
                {
                    _chkGenShiftUppercase.Checked = doc.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
                }
                if (_chkGenStroke5Uiojkl != null)
                {
                    _chkGenStroke5Uiojkl.Checked = isStroke5 && doc.GetBool("UseUiojklStrokeKeys", false);
                }
                if (_chkGenStroke5Numpad != null)
                {
                    _chkGenStroke5Numpad.Checked = isStroke5 && doc.GetBool("UseNumpadStrokeKeys", false);
                }
            }
            finally
            {
                _loadingGenericPane = false;
            }
        }

        private void PopulateControls()
        {
            List<Control> localBatch = null;
            if (_activeLayoutBatch == null)
            {
                localBatch = new List<Control>();
                WinFormsDpiHelper.SuspendContainerTree(this, localBatch);
            }
            _suppressDirty = true;
            try
            {
            using (Graphics measureG = Graphics.FromHwnd(IntPtr.Zero))
            {
            PopulateModuleManagementList();
            SelectComboByKey(_cmbPrimaryIm, _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod));
            SelectComboByKey(_cmbInitialMode, _generalDoc.GetString("InitialInputMode", "Chinese"));
            bool capsToggleOn = _generalDoc.GetBool("EnablesCapsLockAsAlphanumericModeToggle", false);
            bool shiftToggleOn = !capsToggleOn && !_generalDoc.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", true);
            string alphaKey = capsToggleOn ? "CapsLock" : (shiftToggleOn ? "Shift" : "");
            SelectComboByKey(_cmbAlphaToggleKey, alphaKey);
            if (_chkShiftCommitRawAscii != null)
            {
                _chkShiftCommitRawAscii.Checked =
                    shiftToggleOn && _generalDoc.GetBool("CommitRawAsciiOnShiftToggle", false);
            }
            RefreshAlphaToggleDependentStates();
            if (_chkShiftSpaceFullWidth != null)
            {
                _chkShiftSpaceFullWidth.Checked = _generalDoc.GetBool("ToggleFullWidthWithShiftSpace", false);
            }
            _chkCtrlBackslash.Checked = _generalDoc.GetBool("ToggleInputMethodWithControlBackslash", true);

            var outFilters = _generalDoc.GetArray("ActivatedOutputFilters");
            _chkSimplified.Checked = outFilters.Contains("ChineseCharacterConvertor-TC2SC");
            SelectComboByKey(_cmbOneKeyTrigger, _generalDoc.GetString("OneKeyTriggerKey", ""));
            string simpKeyRaw = _generalDoc.GetString("ChineseConverterToggleKey", "").Trim().ToLowerInvariant();
            if (string.Equals(simpKeyRaw, "none", StringComparison.OrdinalIgnoreCase)) simpKeyRaw = string.Empty;
            SelectComboByKey(_cmbSimpToggleKey, simpKeyRaw);
            string repKeyRaw = _generalDoc.GetString("RepeatLastCommitTextKey", "").Trim().ToLowerInvariant();
            if (string.Equals(repKeyRaw, "none", StringComparison.OrdinalIgnoreCase)) repKeyRaw = string.Empty;
            SelectComboByKey(_cmbRepeatCommitKey, repKeyRaw);
            ShowHotkeyCollisionNotice(string.Empty, false);

            var aroundFilters = _generalDoc.GetArray("ActivatedAroundFilters");
            string activeRev = "";
            foreach (string af in aroundFilters)
            {
                if (af.StartsWith("ReverseLookup-", StringComparison.Ordinal))
                {
                    activeRev = af;
                    break;
                }
            }
            PopulateReverseLookupItems(activeRev, measureG);
            SelectComboByKey(_cmbUiLang, NormalizeUiLanguage(_generalDoc.GetString("UiLanguage", "zh-HK")));
            _chkAssociatedPhrase.Checked = aroundFilters.Contains("AssociatedPhrase");
            string assocMode = PlistStore.NormalizeAssociatedPhraseMode(_generalDoc.GetString("AssociatedPhraseMode", "Cantonese"));
            if (_cmbAssociatedPhraseMode != null)
            {
                SelectComboByKey(_cmbAssociatedPhraseMode, assocMode);
            }
            bool assocSpacePages = _generalDoc.GetBool("AssociatedPhraseSpacePages", false);
            if (_chkAssociatedPhraseSpacePages != null)
            {
                _chkAssociatedPhraseSpacePages.Checked = assocSpacePages;
            }
            PlistStore.LoadCustomAssociatedPhrasesState(
                _userDir,
                out _pendingCustomAssocText,
                out _pendingCustomAssocHeadCount,
                out _pendingCustomAssocTailCount,
                out _customAssocHasFileOnDisk);
            _customAssocDirty = false;
            RefreshAssociatedPhraseControlsState();

            bool enTrans = _generalDoc.GetBool("EnableEnglishTranslation", false);
            if (_chkEnableEnglishTranslation != null) _chkEnableEnglishTranslation.Checked = enTrans;
            PlistStore.LoadCustomEnglishTranslationState(
                _userDir,
                out _pendingCustomEnglishText,
                out _pendingCustomEnglishWordCount,
                out _pendingCustomEnglishCandCount,
                out _customEnglishHasFileOnDisk);
            _customEnglishDirty = false;
            RefreshCustomEnglishTranslationControlsState();
            if (_cmbBlendedCjGen != null && _blendedMixedDoc != null)
            {
                string blendedGen = string.Equals(_blendedMixedDoc.GetString("CangjieGeneration", "3").Trim(), "5", StringComparison.Ordinal) ? "5" : "3";
                SelectComboByKey(_cmbBlendedCjGen, blendedGen);
            }
            if (_cmbBlendedSpaceMode != null && _blendedMixedDoc != null)
            {
                bool blendedSpaceSends = _blendedMixedDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
                SelectComboByKey(_cmbBlendedSpaceMode, blendedSpaceSends ? "SendCandidate" : "NextPage");
            }
            _chkBopomofoCorrection.Checked = aroundFilters.Contains("BopomofoCorrection");
            _chkShowNotify.Checked = _generalDoc.GetBool("ShouldUseNotifyWindow", false);
            if (_cmbPhraseReadingMode != null)
            {
                string primaryForPhrases = _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod);
                string phraseModeKey = "Cantonese";
                if (string.Equals(primaryForPhrases, "HanyuPinyin", StringComparison.Ordinal))
                {
                    phraseModeKey = "Pinyin";
                }
                else if (string.Equals(primaryForPhrases, "SmartMandarin", StringComparison.Ordinal) ||
                         string.Equals(primaryForPhrases, "TraditionalMandarin", StringComparison.Ordinal))
                {
                    phraseModeKey = "Bopomofo";
                }
                SelectComboByKey(_cmbPhraseReadingMode, phraseModeKey);
            }

            // Cantonese
            SelectComboByKey(_cmbCantoScheme, _cantoneseDoc.GetString("RomanizationScheme", "NewYale"));
            _chkCantoFuzzy.Checked = _cantoneseDoc.GetBool("FuzzyLazySounds", PlistStore.DefaultSmartCantoneseFuzzyLazySounds);
            _chkCantoInitialAbbrev.Checked = _cantoneseDoc.GetBool("EnablePhonologicalAbbreviations", PlistStore.DefaultSmartCantonesePhonologicalAbbrev);
            _chkCantoMixedAbbrev.Checked = _cantoneseDoc.GetBool("EnableMixedPhonologicalAbbreviations", PlistStore.DefaultSmartCantoneseMixedAbbrev);
            string cantoSelKeys = _cantoneseDoc.GetString("CandidateSelectionKeys", "1234567890");
            if (!string.IsNullOrEmpty(cantoSelKeys) && _cmbCantoSelKeys.Items.IndexOf(cantoSelKeys) < 0)
            {
                _cmbCantoSelKeys.Items.Add(cantoSelKeys);
            }
            int cskIdx = _cmbCantoSelKeys.Items.IndexOf(cantoSelKeys);
            _cmbCantoSelKeys.SelectedIndex = cskIdx >= 0 ? cskIdx : 0;
            bool cantoSpaceSends = _cantoneseDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
            SelectComboByKey(_cmbCantoSpaceMode, cantoSpaceSends ? "SendCandidate" : "NextPage");
            int cantoBufSize = _cantoneseDoc.GetInt("ComposingTextBufferSize", 15);
            _numCantoBufferSize.Value = Math.Max(_numCantoBufferSize.Minimum, Math.Min(_numCantoBufferSize.Maximum, cantoBufSize));
            SelectPunctuationStyleCombo(_cmbCantoPunctStyle, _cantoneseDoc.GetString("UseOverrideTable", string.Empty));
            _chkCantoDynamicFreq.Checked = _cantoneseDoc.GetBool("UseDynamicFrequency", true);
            _chkCantoNumericTones.Checked = _cantoneseDoc.GetBool("AllowNumericToneInput", false);
            RefreshCantoneseToneHint();
            _chkCantoShowPronunciation.Checked = _cantoneseDoc.GetBool("ShowCantonesePronunciation", false);
            _chkCantoEscClears.Checked = _cantoneseDoc.GetBool("ClearComposingTextWithEsc", true);
            _chkCantoShiftUppercase.Checked = _cantoneseDoc.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", true);
            _chkCantoMoveCursor.Checked = _cantoneseDoc.GetBool(
                "MoveCursorAfterSelection",
                !_cantoneseDoc.GetBool("CandidateCursorAtEndOfTargetBlock", false));

            // Hanyu Pinyin
            string pySelKeys = _pinyinDoc.GetString("CandidateSelectionKeys", "123456789");
            if (!string.IsNullOrEmpty(pySelKeys) && _cmbPinyinSelKeys.Items.IndexOf(pySelKeys) < 0)
            {
                _cmbPinyinSelKeys.Items.Add(pySelKeys);
            }
            int pySkIdx = _cmbPinyinSelKeys.Items.IndexOf(pySelKeys);
            _cmbPinyinSelKeys.SelectedIndex = pySkIdx >= 0 ? pySkIdx : 0;
            if (_cmbPinyinSpaceMode != null)
            {
                bool pySpaceSends = _pinyinDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
                SelectComboByKey(_cmbPinyinSpaceMode, pySpaceSends ? "SendCandidate" : "NextPage");
            }
            SelectPunctuationStyleCombo(_cmbPinyinPunctStyle, _pinyinDoc.GetString("UseOverrideTable", string.Empty));
            _chkPinyinNumericTones.Checked = _pinyinDoc.GetBool("AllowNumericToneInput", false);
            _chkPinyinDynamicFreq.Checked = _pinyinDoc.GetBool("UseDynamicFrequency", true);
            _chkPinyinEscClears.Checked = _pinyinDoc.GetBool("ClearComposingTextWithEsc", true);
            _chkPinyinShiftUppercase.Checked = _pinyinDoc.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", true);

            // Phonetic (Smart Phonetic + independent Traditional Phonetic)
            SelectComboByKey(_cmbBpmfLayout, _smartDoc.GetString("KeyboardLayout", "Standard"));
            SelectComboByKey(_cmbTradBpmfLayout, _tradDoc.GetString("KeyboardLayout", "Standard"));
            string selKeys = _smartDoc.GetString("CandidateSelectionKeys", "123456789");
            if (!string.IsNullOrEmpty(selKeys) && _cmbSelKeys.Items.IndexOf(selKeys) < 0)
            {
                _cmbSelKeys.Items.Add(selKeys);
            }
            int skIdx = _cmbSelKeys.Items.IndexOf(selKeys);
            _cmbSelKeys.SelectedIndex = skIdx >= 0 ? skIdx : 0;
            string tradSelKeys = _tradDoc.GetString("CandidateSelectionKeys", "123456789");
            if (!string.IsNullOrEmpty(tradSelKeys) && _cmbTradSelKeys.Items.IndexOf(tradSelKeys) < 0)
            {
                _cmbTradSelKeys.Items.Add(tradSelKeys);
            }
            int tradSkIdx = _cmbTradSelKeys.Items.IndexOf(tradSelKeys);
            _cmbTradSelKeys.SelectedIndex = tradSkIdx >= 0 ? tradSkIdx : 0;
            int bufSize = _smartDoc.GetInt("ComposingTextBufferSize", 15);
            _numBufferSize.Value = Math.Max(_numBufferSize.Minimum, Math.Min(_numBufferSize.Maximum, bufSize));
            _chkSpaceShowsCand.Checked = _smartDoc.GetBool("ShowCandidateListWithSpace", false);
            _chkEscClears.Checked = _smartDoc.GetBool("ClearComposingTextWithEsc", true);
            _chkShiftUppercase.Checked = _smartDoc.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
            _chkMoveCursor.Checked = _smartDoc.GetBool(
                "MoveCursorAfterSelection",
                !_smartDoc.GetBool("CandidateCursorAtEndOfTargetBlock", false));
            string tradEnc = _tradDoc.GetString("UseCharactersSupportedByEncoding", string.Empty);
            _chkTradAllowNonBig5.Checked = !string.Equals(tradEnc, "BIG-5", StringComparison.OrdinalIgnoreCase);

            string primaryForPhonetic = _generalDoc.GetString("PrimaryInputMethod", PlistStore.DefaultPrimaryInputMethod);
            if (string.Equals(primaryForPhonetic, "SmartMandarin", StringComparison.Ordinal))
                SelectPhoneticSubView("SmartBpmf");
            else if (string.Equals(primaryForPhonetic, "TraditionalMandarin", StringComparison.Ordinal))
                SelectPhoneticSubView("TradBpmf");
            else
                SelectPhoneticSubView(_activePhoneticSubView);

            // Unified Tab 2: Mixed & Tables
            PopulateGenericTabList(_activeGenericModuleId);

            // Appearance
            SelectComboByKey(_cmbCandOrientation, _generalDoc.GetString("OneDimensionalCandidatePanelStyle", "vertical"));
            SelectComboByKey(_cmbTheme, _generalDoc.GetString("Win11ThemeMode", "Auto"));
            int fontSz = _generalDoc.GetInt("CandidateListFontSize", 14);
            _numFontSize.Value = Math.Max(_numFontSize.Minimum, Math.Min(_numFontSize.Maximum, fontSz));
            string rawHighlightColor = _generalDoc.GetString("HighlightColor", "");
            string rawCandBgColor = _generalDoc.Strings.ContainsKey("CandidateWindowBackgroundColor")
                ? _generalDoc.GetString("CandidateWindowBackgroundColor", "")
                : _generalDoc.GetString("BackgroundColor", "");
            string rawCandTextColor = _generalDoc.Strings.ContainsKey("CandidateWindowTextColor")
                ? _generalDoc.GetString("CandidateWindowTextColor", "")
                : _generalDoc.GetString("TextColor", "");
            SelectCandidateColorCombo(_cmbHighlightColor, _swatchHighlightColor, rawHighlightColor, v => _prevHighlightColorKey = v);
            SelectCandidateColorCombo(_cmbCandBgColor, _swatchCandBgColor, rawCandBgColor, v => _prevCandBgColorKey = v);
            SelectCandidateColorCombo(_cmbCandTextColor, _swatchCandTextColor, rawCandTextColor, v => _prevCandTextColorKey = v);
            bool defaultFloatBar = _generalDoc.Strings.ContainsKey("ShouldShowFloatingBar")
                ? _generalDoc.GetBool("ShouldShowFloatingBar", true)
                : !_generalDoc.GetBool("ShouldUseSystemTray", false);
            _chkShowFloatingBar.Checked = defaultFloatBar;
            _chkTransparentBar.Checked = _generalDoc.GetBool("ShouldUseTransparentStatusBar", false);
            RefreshFloatingBarDependentState();
            _chkFloatingInputBuffer.Checked = _generalDoc.GetBool("ShouldUseFloatingInputBuffer", false);
            _chkKeyboardFollowCursor.Checked = _generalDoc.GetBool("KeyboardFormShouldFollowCursor", true);
            _chkPlayErrorSound.Checked = _generalDoc.GetBool("ShouldPlaySoundOnTypingError", true);
            if (_previewPanel != null) _previewPanel.Invalidate();

            // Symbols & Snippets (deferred until Snippets tab or snippet helper is accessed)
            if (_builtInSnippetsLoaded)
            {
                LoadBuiltInCannedCategories();
                PopulateSnippetsList(null);
            }
            FitAllComboBoxes(measureG);
            }
            }
            finally
            {
                _suppressDirty = false;
                if (localBatch != null)
                {
                    WinFormsDpiHelper.ResumeSuspendedContainers(localBatch, false);
                    PerformLayout();
                    if (_activePage != null && !_activePage.IsDisposed) _activePage.PerformLayout();
                    if (ReferenceEquals(_activePage, _tabPhrases) && _phraseGrid != null && !_phraseGrid.IsDisposed)
                    {
                        _phraseGrid.PerformLayout();
                    }
                }
            }
        }

        public void SaveSettings()
        {
            SaveSettings(true);
        }

        private void SaveSettings(bool allowLiveLanguageRebuild)
        {
            if (_activePage == _tabMixedAndTables)
            {
                CommitActiveGenericControlsToDoc();
            }

            // Collect suppressed modules from General -> Module Management checklist.
            var suppressed = new List<string>();
            string firstEnabledId = null;
            for (int i = 0; i < _chkModules.Items.Count; ++i)
            {
                var item = _chkModules.Items[i] as ModuleListItem;
                if (item == null) continue;
                if (_chkModules.GetItemChecked(i))
                {
                    if (firstEnabledId == null) firstEnabledId = item.Id;
                }
                else
                {
                    suppressed.Add(item.Id);
                }
            }
            if (firstEnabledId == null)
            {
                firstEnabledId = PlistStore.DefaultPrimaryInputMethod;
                suppressed.RemoveAll(x => string.Equals(x, firstEnabledId, StringComparison.OrdinalIgnoreCase));
            }
            _generalDoc.SetArray("ModulesSuppressedFromUI", suppressed);

            string chosenPrimary = SelectedComboKey(_cmbPrimaryIm, firstEnabledId);
            if (suppressed.Exists(x => string.Equals(x, chosenPrimary, StringComparison.OrdinalIgnoreCase)))
            {
                chosenPrimary = firstEnabledId;
            }
            string newLang = NormalizeUiLanguage(SelectedComboKey(_cmbUiLang, _lang));
            string alphaToggleKey = _cmbAlphaToggleKey != null ? SelectedComboKey(_cmbAlphaToggleKey, "") : "";
            bool shiftToggleOn = string.Equals(alphaToggleKey, "Shift", StringComparison.Ordinal);
            bool capsToggleOn = string.Equals(alphaToggleKey, "CapsLock", StringComparison.Ordinal);

            _generalDoc.SetString("PrimaryInputMethod", chosenPrimary);
            _generalDoc.SetString("InitialInputMode", SelectedComboKey(_cmbInitialMode, "Chinese"));
            _generalDoc.SetBool("IgnoreShiftAsAlphanumericModeToggleKey", !shiftToggleOn);
            _generalDoc.SetBool(
                "CommitRawAsciiOnShiftToggle",
                shiftToggleOn && _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked);
            _generalDoc.SetBool("EnablesCapsLockAsAlphanumericModeToggle", capsToggleOn);
            _generalDoc.SetBool(
                "ToggleFullWidthWithShiftSpace",
                _chkShiftSpaceFullWidth != null && _chkShiftSpaceFullWidth.Checked);
            _generalDoc.SetBool("ToggleInputMethodWithControlBackslash", _chkCtrlBackslash.Checked);
            _generalDoc.SetString("OneKeyTriggerKey", SelectedComboKey(_cmbOneKeyTrigger, ""));
            _generalDoc.SetString("ChineseConverterToggleKey", SelectedComboKey(_cmbSimpToggleKey, ""));
            _generalDoc.SetString("RepeatLastCommitTextKey", SelectedComboKey(_cmbRepeatCommitKey, ""));
            _generalDoc.SetString("UiLanguage", newLang);
            _generalDoc.SetString("OneDimensionalCandidatePanelStyle", SelectedComboKey(_cmbCandOrientation, "vertical"));
            _generalDoc.SetString("Win11ThemeMode", SelectedComboKey(_cmbTheme, "Auto"));
            _generalDoc.SetString("CandidateListFontSize", ((int)_numFontSize.Value).ToString());
            _generalDoc.SetString("HighlightColor", EffectiveCandidateColorKey(_cmbHighlightColor));
            _generalDoc.SetString("CandidateWindowBackgroundColor", EffectiveCandidateColorKey(_cmbCandBgColor));
            _generalDoc.SetString("CandidateWindowTextColor", EffectiveCandidateColorKey(_cmbCandTextColor));
            _generalDoc.Strings.Remove("BackgroundColor");
            _generalDoc.Strings.Remove("TextColor");
            _generalDoc.SetBool("ShouldShowFloatingBar", _chkShowFloatingBar.Checked);
            _generalDoc.SetBool("ShouldUseTransparentStatusBar", _chkTransparentBar.Checked);
            _generalDoc.SetBool("ShouldUseFloatingInputBuffer", _chkFloatingInputBuffer.Checked);
            _generalDoc.SetBool("KeyboardFormShouldFollowCursor", _chkKeyboardFollowCursor.Checked);
            _generalDoc.SetBool("ShouldUseNotifyWindow", _chkShowNotify.Checked);
            _generalDoc.SetBool("ShouldPlaySoundOnTypingError", _chkPlayErrorSound.Checked);

            var outFilters = _generalDoc.GetArray("ActivatedOutputFilters");
            outFilters.RemoveAll(x => x == "ChineseCharacterConvertor-TC2SC");
            if (_chkSimplified.Checked) outFilters.Add("ChineseCharacterConvertor-TC2SC");
            _generalDoc.SetArray("ActivatedOutputFilters", outFilters);

            var aroundFilters = _generalDoc.GetArray("ActivatedAroundFilters");
            aroundFilters.RemoveAll(x => x == "AssociatedPhrase" || x == "BopomofoCorrection" || x.StartsWith("ReverseLookup-", StringComparison.Ordinal));
            if (_chkAssociatedPhrase.Checked) aroundFilters.Add("AssociatedPhrase");
            if (_chkBopomofoCorrection.Checked) aroundFilters.Add("BopomofoCorrection");
            string rev = SelectedComboKey(_cmbReverseLookup, "");
            if (!string.IsNullOrEmpty(rev)) aroundFilters.Add(rev);
            _generalDoc.SetArray("ActivatedAroundFilters", aroundFilters);
            _generalDoc.SetString(
                "AssociatedPhraseMode",
                PlistStore.NormalizeAssociatedPhraseMode(SelectedComboKey(_cmbAssociatedPhraseMode, "Cantonese")));
            if (_chkAssociatedPhraseSpacePages != null)
            {
                _generalDoc.SetBool("AssociatedPhraseSpacePages", _chkAssociatedPhraseSpacePages.Checked);
            }
            if (_chkEnableEnglishTranslation != null)
            {
                _generalDoc.SetBool("EnableEnglishTranslation", _chkEnableEnglishTranslation.Checked);
            }
            if (_blendedMixedDoc != null)
            {
                if (_cmbBlendedCjGen != null)
                {
                    string blendedGen = string.Equals(SelectedComboKey(_cmbBlendedCjGen, "3"), "5", StringComparison.Ordinal) ? "5" : "3";
                    _blendedMixedDoc.SetString("CangjieGeneration", blendedGen);
                }
                if (_cmbBlendedSpaceMode != null)
                {
                    string defaultSpaceKey = PlistStore.DefaultUseSpaceAsFirstCandidate ? "SendCandidate" : "NextPage";
                    _blendedMixedDoc.SetBool("UseSpaceAsFirstCandidateSelectionKey",
                        string.Equals(SelectedComboKey(_cmbBlendedSpaceMode, defaultSpaceKey), "SendCandidate", StringComparison.Ordinal));
                }
            }

            string cantoSel = _cmbCantoSelKeys.SelectedItem != null ? _cmbCantoSelKeys.SelectedItem.ToString() : "1234567890";
            _cantoneseDoc.SetString("RomanizationScheme", SelectedComboKey(_cmbCantoScheme, "NewYale"));
            _cantoneseDoc.SetBool("FuzzyLazySounds", _chkCantoFuzzy.Checked);
            _cantoneseDoc.SetBool("EnablePhonologicalAbbreviations", _chkCantoInitialAbbrev.Checked);
            _cantoneseDoc.SetBool("EnableMixedPhonologicalAbbreviations", _chkCantoMixedAbbrev.Checked);
            _cantoneseDoc.Strings.Remove("EnableInitialAbbreviations");
            _cantoneseDoc.SetString("CandidateSelectionKeys", cantoSel);
            _cantoneseDoc.SetBool("UseSpaceAsFirstCandidateSelectionKey",
                string.Equals(SelectedComboKey(_cmbCantoSpaceMode, PlistStore.DefaultUseSpaceAsFirstCandidate ? "SendCandidate" : "NextPage"), "SendCandidate", StringComparison.Ordinal));
            _cantoneseDoc.SetString("ComposingTextBufferSize", ((int)_numCantoBufferSize.Value).ToString());
            _cantoneseDoc.SetString("UseOverrideTable", EffectivePunctuationStyleKey(_cmbCantoPunctStyle));
            _cantoneseDoc.SetBool("UseDynamicFrequency", _chkCantoDynamicFreq.Checked);
            _cantoneseDoc.SetBool("AllowNumericToneInput", _chkCantoNumericTones.Checked);
            _cantoneseDoc.SetBool("ShowCantonesePronunciation", _chkCantoShowPronunciation.Checked);
            _cantoneseDoc.SetBool("ClearComposingTextWithEsc", _chkCantoEscClears.Checked);
            _cantoneseDoc.SetBool("ShiftKeyAlwaysCommitUppercaseCharacters", _chkCantoShiftUppercase.Checked);
            _cantoneseDoc.SetBool("MoveCursorAfterSelection", _chkCantoMoveCursor.Checked);

            string pySelKeys = _cmbPinyinSelKeys.SelectedItem != null ? _cmbPinyinSelKeys.SelectedItem.ToString() : "123456789";
            _pinyinDoc.SetString("CandidateSelectionKeys", pySelKeys);
            if (_cmbPinyinSpaceMode != null)
            {
                _pinyinDoc.SetBool("UseSpaceAsFirstCandidateSelectionKey",
                    string.Equals(SelectedComboKey(_cmbPinyinSpaceMode, PlistStore.DefaultUseSpaceAsFirstCandidate ? "SendCandidate" : "NextPage"), "SendCandidate", StringComparison.Ordinal));
            }
            _pinyinDoc.SetString("UseOverrideTable", EffectivePunctuationStyleKey(_cmbPinyinPunctStyle));
            _pinyinDoc.SetBool("AllowNumericToneInput", _chkPinyinNumericTones.Checked);
            _pinyinDoc.SetBool("UseDynamicFrequency", _chkPinyinDynamicFreq.Checked);
            _pinyinDoc.SetBool("ClearComposingTextWithEsc", _chkPinyinEscClears.Checked);
            _pinyinDoc.SetBool("ShiftKeyAlwaysCommitUppercaseCharacters", _chkPinyinShiftUppercase.Checked);

            string layout = SelectedComboKey(_cmbBpmfLayout, "Standard");
            string tradLayout = SelectedComboKey(_cmbTradBpmfLayout, "Standard");
            string selKeys = _cmbSelKeys.SelectedItem != null ? _cmbSelKeys.SelectedItem.ToString() : "123456789";
            string tradSelKeys = (_cmbTradSelKeys != null && _cmbTradSelKeys.SelectedItem != null)
                ? _cmbTradSelKeys.SelectedItem.ToString()
                : "123456789";
            _smartDoc.SetString("KeyboardLayout", layout);
            _smartDoc.SetString("CandidateSelectionKeys", selKeys);
            _smartDoc.SetString("ComposingTextBufferSize", ((int)_numBufferSize.Value).ToString());
            _smartDoc.SetBool("ShowCandidateListWithSpace", _chkSpaceShowsCand.Checked);
            _smartDoc.SetBool("ClearComposingTextWithEsc", _chkEscClears.Checked);
            _smartDoc.SetBool("ShiftKeyAlwaysCommitUppercaseCharacters", _chkShiftUppercase.Checked);
            _smartDoc.SetBool("MoveCursorAfterSelection", _chkMoveCursor.Checked);

            _tradDoc.SetString("KeyboardLayout", tradLayout);
            _tradDoc.SetString("CandidateSelectionKeys", tradSelKeys);
            _tradDoc.SetString("UseCharactersSupportedByEncoding", _chkTradAllowNonBig5.Checked ? string.Empty : "BIG-5");

            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir), _generalDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "SmartCantonese"), _cantoneseDoc);
            if (_blendedMixedDoc != null)
            {
                PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "BlendedMixed"), _blendedMixedDoc);
            }
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "HanyuPinyin"), _pinyinDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "SmartMandarin"), _smartDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "TraditionalMandarin"), _tradDoc);

            foreach (KeyValuePair<string, PlistDocument> kv in _genericDocs)
            {
                if (!string.IsNullOrEmpty(kv.Key) && kv.Value != null)
                {
                    PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, kv.Key), kv.Value);
                }
            }

            if (_userCannedDirty || File.Exists(PlistStore.PathForUserCannedMessages(_userDir)))
            {
                PlistStore.SaveUserCannedCategoriesAtomic(_userDir, _userCannedCategories);
                _userCannedDirty = false;
            }

            if (_customAssocDirty)
            {
                PlistStore.SaveCustomAssociatedPhrasesAtomic(_userDir, _pendingCustomAssocText);
                _customAssocHasFileOnDisk = !string.IsNullOrWhiteSpace(_pendingCustomAssocText);
                _customAssocDirty = false;
            }

            if (_customEnglishDirty)
            {
                PlistStore.SaveCustomEnglishTranslationAtomic(_userDir, _pendingCustomEnglishText);
                _customEnglishHasFileOnDisk = !string.IsNullOrWhiteSpace(_pendingCustomEnglishText);
                _customEnglishDirty = false;
            }

            PlistStore.SignalConfigReload(_userDir);
            ClearDirty();

            bool languageChanged = !string.Equals(newLang, _lang, StringComparison.Ordinal);
            if (allowLiveLanguageRebuild && languageChanged)
            {
                if (IsHandleCreated && Visible)
                {
                    BeginInvoke((Action)(() =>
                    {
                        if (!IsDisposed && !Disposing)
                        {
                            RebuildUiForLanguageChange(newLang);
                            ShowApplyFeedbackPulse();
                        }
                    }));
                }
                else
                {
                    RebuildUiForLanguageChange(newLang);
                }
            }
            else if (allowLiveLanguageRebuild && Visible && !_testDpiScale.HasValue && !WinFormsDpiHelper.IsOffScreenLayoutTestActive)
            {
                ShowApplyFeedbackPulse();
            }
        }

        private void ConfirmAndRestoreDefaults()
        {
            DialogResult choice = MessageBox.Show(
                this,
                T(
                    "確定要將所有輸入法設定、快捷鍵與外觀還原為原廠預設值嗎？\n\n您的介面語言、個人詞庫、常用文字、自訂聯想詞／英譯表與已匯入的 .cin 表格都會完整保留。\n還原後可按「套用」／「確定」生效，或按「取消」放棄。",
                    "确定要将所有输入法设置、快捷键与外观还原为出厂默认值吗？\n\n您的界面语言、个人词库、常用文字、自定义联想词／英译表与已导入的 .cin 码表都会完整保留。\n还原后可按“应用”／“确定”生效，或按“取消”放弃。",
                    "Reset all input method settings, shortcuts, and appearance back to factory defaults?\n\nYour interface language, personal phrases, snippets, custom tables, and imported .cin files will be preserved.\nClick Apply or OK to save, or Cancel to discard."),
                T("還原預設值", "还原默认值", "Restore Defaults"),
                MessageBoxButtons.YesNo,
                MessageBoxIcon.Question);
            if (choice != DialogResult.Yes)
            {
                return;
            }
            ResetSettingsToDefaultsInMemory();
        }

        internal void ResetSettingsToDefaultsInMemory()
        {
            string keepLang = NormalizeUiLanguage(SelectedComboKey(_cmbUiLang, _lang));
            // Preserve any unsaved custom table staging alongside disk files (non-destructive reset).
            string savedAssocText = _pendingCustomAssocText;
            int savedAssocHeads = _pendingCustomAssocHeadCount;
            int savedAssocTails = _pendingCustomAssocTailCount;
            bool savedAssocDisk = _customAssocHasFileOnDisk;
            bool savedAssocDirty = _customAssocDirty;
            string savedEnText = _pendingCustomEnglishText;
            int savedEnWords = _pendingCustomEnglishWordCount;
            int savedEnCands = _pendingCustomEnglishCandCount;
            bool savedEnDisk = _customEnglishHasFileOnDisk;
            bool savedEnDirty = _customEnglishDirty;

            _generalDoc = new PlistDocument();
            _generalDoc.SetString("UiLanguage", keepLang);
            _cantoneseDoc = new PlistDocument();
            _blendedMixedDoc = new PlistDocument();
            _pinyinDoc = new PlistDocument();
            _smartDoc = new PlistDocument();
            _tradDoc = new PlistDocument();

            _genericDocs.Clear();
            List<CinTableInfo> allGeneric = GetAllConfigurableGenericModules();
            for (int i = 0; i < allGeneric.Count; ++i)
            {
                CinTableInfo info = allGeneric[i];
                _genericDocs[info.ModuleId] = CinHelper.CreateDefaultGenericPlist(_userDir, info.ModuleId, info);
            }

            PopulateControls();

            if (savedAssocDirty)
            {
                _pendingCustomAssocText = savedAssocText;
                _pendingCustomAssocHeadCount = savedAssocHeads;
                _pendingCustomAssocTailCount = savedAssocTails;
                _customAssocHasFileOnDisk = savedAssocDisk;
                _customAssocDirty = true;
                RefreshAssociatedPhraseControlsState();
            }
            if (savedEnDirty)
            {
                _pendingCustomEnglishText = savedEnText;
                _pendingCustomEnglishWordCount = savedEnWords;
                _pendingCustomEnglishCandCount = savedEnCands;
                _customEnglishHasFileOnDisk = savedEnDisk;
                _customEnglishDirty = true;
                RefreshCustomEnglishTranslationControlsState();
            }
            MarkDirty();
        }

        private void RebuildUiForLanguageChange(string newLang)
        {
            if (string.Equals(newLang, _lang, StringComparison.Ordinal)) return;
            int activeIndex = _pages.IndexOf(_activePage);
            if (activeIndex < 0) activeIndex = 0;
            string savedFilter = _txtPhraseFilter != null ? _txtPhraseFilter.Text : string.Empty;
            string savedGenericId = _activeGenericModuleId;
            string savedPhoneticView = _activePhoneticSubView;
            string savedSandboxText = _txtLiveSandbox != null ? _txtLiveSandbox.Text : string.Empty;
            string savedNewPhrase = _txtNewPhrase != null ? _txtNewPhrase.Text : string.Empty;
            string savedNewReading = _txtNewReading != null ? _txtNewReading.Text : string.Empty;
            string savedReadingMode = _cmbPhraseReadingMode != null ? SelectedComboKey(_cmbPhraseReadingMode, "Cantonese") : "Cantonese";
            bool savedUserEditedReading = _userEditedReading && (!string.IsNullOrWhiteSpace(savedNewPhrase) || !string.IsNullOrWhiteSpace(savedNewReading));
            string savedNewSnipCat = _txtNewSnippetCategory != null ? _txtNewSnippetCategory.Text : string.Empty;
            string savedNewSnipItem = _txtNewSnippetItem != null ? _txtNewSnippetItem.Text : string.Empty;
            UpdateCheckResult savedPendingUpdate = (_pendingUpdate != null && _pendingUpdate.Status == UpdateCheckStatus.UpdateAvailable)
                ? _pendingUpdate
                : null;
            AbortAndDetachUpdateOperation();
            if (_applyFeedbackTimer != null)
            {
                _applyFeedbackTimer.Stop();
                _applyFeedbackTimer.Dispose();
                _applyFeedbackTimer = null;
            }

            List<Control> prevBatch = _activeLayoutBatch;
            _activeLayoutBatch = new List<Control>();
            SuspendBox(this);
            try
            {
                AcceptButton = null;
                CancelButton = null;
                var oldControls = new List<Control>();
                foreach (Control c in Controls) oldControls.Add(c);
                Controls.Clear();
                for (int i = 0; i < oldControls.Count; ++i)
                {
                    oldControls[i].Dispose();
                }

                for (int i = 0; i < _toolbarIcons.Count; ++i)
                {
                    if (_toolbarIcons[i] != null) _toolbarIcons[i].Dispose();
                }
                _toolbarIcons.Clear();
                _toolbarIconIds.Clear();
                _toolbarButtons.Clear();
                _pages.Clear();
                _activePage = null;
                if (_aboutEmblem != null)
                {
                    _aboutEmblem.Dispose();
                    _aboutEmblem = null;
                }
                _picAboutEmblem = null;
                _grpUpdate = null;
                _lblUpdateStatus = null;
                _prgUpdate = null;
                _btnCheckUpdate = null;
                _btnInstallUpdate = null;
                _btnReleaseNotes = null;

                List<Font> retiredFonts = _fonts.DetachAll();
                ResetFont();
                WinFormsDpiHelper.DisposeFontList(retiredFonts);
                _lang = newLang;
                _activePhoneticSubView = savedPhoneticView;
                _phraseGridLoaded = false;
                _builtInSnippetsLoaded = false;
                _snippetsListPopulated = false;
                _builtInCannedCategories.Clear();
                _activeGenericModuleId = null;
                InitializeUi(true);
                PopulateControls();
                SelectPhoneticSubView(savedPhoneticView);
                WireDirtyHandlers();
                ClearDirty();
                if (_txtLiveSandbox != null && !string.IsNullOrEmpty(savedSandboxText))
                {
                    _txtLiveSandbox.Text = savedSandboxText;
                }
                if (_txtPhraseFilter != null && !string.IsNullOrEmpty(savedFilter))
                {
                    _txtPhraseFilter.Text = savedFilter;
                }
                _autoFillingReading = true;
                try
                {
                    if (_cmbPhraseReadingMode != null) SelectComboByKey(_cmbPhraseReadingMode, savedReadingMode);
                    _userEditedReading = savedUserEditedReading;
                    if (_txtNewPhrase != null) _txtNewPhrase.Text = savedNewPhrase;
                    if (_txtNewReading != null) _txtNewReading.Text = savedNewReading;
                }
                finally
                {
                    _autoFillingReading = false;
                }
                if (_txtNewSnippetCategory != null) _txtNewSnippetCategory.Text = savedNewSnipCat;
                if (_txtNewSnippetItem != null) _txtNewSnippetItem.Text = savedNewSnipItem;
                if (!string.IsNullOrEmpty(savedGenericId))
                {
                    PopulateGenericTabList(savedGenericId);
                }
                if (savedPendingUpdate != null)
                {
                    ApplyUpdateAvailableUi(savedPendingUpdate);
                }
                SelectPage(_pages[activeIndex < _pages.Count ? activeIndex : 0]);
            }
            finally
            {
                WinFormsDpiHelper.ResumeSuspendedContainers(_activeLayoutBatch, false);
                _activeLayoutBatch = prevBatch;
            }
            PerformLayout();
            if (_activePage != null && !_activePage.IsDisposed)
            {
                _activePage.PerformLayout();
            }
            if (ReferenceEquals(_activePage, _tabPhrases) && _phraseGrid != null && !_phraseGrid.IsDisposed)
            {
                _phraseGrid.PerformLayout();
            }
        }

        private void RefreshAfterCinInventoryChanged(string focusGenericModuleId, IEnumerable<string> newlyImportedIds = null)
        {
            CommitActiveGenericControlsToDoc();
            string curRev = SelectedComboKey(_cmbReverseLookup, string.Empty);
            string unsavedPrimary = SelectedComboKey(_cmbPrimaryIm, string.Empty);

            // Preserve unsaved General -> Module Management checkbox edits made in this dialog session.
            var unsavedSuppressed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < _chkModules.Items.Count; ++i)
            {
                var item = _chkModules.Items[i] as ModuleListItem;
                if (item != null && !_chkModules.GetItemChecked(i))
                {
                    unsavedSuppressed.Add(item.Id);
                }
            }

            _generalDoc = PlistStore.Load(PlistStore.PathForModule(_userDir));
            _installedGenericCins = CinHelper.DiscoverInstalledGenericCins(_userDir);

            // Preserve in-memory edits for built-in + still-installed tables and add defaults for newly imported tables.
            var activeIds = new HashSet<string>(StringComparer.Ordinal);
            List<CinTableInfo> allGeneric = GetAllConfigurableGenericModules();
            for (int i = 0; i < allGeneric.Count; ++i)
            {
                string id = allGeneric[i].ModuleId;
                activeIds.Add(id);
                if (!_genericDocs.ContainsKey(id))
                {
                    _genericDocs[id] = CinHelper.LoadOrCreateDefaultGenericPlist(_userDir, id);
                }
            }
            var staleKeys = new List<string>();
            foreach (string k in _genericDocs.Keys)
            {
                if (!activeIds.Contains(k)) staleKeys.Add(k);
            }
            for (int i = 0; i < staleKeys.Count; ++i)
            {
                _genericDocs.Remove(staleKeys[i]);
            }

            // Reconcile preserved in-memory suppression state with the updated module inventory:
            // drop removed module IDs and guarantee newly imported modules start enabled.
            var allValidIds = new HashSet<string>(activeIds, StringComparer.OrdinalIgnoreCase);
            allValidIds.UnionWith(CinHelper.BuiltInOrderedModuleIds);
            unsavedSuppressed.RemoveWhere(id => !allValidIds.Contains(id));
            if (!string.IsNullOrEmpty(focusGenericModuleId))
            {
                unsavedSuppressed.RemoveWhere(x => string.Equals(x, focusGenericModuleId, StringComparison.OrdinalIgnoreCase));
            }
            if (newlyImportedIds != null)
            {
                foreach (string importedId in newlyImportedIds)
                {
                    if (!string.IsNullOrEmpty(importedId))
                    {
                        unsavedSuppressed.RemoveWhere(x => string.Equals(x, importedId, StringComparison.OrdinalIgnoreCase));
                    }
                }
            }

            _generalDoc.SetArray("ModulesSuppressedFromUI", unsavedSuppressed);
            if (!string.IsNullOrEmpty(unsavedPrimary) &&
                allValidIds.Contains(unsavedPrimary) &&
                !unsavedSuppressed.Contains(unsavedPrimary))
            {
                _generalDoc.SetString("PrimaryInputMethod", unsavedPrimary);
            }

            bool prevSuppress = _suppressDirty;
            _suppressDirty = true;
            try
            {
                PopulateModuleManagementList();
                PopulateReverseLookupItems(curRev);
                PopulateGenericTabList(focusGenericModuleId);
            }
            finally
            {
                _suppressDirty = prevSuppress;
            }
        }

        private void ApplyCinInventoryRefreshPreservingDirty(
            string focusGenericModuleId,
            IEnumerable<string> newlyImportedIds,
            bool wasDirtyBeforeCin,
            bool selectGenericTab)
        {
            RefreshAfterCinInventoryChanged(focusGenericModuleId, newlyImportedIds);
            if (selectGenericTab)
            {
                SelectPage(_tabMixedAndTables);
            }
            if (!wasDirtyBeforeCin)
            {
                ClearDirty();
            }
        }

        private void InstallCinDialog()
        {
            using (var ofd = new OpenFileDialog
            {
                Filter = "OpenVanilla Table (*.cin)|*.cin",
                Multiselect = true
            })
            {
                if (ofd.ShowDialog(this) == DialogResult.OK)
                {
                    bool wasDirtyBeforeCin = _isDirty;
                    var importedIds = new List<string>();
                    string lastId = null;
                    for (int i = 0; i < ofd.FileNames.Length; ++i)
                    {
                        CinTableInfo installed;
                        if (CinHelper.InstallCinInteractive(this, _userDir, ofd.FileNames[i], _lang, false, out installed) && installed != null)
                        {
                            importedIds.Add(installed.ModuleId);
                            lastId = installed.ModuleId;
                        }
                    }
                    if (!string.IsNullOrEmpty(lastId))
                    {
                        ApplyCinInventoryRefreshPreservingDirty(lastId, importedIds, wasDirtyBeforeCin, true);
                    }
                }
            }
        }

        private void RemoveSelectedGenericCinDialog()
        {
            ModuleListItem selected = _lstGenericModules.SelectedItem as ModuleListItem;
            if (selected == null || !CinHelper.HasUserInstalledCinFile(_userDir, selected.Id)) return;

            string prompt = T(
                "確定要移除自訂輸入法「" + selected.DisplayName + "」嗎？",
                "确定要移除自定义输入法“" + selected.DisplayName + "”吗？",
                "Remove custom Generic input method \"" + selected.DisplayName + "\"?");
            if (MessageBox.Show(this, prompt, "KeyKey", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes)
            {
                return;
            }

            bool wasDirtyBeforeCin = _isDirty;
            if (CinHelper.RemoveInstalledCin(_userDir, selected.Id))
            {
                _genericDocs.Remove(selected.Id);
                ApplyCinInventoryRefreshPreservingDirty(null, null, wasDirtyBeforeCin, false);
            }
        }

        private static string FormatHumanReading(string rawReading)
        {
            if (string.IsNullOrEmpty(rawReading)) return string.Empty;
            string s = rawReading;
            if (s.StartsWith("粵:", StringComparison.Ordinal))
            {
                s = s.Substring(2);
            }
            return s.Replace(",", " ");
        }

        private void EnsurePhraseGridLoaded()
        {
            if (!_phraseGridLoaded)
            {
                RefreshPhraseGrid();
            }
        }

        private void RefreshPhraseGrid()
        {
            _phraseGridLoaded = true;
            _phraseGrid.SuspendLayout();
            try
            {
                _phraseGrid.Rows.Clear();
                if (_lblPhraseStatus != null)
                {
                    _lblPhraseStatus.Visible = false;
                    _lblPhraseStatus.Text = string.Empty;
                }
                string filter = _txtPhraseFilter != null ? (_txtPhraseFilter.Text ?? string.Empty).Trim() : string.Empty;
                int total = 0;
                int shown = 0;
                try
                {
                    KeyValuePair<string, string>[] allRows;
                    int count = PhraseNative.TryGetAllPhrases(_userPhraseDbPath, out allRows);
                    if (count < 0 || allRows == null)
                    {
                        throw new IOException("Unable to open user phrase database: " + _userPhraseDbPath);
                    }
                    total = count;
                    int templateHeight = _phraseGrid.RowTemplate != null
                        ? _phraseGrid.RowTemplate.Height
                        : Math.Max(24, S(28));
                    var builtRows = new List<DataGridViewRow>(allRows.Length);
                    for (int i = 0; i < allRows.Length; ++i)
                    {
                        string phraseVal = allRows[i].Key ?? string.Empty;
                        string readingVal = allRows[i].Value ?? string.Empty;
                        string displayReading = FormatHumanReading(readingVal);
                        if (!string.IsNullOrEmpty(filter) &&
                            phraseVal.IndexOf(filter, StringComparison.OrdinalIgnoreCase) < 0 &&
                            readingVal.IndexOf(filter, StringComparison.OrdinalIgnoreCase) < 0 &&
                            displayReading.IndexOf(filter, StringComparison.OrdinalIgnoreCase) < 0)
                        {
                            continue;
                        }
                        DataGridViewRow row = _phraseGrid.RowTemplate != null
                            ? (DataGridViewRow)_phraseGrid.RowTemplate.Clone()
                            : new DataGridViewRow();
                        row.CreateCells(_phraseGrid, phraseVal, displayReading);
                        row.Height = templateHeight;
                        row.Tag = new PhraseRowKey(phraseVal, readingVal);
                        builtRows.Add(row);
                    }
                    if (builtRows.Count > 0)
                    {
                        _phraseGrid.Rows.AddRange(builtRows.ToArray());
                    }
                    shown = builtRows.Count;
                }
                catch (Exception ex)
                {
                    string errMsg = T("無法載入使用者詞庫：", "无法加载用户词库：", "Failed to load user phrase database: ") + ex.Message;
                    Console.Error.WriteLine("[KeyKeyPreferences] " + errMsg);
                    if (_lblPhraseStatus != null)
                    {
                        _lblPhraseStatus.Text = errMsg;
                        _lblPhraseStatus.Visible = true;
                    }
                }
                if (_lblPhraseCount != null)
                {
                    string enTotal = total == 1 ? "1 phrase" : (total + " phrases");
                    _lblPhraseCount.Text = string.IsNullOrEmpty(filter)
                        ? T("共 " + total + " 筆", "共 " + total + " 条", enTotal)
                        : T(shown + " / " + total + " 筆", shown + " / " + total + " 条", shown + " / " + total);
                }
                UpdatePhraseSelectionButtons();
            }
            finally
            {
                bool layoutNow = (_activeLayoutBatch == null);
                _phraseGrid.ResumeLayout(layoutNow);
                if (layoutNow)
                {
                    _phraseGrid.PerformLayout();
                    _phraseGrid.Invalidate();
                }
            }
        }

        private string GetCantoneseSchemeDisplayName(string scheme)
        {
            switch (scheme)
            {
                case "Yale": return T("耶魯粵語 (Yale)", "耶鲁粤语 (Yale)", "Yale Cantonese");
                case "SidneyLau": return T("劉錫祥拼音 (Sidney Lau)", "刘锡祥拼音 (Sidney Lau)", "Sidney Lau");
                case "EduHK": return T("教育學院拼音 (EduHK)", "教育学院拼音 (EduHK)", "EduHK / ILE");
                case "Jyutping": return T("香港粵拼 (Jyutping)", "香港粤拼 (Jyutping)", "LSHK Jyutping");
                default: return T("新耶魯 (NewYale)", "新耶鲁 (NewYale)", "NewYale");
            }
        }

        private string GetActiveCantoneseScheme()
        {
            if (_cmbCantoScheme != null)
            {
                return SelectedComboKey(_cmbCantoScheme, _cantoneseDoc != null ? _cantoneseDoc.GetString("RomanizationScheme", "NewYale") : "NewYale");
            }
            return _cantoneseDoc != null ? _cantoneseDoc.GetString("RomanizationScheme", "NewYale") : "NewYale";
        }

        private void AutoFillReadingsSilent()
        {
            string phrase = (_txtNewPhrase.Text ?? string.Empty).Trim();
            if (string.IsNullOrEmpty(phrase)) return;
            string readingMode = _cmbPhraseReadingMode != null
                ? SelectedComboKey(_cmbPhraseReadingMode, "Cantonese")
                : "Cantonese";
            bool preferCantonese = string.Equals(readingMode, "Cantonese", StringComparison.Ordinal);
            bool preferPinyin = string.Equals(readingMode, "Pinyin", StringComparison.Ordinal);
            string activeScheme = GetActiveCantoneseScheme();
            bool usedCanonicalFallback = false;
            var parts = new List<string>();
            for (int i = 0; i < phrase.Length; ++i)
            {
                string glyph;
                if (char.IsHighSurrogate(phrase[i]) && i + 1 < phrase.Length && char.IsLowSurrogate(phrase[i + 1]))
                {
                    glyph = phrase.Substring(i, 2);
                    ++i;
                }
                else
                {
                    glyph = phrase[i].ToString();
                }

                string[] readings = preferCantonese
                    ? LookupCharReadingsCached("@CANTO_SCHEME:" + activeScheme + ":" + glyph)
                    : (preferPinyin
                        ? LookupCharReadingsCached("@PINYIN:" + glyph)
                        : LookupCharReadingsCached(glyph));
                if (preferCantonese && readings.Length == 0)
                {
                    readings = LookupCharReadingsCached("@CANTO:" + glyph);
                    if (readings.Length > 0)
                    {
                        usedCanonicalFallback = true;
                    }
                }
                if (readings.Length > 0)
                {
                    string r = readings[0];
                    if (r.StartsWith("粵:", StringComparison.Ordinal))
                    {
                        r = r.Substring(2);
                    }
                    parts.Add(r);
                }
            }
            if (parts.Count > 0)
            {
                _autoFilledCantoScheme = preferCantonese
                    ? (usedCanonicalFallback ? "Jyutping" : activeScheme)
                    : null;
                _autoFillingReading = true;
                try
                {
                    _txtNewReading.Text = string.Join(" ", parts.ToArray());
                }
                finally
                {
                    _autoFillingReading = false;
                }
            }
        }

        private void AddUserPhrase()
        {
            string phrase = (_txtNewPhrase.Text ?? "").Trim();
            string reading = (_txtNewReading.Text ?? "").Trim();
            if (string.IsNullOrEmpty(phrase) || string.IsNullOrEmpty(reading))
            {
                if (_lblPhraseStatus != null)
                {
                    _lblPhraseStatus.Text = T("請輸入詞彙與讀音。", "请输入词汇与读音。", "Enter both phrase and reading.");
                    _lblPhraseStatus.Visible = true;
                }
                return;
            }

            string readingMode = _cmbPhraseReadingMode != null
                ? SelectedComboKey(_cmbPhraseReadingMode, "Cantonese")
                : "Cantonese";
            bool preferCantonese = string.Equals(readingMode, "Cantonese", StringComparison.Ordinal);
            bool preferPinyin = string.Equals(readingMode, "Pinyin", StringComparison.Ordinal);
            bool hasAsciiLetter = false;
            for (int i = 0; i < reading.Length; ++i)
            {
                char ch = reading[i];
                if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'))
                {
                    hasAsciiLetter = true;
                    break;
                }
            }

            int added = 0;
            if (preferPinyin && !reading.Contains(":") && !reading.Contains("\uFF1A"))
            {
                added = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, "pinyin:" + reading);
            }
            else if (preferCantonese && hasAsciiLetter && !reading.Contains(":") && !reading.Contains("\uFF1A"))
            {
                string effectiveScheme = (!_userEditedReading && !string.IsNullOrEmpty(_autoFilledCantoScheme))
                    ? _autoFilledCantoScheme
                    : GetActiveCantoneseScheme();
                string schemePrefix = effectiveScheme.ToLowerInvariant() + ":";
                added = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, schemePrefix + reading);
            }
            if (added == 0)
            {
                added = PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, reading);
            }

            if (added != 0)
            {
                _userEditedReading = false;
                _autoFilledCantoScheme = null;
                _autoFillingReading = true;
                try
                {
                    _txtNewPhrase.Clear();
                    _txtNewReading.Clear();
                }
                finally
                {
                    _autoFillingReading = false;
                }
                RefreshPhraseGrid();
                PlistStore.SignalConfigReload(_userDir);
                _txtNewPhrase.Focus();
            }
            else
            {
                if (_lblPhraseStatus != null)
                {
                    _lblPhraseStatus.Text = T("無法新增詞彙，請檢查讀音格式或確認詞庫可寫入。", "无法新增词汇，请检查读音格式或确认词库可写入。", "Unable to add phrase. Check the reading format and database permissions.");
                    _lblPhraseStatus.Visible = true;
                }
            }
        }

        private void DeleteSelectedPhrase()
        {
            if (_phraseGrid.SelectedRows.Count == 0) return;
            DataGridViewRow selectedRow = _phraseGrid.SelectedRows[0];
            var key = selectedRow.Tag as PhraseRowKey;
            string phrase = key != null ? key.Phrase : Convert.ToString(selectedRow.Cells[0].Value);
            string reading = key != null ? key.Reading : Convert.ToString(selectedRow.Cells[1].Value);
            if (string.IsNullOrEmpty(phrase) || string.IsNullOrEmpty(reading)) return;

            if (PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, phrase, reading) != 0)
            {
                RefreshPhraseGrid();
                PlistStore.SignalConfigReload(_userDir);
            }
            else
            {
                string errMsg = T("無法刪除選取的詞彙（可能已被移除）。", "无法删除选中的词汇（可能已被移除）。", "Unable to delete selected phrase (it may have already been removed).");
                RefreshPhraseGrid();
                if (_lblPhraseStatus != null)
                {
                    _lblPhraseStatus.Text = errMsg;
                    _lblPhraseStatus.Visible = true;
                }
            }
        }

        private void ImportPhrases()
        {
            using (var ofd = new OpenFileDialog { Filter = "Phrase Files (KeyKey / McBopomofo / vChewing / TSV)|*.txt;*.tsv|All Files (*.*)|*.*" })
            {
                if (ofd.ShowDialog(this) == DialogResult.OK)
                {
                    if (PhraseNative.KeyKeyPhrase_ImportFile(_userPhraseDbPath, ofd.FileName) != 0)
                    {
                        RefreshPhraseGrid();
                        PlistStore.SignalConfigReload(_userDir);
                    }
                    else
                    {
                        string errMsg = T(
                            "匯入使用者詞彙失敗，請確認檔案為有效的 KeyKey、小麥注音、威注音或 TSV 詞庫格式。",
                            "导入用户词汇失败，请确认文件为有效的 KeyKey、小麦注音、威注音或 TSV 词库格式。",
                            "Failed to import user phrases. Verify that the file is a valid KeyKey, McBopomofo, vChewing, or TSV phrase file.");
                        if (_lblPhraseStatus != null)
                        {
                            _lblPhraseStatus.Text = errMsg;
                            _lblPhraseStatus.Visible = true;
                        }
                        MessageBox.Show(this, errMsg, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                    }
                }
            }
        }

        private void ExportPhrases()
        {
            using (var sfd = new SaveFileDialog { Filter = "Text Files (*.txt)|*.txt", FileName = "KeyKeyUserPhrases.txt" })
            {
                if (sfd.ShowDialog(this) == DialogResult.OK)
                {
                    if (PhraseNative.KeyKeyPhrase_ExportFile(_userPhraseDbPath, sfd.FileName) == 0)
                    {
                        string errMsg = T(
                            "匯出使用者詞彙失敗，請確認目標路徑是否可寫入。",
                            "导出用户词汇失败，请确认目标路径是否可写入。",
                            "Failed to export user phrases. Verify that the destination path is writable.");
                        if (_lblPhraseStatus != null)
                        {
                            _lblPhraseStatus.Text = errMsg;
                            _lblPhraseStatus.Visible = true;
                        }
                        MessageBox.Show(this, errMsg, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                    }
                    else if (_lblPhraseStatus != null)
                    {
                        _lblPhraseStatus.Visible = false;
                        _lblPhraseStatus.Text = string.Empty;
                    }
                }
            }
        }

        public static bool InstallCinFile(string userDir, string sourcePath)
        {
            CinTableInfo installed;
            string err;
            if (!CinHelper.InstallCinHeadless(userDir, sourcePath, out installed, out err))
            {
                Console.Error.WriteLine("[KeyKeyPreferences] Failed to install .cin table: " + err);
                return false;
            }
            return true;
        }

        private void RefreshInitialModeControlState()
        {
            bool capsOn = _cmbAlphaToggleKey != null &&
                          string.Equals(SelectedComboKey(_cmbAlphaToggleKey, ""), "CapsLock", StringComparison.Ordinal);
            _initialModeCapsHintVisible = capsOn;
            if (_cmbInitialMode != null)
            {
                _cmbInitialMode.Enabled = !capsOn;
            }
            if (_lblInitialModeCapsHint != null)
            {
                _lblInitialModeCapsHint.Visible = capsOn;
            }
        }

    }
}
