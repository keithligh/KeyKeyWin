using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Text;
using System.Windows.Forms;

namespace KeyKeyPreferences
{
    public sealed class PreferencesForm : Form
    {
        private readonly string _userDir;
        private readonly string _systemDbPath;
        private readonly string _userPhraseDbPath;

        private PlistDocument _generalDoc;
        private PlistDocument _smartDoc;
        private PlistDocument _tradDoc;
        private PlistDocument _cjDoc;
        private PlistDocument _simplexDoc;

        private TabControl _tabs;
        private Button _btnOk;
        private Button _btnCancel;
        private Button _btnApply;

        // General controls
        private ComboBox _cmbPrimaryIm;
        private ComboBox _cmbInitialMode;
        private CheckBox _chkShiftToggle;
        private CheckBox _chkCapsLockAlpha;
        private CheckBox _chkSimplified;
        private ComboBox _cmbReverseLookup;
        private ComboBox _cmbUiLang;

        // Phonetic controls
        private ComboBox _cmbBpmfLayout;
        private ComboBox _cmbSelKeys;
        private NumericUpDown _numBufferSize;
        private CheckBox _chkSpaceShowsCand;
        private CheckBox _chkEscClears;
        private CheckBox _chkAssociatedPhrase;

        // Cangjie & Simplex controls
        private CheckBox _chkCjAutoCompose;
        private CheckBox _chkCjClearOnError;
        private CheckBox _chkCjWildcard;
        private CheckBox _chkSimplexAutoCompose;
        private CheckBox _chkSimplexClearOnError;

        // Appearance controls
        private ComboBox _cmbCandOrientation;
        private ComboBox _cmbTheme;
        private NumericUpDown _numFontSize;
        private CheckBox _chkShowNotify;

        // Phrase editor controls
        private DataGridView _phraseGrid;
        private Label _lblPhraseStatus;
        private TextBox _txtNewPhrase;
        private TextBox _txtNewReading;
        private ListBox _lstCinTables;

        private string _lang;

        private sealed class PhraseRowKey
        {
            public readonly string Phrase;
            public readonly string Reading;

            public PhraseRowKey(string phrase, string reading)
            {
                Phrase = phrase;
                Reading = reading;
            }
        }

        public PreferencesForm(string userDir, string systemDbPath, bool openPhrasesTab = false, string forceLanguage = null)
        {
            _userDir = userDir;
            _systemDbPath = systemDbPath;
            _userPhraseDbPath = Path.Combine(_userDir, "OVIMMandarinPackage", "SmartMandarinUserData.db");

            LoadAllDocs();
            _lang = !string.IsNullOrEmpty(forceLanguage)
                ? forceLanguage
                : _generalDoc.GetString("UiLanguage", "zh-TW");

            InitializeUi();
            PopulateControls();
            RefreshPhraseGrid();
            RefreshCinTableList();

            if (openPhrasesTab && _tabs.TabPages.Count >= 5)
            {
                _tabs.SelectedIndex = 4;
            }
        }

        private string T(string zhTw, string zhCn, string en)
        {
            if (_lang == "en") return en;
            if (_lang == "zh-CN") return zhCn;
            return zhTw;
        }

        private void LoadAllDocs()
        {
            _generalDoc = PlistStore.Load(PlistStore.PathForModule(_userDir));
            _smartDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "SmartMandarin"));
            _tradDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "TraditionalMandarin"));
            _cjDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "Generic-cj-cin"));
            _simplexDoc = PlistStore.Load(PlistStore.PathForModule(_userDir, "Generic-simplex-cin"));
        }

        private void InitializeUi()
        {
            Text = T("KeyKey 偏好設定 (Windows 11)", "KeyKey 偏好设置 (Windows 11)", "KeyKey Preferences (Windows 11)");
            AutoScaleMode = AutoScaleMode.Dpi;
            Font = new Font("Microsoft JhengHei UI", 9.5f, FontStyle.Regular, GraphicsUnit.Point);
            MinimumSize = new Size(640, 520);
            Size = new Size(720, 580);
            StartPosition = FormStartPosition.CenterScreen;
            Padding = new Padding(12);

            var root = new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                RowCount = 2
            };
            root.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
            root.RowStyles.Add(new RowStyle(SizeType.AutoSize));

            _tabs = new TabControl { Dock = DockStyle.Fill };
            _tabs.TabPages.Add(BuildGeneralTab());
            _tabs.TabPages.Add(BuildPhoneticTab());
            _tabs.TabPages.Add(BuildCangjieSimplexTab());
            _tabs.TabPages.Add(BuildAppearanceTab());
            _tabs.TabPages.Add(BuildPhrasesAndCinTab());
            _tabs.TabPages.Add(BuildAboutTab());
            root.Controls.Add(_tabs, 0, 0);

            var btnRow = new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                FlowDirection = FlowDirection.RightToLeft,
                AutoSize = true,
                Padding = new Padding(0, 10, 0, 0)
            };

            _btnApply = new Button { Text = T("套用", "应用", "Apply"), AutoSize = true, MinimumSize = new Size(88, 30) };
            _btnCancel = new Button { Text = T("取消", "取消", "Cancel"), AutoSize = true, MinimumSize = new Size(88, 30), DialogResult = DialogResult.Cancel };
            _btnOk = new Button { Text = T("確定", "确定", "OK"), AutoSize = true, MinimumSize = new Size(88, 30), DialogResult = DialogResult.OK };

            _btnApply.Click += (s, e) => SaveSettings();
            _btnOk.Click += (s, e) => { SaveSettings(); Close(); };
            _btnCancel.Click += (s, e) => Close();

            btnRow.Controls.Add(_btnApply);
            btnRow.Controls.Add(_btnCancel);
            btnRow.Controls.Add(_btnOk);
            root.Controls.Add(btnRow, 0, 1);

            AcceptButton = _btnOk;
            CancelButton = _btnCancel;
            Controls.Add(root);
        }

        private TableLayoutPanel CreateFormGrid()
        {
            var grid = new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                AutoScroll = true,
                ColumnCount = 2,
                Padding = new Padding(12)
            };
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
            return grid;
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
                    Anchor = AnchorStyles.Left,
                    Margin = new Padding(4, 8, 12, 8)
                };
                grid.Controls.Add(lbl, 0, row);
                control.Margin = new Padding(4, 5, 4, 5);
                grid.Controls.Add(control, 1, row);
            }
            else
            {
                control.Margin = new Padding(4, 5, 4, 5);
                grid.SetColumnSpan(control, 2);
                grid.Controls.Add(control, 0, row);
            }
        }

        private TabPage BuildGeneralTab()
        {
            var page = new TabPage(T("一般", "常规", "General"));
            var grid = CreateFormGrid();

            _cmbPrimaryIm = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 240 };
            _cmbPrimaryIm.DisplayMember = "Value";
            PopulatePrimaryImItems();
            AddRow(grid, T("主要輸入法：", "主要输入法：", "Primary Input Method:"), _cmbPrimaryIm);

            _cmbInitialMode = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 200 };
            _cmbInitialMode.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Chinese", T("中文模式", "中文模式", "Chinese")),
                new KeyValuePair<string, string>("English", T("英文模式", "英文模式", "English"))
            });
            _cmbInitialMode.DisplayMember = "Value";
            AddRow(grid, T("啟動時初始模式：", "启动时初始模式：", "Initial Input Mode:"), _cmbInitialMode);

            _chkShiftToggle = new CheckBox { Text = T("單擊 Shift 鍵切換中 / 英文模式", "单击 Shift 键切换中 / 英文模式", "Tap Shift key to toggle Chinese / English"), AutoSize = true };
            AddRow(grid, null, _chkShiftToggle);

            _chkCapsLockAlpha = new CheckBox { Text = T("使用 Caps Lock 切換英數輸入模式", "使用 Caps Lock 切换英数输入模式", "Use Caps Lock for alphanumeric English mode"), AutoSize = true };
            AddRow(grid, null, _chkCapsLockAlpha);

            _chkSimplified = new CheckBox { Text = T("啟用繁體轉簡體輸出 (Ctrl+Alt+S)", "启用繁体转简体输出 (Ctrl+Alt+S)", "Output Simplified Chinese (Ctrl+Alt+S)"), AutoSize = true };
            AddRow(grid, null, _chkSimplified);

            _cmbReverseLookup = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 240 };
            _cmbReverseLookup.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("", T("停用字根反查", "停用字根反查", "Disabled")),
                new KeyValuePair<string, string>("ReverseLookup-Mandarin-bpmf-cin", T("反查注音讀音", "反查注音读音", "Reverse Lookup: Bopomofo")),
                new KeyValuePair<string, string>("ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin", T("反查漢語拼音", "反查汉语拼音", "Reverse Lookup: Hanyu Pinyin")),
                new KeyValuePair<string, string>("ReverseLookup-Generic-cj-cin", T("反查倉頡字根", "反查仓颉字根", "Reverse Lookup: Cangjie"))
            });
            _cmbReverseLookup.DisplayMember = "Value";
            AddRow(grid, T("字根 / 讀音反查：", "字根 / 读音反查：", "Reverse Lookup:"), _cmbReverseLookup);

            _cmbUiLang = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 200 };
            _cmbUiLang.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("zh-TW", "繁體中文 (台灣)"),
                new KeyValuePair<string, string>("zh-CN", "简体中文"),
                new KeyValuePair<string, string>("en", "English")
            });
            _cmbUiLang.DisplayMember = "Value";
            AddRow(grid, T("介面語言：", "界面语言：", "UI Language:"), _cmbUiLang);

            page.Controls.Add(grid);
            return page;
        }

        private TabPage BuildPhoneticTab()
        {
            var page = new TabPage(T("注音", "注音", "Phonetic"));
            var grid = CreateFormGrid();

            _cmbBpmfLayout = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
            _cmbBpmfLayout.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Standard", T("標準鍵盤 (Standard)", "标准键盘 (Standard)", "Standard")),
                new KeyValuePair<string, string>("ETen", T("倚天鍵盤 (ETen)", "倚天键盘 (ETen)", "ETen")),
                new KeyValuePair<string, string>("Hsu", T("許氏鍵盤 (Hsu)", "许氏键盘 (Hsu)", "Hsu")),
                new KeyValuePair<string, string>("ETen26", T("倚天 26 鍵 (ETen26)", "倚天 26 键 (ETen26)", "ETen 26")),
                new KeyValuePair<string, string>("HanyuPinyin", T("漢語拼音 (Hanyu Pinyin)", "汉语拼音 (Hanyu Pinyin)", "Hanyu Pinyin"))
            });
            _cmbBpmfLayout.DisplayMember = "Value";
            AddRow(grid, T("注音鍵盤排列：", "注音键盘排列：", "Keyboard Layout:"), _cmbBpmfLayout);

            _cmbSelKeys = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
            _cmbSelKeys.Items.AddRange(new object[] { "123456789", "12345678", "asdfghjkl", "asdfzxcvb" });
            AddRow(grid, T("選字按鍵：", "选字按键：", "Candidate Keys:"), _cmbSelKeys);

            _numBufferSize = new NumericUpDown { Minimum = 4, Maximum = 40, Value = 15, Width = 90 };
            AddRow(grid, T("組字緩衝區字數：", "组字缓冲区字数：", "Composing Buffer Size:"), _numBufferSize);

            _chkSpaceShowsCand = new CheckBox { Text = T("按空白鍵開啟候選字視窗", "按空格键打开候选字窗口", "Show candidate window with Space"), AutoSize = true };
            AddRow(grid, null, _chkSpaceShowsCand);

            _chkEscClears = new CheckBox { Text = T("按 Esc 鍵清除整個組字區", "按 Esc 键清除整个组字区", "Clear entire composing buffer with Esc"), AutoSize = true };
            AddRow(grid, null, _chkEscClears);

            _chkAssociatedPhrase = new CheckBox { Text = T("啟用聯想詞提示", "启用联想词提示", "Enable Associated Phrase suggestions"), AutoSize = true };
            AddRow(grid, null, _chkAssociatedPhrase);

            page.Controls.Add(grid);
            return page;
        }

        private TabPage BuildCangjieSimplexTab()
        {
            var page = new TabPage(T("倉頡與簡易", "仓颉与简易", "Cangjie & Simplex"));
            var grid = CreateFormGrid();

            _chkCjAutoCompose = new CheckBox { Text = T("倉頡：自動組字並顯示候選字", "仓颉：自动组字并显示候选字", "Cangjie: Auto-compose candidates"), AutoSize = true };
            AddRow(grid, null, _chkCjAutoCompose);

            _chkCjClearOnError = new CheckBox { Text = T("倉頡：打錯字根時自動清除", "仓颉：打错字根时自动清除", "Cangjie: Clear reading on error"), AutoSize = true };
            AddRow(grid, null, _chkCjClearOnError);

            _chkCjWildcard = new CheckBox { Text = T("倉頡：啟用萬用字元 (* / ?)", "仓颉：启用通配符 (* / ?)", "Cangjie: Match wildcard (* / ?)"), AutoSize = true };
            AddRow(grid, null, _chkCjWildcard);

            _chkSimplexAutoCompose = new CheckBox { Text = T("簡易 / 速成：自動組字並顯示候選字", "简易 / 速成：自动组字并显示候选字", "Simplex: Auto-compose candidates"), AutoSize = true };
            AddRow(grid, null, _chkSimplexAutoCompose);

            _chkSimplexClearOnError = new CheckBox { Text = T("簡易 / 速成：打錯字根時自動清除", "简易 / 速成：打错字根时自动清除", "Simplex: Clear reading on error"), AutoSize = true };
            AddRow(grid, null, _chkSimplexClearOnError);

            page.Controls.Add(grid);
            return page;
        }

        private TabPage BuildAppearanceTab()
        {
            var page = new TabPage(T("外觀與 Win11", "外观与 Win11", "Appearance"));
            var grid = CreateFormGrid();

            _cmbCandOrientation = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
            _cmbCandOrientation.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("vertical", T("直式候選窗 (經典 KeyKey)", "竖式候选窗 (经典 KeyKey)", "Vertical (Classic KeyKey)")),
                new KeyValuePair<string, string>("horizontal", T("橫式候選窗 (Windows 11)", "横式候选窗 (Windows 11)", "Horizontal (Modern Win11)"))
            });
            _cmbCandOrientation.DisplayMember = "Value";
            AddRow(grid, T("候選字排列方向：", "候选字排列方向：", "Candidate Layout:"), _cmbCandOrientation);

            _cmbTheme = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
            _cmbTheme.Items.AddRange(new object[]
            {
                new KeyValuePair<string, string>("Auto", T("跟隨 Windows 11 系統主題", "跟随 Windows 11 系统主题", "Follow Windows 11 System Theme")),
                new KeyValuePair<string, string>("Dark", T("深色 Fluent 主題", "深色 Fluent 主题", "Dark Fluent")),
                new KeyValuePair<string, string>("Light", T("淺色 Fluent 主題", "浅色 Fluent 主题", "Light Fluent")),
                new KeyValuePair<string, string>("Classic", T("經典紫黑主題", "经典紫黑主题", "Classic Purple Dark"))
            });
            _cmbTheme.DisplayMember = "Value";
            AddRow(grid, T("候選窗配色主題：", "候选窗配色主题：", "Candidate Theme:"), _cmbTheme);

            _numFontSize = new NumericUpDown { Minimum = 11, Maximum = 28, Value = 14, Width = 90 };
            AddRow(grid, T("候選字體大小 (pt)：", "候选字体大小 (pt)：", "Candidate Font Size (pt):"), _numFontSize);

            _chkShowNotify = new CheckBox { Text = T("切換中英 / 全半形 / 輸入法時顯示通知提示", "切换中英 / 全半角 / 输入法时显示通知提示", "Show Windows 11 mode-switch toast notifications"), AutoSize = true };
            AddRow(grid, null, _chkShowNotify);

            page.Controls.Add(grid);
            return page;
        }

        private TabPage BuildPhrasesAndCinTab()
        {
            var page = new TabPage(T("詞彙與自訂字表", "词汇与自定义码表", "Phrases & .cin"));
            var layout = new TableLayoutPanel
            {
                Dock = DockStyle.Fill,
                ColumnCount = 1,
                RowCount = 5,
                Padding = new Padding(10)
            };
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 65f));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 35f));

            var addBar = new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, WrapContents = true };
            _txtNewPhrase = new TextBox { Width = 140 };
            _txtNewReading = new TextBox { Width = 190 };
            var btnLookup = new Button { Text = T("自動查注音", "自动查注音", "Auto BPMF"), AutoSize = true };
            var btnAdd = new Button { Text = T("新增詞彙", "新增词汇", "Add Phrase"), AutoSize = true };
            var btnDelete = new Button { Text = T("刪除選取", "删除选中", "Delete"), AutoSize = true };
            var btnImport = new Button { Text = T("匯入 .txt", "导入 .txt", "Import"), AutoSize = true };
            var btnExport = new Button { Text = T("匯出 .txt", "导出 .txt", "Export"), AutoSize = true };

            btnLookup.Click += (s, e) => AutoFillReadings();
            btnAdd.Click += (s, e) => AddUserPhrase();
            btnDelete.Click += (s, e) => DeleteSelectedPhrase();
            btnImport.Click += (s, e) => ImportPhrases();
            btnExport.Click += (s, e) => ExportPhrases();

            addBar.Controls.Add(new Label { Text = T("詞彙:", "词汇:", "Phrase:"), AutoSize = true, Padding = new Padding(0, 6, 0, 0) });
            addBar.Controls.Add(_txtNewPhrase);
            addBar.Controls.Add(new Label { Text = T("注音(逗號分隔):", "注音(逗号分隔):", "BPMF (comma):"), AutoSize = true, Padding = new Padding(4, 6, 0, 0) });
            addBar.Controls.Add(_txtNewReading);
            addBar.Controls.Add(btnLookup);
            addBar.Controls.Add(btnAdd);
            addBar.Controls.Add(btnDelete);
            addBar.Controls.Add(btnImport);
            addBar.Controls.Add(btnExport);
            layout.Controls.Add(addBar, 0, 0);

            _lblPhraseStatus = new Label
            {
                AutoSize = true,
                ForeColor = Color.DarkRed,
                Visible = false,
                Padding = new Padding(2, 2, 2, 4)
            };
            layout.Controls.Add(_lblPhraseStatus, 0, 1);

            _phraseGrid = new DataGridView
            {
                Dock = DockStyle.Fill,
                ReadOnly = true,
                AllowUserToAddRows = false,
                AllowUserToDeleteRows = false,
                SelectionMode = DataGridViewSelectionMode.FullRowSelect,
                AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
                MultiSelect = false
            };
            _phraseGrid.Columns.Add("Phrase", T("使用者自訂詞彙", "用户自定义词汇", "User Phrase"));
            _phraseGrid.Columns.Add("Reading", T("注音讀音", "注音读音", "Bopomofo Reading"));
            layout.Controls.Add(_phraseGrid, 0, 2);

            var cinBar = new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, Padding = new Padding(0, 6, 0, 2) };
            var btnInstallCin = new Button { Text = T("安裝自訂 .cin 字表...", "安装自定义 .cin 码表...", "Install Custom .cin Table..."), AutoSize = true };
            btnInstallCin.Click += (s, e) => InstallCinDialog();
            cinBar.Controls.Add(new Label { Text = T("已安裝的自訂 .cin 表格：", "已安装的自定义 .cin 码表：", "Installed User .cin Tables:"), AutoSize = true, Padding = new Padding(0, 6, 8, 0) });
            cinBar.Controls.Add(btnInstallCin);
            layout.Controls.Add(cinBar, 0, 3);

            _lstCinTables = new ListBox { Dock = DockStyle.Fill };
            layout.Controls.Add(_lstCinTables, 0, 4);

            page.Controls.Add(layout);
            return page;
        }

        private TabPage BuildAboutTab()
        {
            var page = new TabPage(T("關於", "关于", "About"));
            var panel = new FlowLayoutPanel
            {
                Dock = DockStyle.Fill,
                FlowDirection = FlowDirection.TopDown,
                WrapContents = false,
                Padding = new Padding(16)
            };

            panel.Controls.Add(new Label
            {
                Text = "KeyKey for Windows 11 (KeyKeyWin 2.0.0-win11)",
                Font = new Font("Microsoft JhengHei UI", 12f, FontStyle.Bold),
                AutoSize = true,
                Margin = new Padding(0, 0, 0, 8)
            });

            panel.Controls.Add(new Label
            {
                Text = T(
                    "基於開源 KeyKey (BSD-3-Clause) 與 OpenVanilla / Manjusri 引擎現代化移植。\n" +
                    "原生 Windows 11 Text Services Framework (TSF) 64 位元 / 32 位元架構，\n" +
                    "支援 WinUI 3、UWP、Edge、新版記事本、Windows Terminal、Per-Monitor DPI 與深淺色主題。",
                    "基于开源 KeyKey (BSD-3-Clause) 与 OpenVanilla / Manjusri 引擎现代化移植。\n" +
                    "原生 Windows 11 Text Services Framework (TSF) 64 位 / 32 位架构，\n" +
                    "支持 WinUI 3、UWP、Edge、新版记事本、Windows Terminal、Per-Monitor DPI 与深浅色主题。",
                    "Modernized Windows 11 port of KeyKey (BSD-3-Clause) with OpenVanilla & Manjusri.\n" +
                    "Native x64 & x86 Text Services Framework (TSF) architecture supporting WinUI 3, UWP,\n" +
                    "Edge, Notepad, Windows Terminal, Per-Monitor DPI, and Windows 11 Dark/Light themes."),
                AutoSize = true,
                Margin = new Padding(0, 0, 0, 12)
            });

            panel.Controls.Add(new Label
            {
                Text = T("使用者設定目錄：", "用户设置目录：", "User Data Directory: ") + _userDir,
                AutoSize = true,
                Margin = new Padding(0, 0, 0, 4)
            });

            panel.Controls.Add(new Label
            {
                Text = T("系統詞庫路徑：", "系统词库路径：", "System Lexicon DB: ") + _systemDbPath,
                AutoSize = true,
                Margin = new Padding(0, 0, 0, 12)
            });

            var btnOpenDir = new Button
            {
                Text = T("開啟設定資料夾", "打开设置文件夹", "Open User Data Folder"),
                AutoSize = true
            };
            btnOpenDir.Click += (s, e) =>
            {
                Directory.CreateDirectory(_userDir);
                Process.Start("explorer.exe", "\"" + _userDir + "\"");
            };
            panel.Controls.Add(btnOpenDir);

            page.Controls.Add(panel);
            return page;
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

        private void PopulatePrimaryImItems()
        {
            string prevSelected = SelectedComboKey(_cmbPrimaryIm, _generalDoc.GetString("PrimaryInputMethod", "SmartMandarin"));
            _cmbPrimaryIm.Items.Clear();
            var seen = new HashSet<string>(StringComparer.Ordinal);
            Action<string, string> addIm = (id, label) =>
            {
                if (!string.IsNullOrEmpty(id) && seen.Add(id))
                {
                    _cmbPrimaryIm.Items.Add(new KeyValuePair<string, string>(id, label));
                }
            };

            addIm("SmartMandarin", T("好打注音 (SmartMandarin)", "好打注音 (SmartMandarin)", "Smart Mandarin"));
            addIm("TraditionalMandarin", T("傳統注音 (TraditionalMandarin)", "传统注音 (TraditionalMandarin)", "Traditional Mandarin"));
            addIm("Generic-cj-cin", T("倉頡輸入法 (Cangjie)", "仓颉输入法 (Cangjie)", "Cangjie"));
            addIm("Generic-simplex-cin", T("簡易 / 速成輸入法 (Simplex)", "简易 / 速成输入法 (Simplex)", "Simplex"));

            string userGenericDir = Path.Combine(_userDir, "DataTables", "Generic");
            if (Directory.Exists(userGenericDir))
            {
                string[] cinFiles = Directory.GetFiles(userGenericDir, "*.cin");
                Array.Sort(cinFiles, StringComparer.OrdinalIgnoreCase);
                foreach (string file in cinFiles)
                {
                    string name = Path.GetFileName(file);
                    string id = "Generic-" + name.Replace('.', '-');
                    addIm(id, T("自訂字表：", "自定义码表：", "Custom Table: ") + Path.GetFileNameWithoutExtension(file) + " (" + id + ")");
                }
            }

            string configuredIm = _generalDoc.GetString("PrimaryInputMethod", "SmartMandarin");
            if (!string.IsNullOrEmpty(configuredIm) && !seen.Contains(configuredIm))
            {
                addIm(configuredIm, configuredIm);
            }

            SelectComboByKey(_cmbPrimaryIm, prevSelected);
        }

        private void PopulateControls()
        {
            PopulatePrimaryImItems();
            SelectComboByKey(_cmbPrimaryIm, _generalDoc.GetString("PrimaryInputMethod", "SmartMandarin"));
            SelectComboByKey(_cmbInitialMode, _generalDoc.GetString("InitialInputMode", "Chinese"));
            _chkShiftToggle.Checked = !_generalDoc.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", false);
            _chkCapsLockAlpha.Checked = _generalDoc.GetBool("EnablesCapsLockAsAlphanumericModeToggle", false);

            var outFilters = _generalDoc.GetArray("ActivatedOutputFilters");
            _chkSimplified.Checked = outFilters.Contains("ChineseCharacterConvertor-TC2SC");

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
            SelectComboByKey(_cmbReverseLookup, activeRev);
            SelectComboByKey(_cmbUiLang, _generalDoc.GetString("UiLanguage", "zh-TW"));

            // Phonetic
            SelectComboByKey(_cmbBpmfLayout, _smartDoc.GetString("KeyboardLayout", "Standard"));
            string selKeys = _smartDoc.GetString("CandidateSelectionKeys", "123456789");
            int skIdx = _cmbSelKeys.Items.IndexOf(selKeys);
            _cmbSelKeys.SelectedIndex = skIdx >= 0 ? skIdx : 0;
            int bufSize = _smartDoc.GetInt("ComposingTextBufferSize", 15);
            _numBufferSize.Value = Math.Max(_numBufferSize.Minimum, Math.Min(_numBufferSize.Maximum, bufSize));
            _chkSpaceShowsCand.Checked = _smartDoc.GetBool("ShowCandidateListWithSpace", false);
            _chkEscClears.Checked = _smartDoc.GetBool("ClearComposingTextWithEsc", true);
            _chkAssociatedPhrase.Checked = aroundFilters.Contains("AssociatedPhrase");

            // Cangjie & Simplex (canonical OVIMGeneric keys)
            _chkCjAutoCompose.Checked = _cjDoc.GetBool("ComposeWhileTyping", false);
            _chkCjClearOnError.Checked = _cjDoc.GetBool("ClearReadingBufferAtCompositionError", true);
            string cjMatchZero = _cjDoc.GetString("MatchZeroOrMoreChar", "*");
            string cjMatchOne = _cjDoc.GetString("MatchOneChar", "?");
            _chkCjWildcard.Checked = !string.IsNullOrEmpty(cjMatchZero) || !string.IsNullOrEmpty(cjMatchOne);
            _chkSimplexAutoCompose.Checked = _simplexDoc.GetBool("ComposeWhileTyping", false);
            _chkSimplexClearOnError.Checked = _simplexDoc.GetBool("ClearReadingBufferAtCompositionError", true);

            // Appearance
            SelectComboByKey(_cmbCandOrientation, _generalDoc.GetString("OneDimensionalCandidatePanelStyle", "vertical"));
            SelectComboByKey(_cmbTheme, _generalDoc.GetString("Win11ThemeMode", "Auto"));
            int fontSz = _generalDoc.GetInt("CandidateListFontSize", 14);
            _numFontSize.Value = Math.Max(_numFontSize.Minimum, Math.Min(_numFontSize.Maximum, fontSz));
            _chkShowNotify.Checked = _generalDoc.GetBool("ShouldUseNotifyWindow", true);
        }

        public void SaveSettings()
        {
            _generalDoc.SetString("PrimaryInputMethod", SelectedComboKey(_cmbPrimaryIm, "SmartMandarin"));
            _generalDoc.SetString("InitialInputMode", SelectedComboKey(_cmbInitialMode, "Chinese"));
            _generalDoc.SetBool("IgnoreShiftAsAlphanumericModeToggleKey", !_chkShiftToggle.Checked);
            _generalDoc.SetBool("EnablesCapsLockAsAlphanumericModeToggle", _chkCapsLockAlpha.Checked);
            _generalDoc.SetString("UiLanguage", SelectedComboKey(_cmbUiLang, "zh-TW"));
            _generalDoc.SetString("OneDimensionalCandidatePanelStyle", SelectedComboKey(_cmbCandOrientation, "vertical"));
            _generalDoc.SetString("Win11ThemeMode", SelectedComboKey(_cmbTheme, "Auto"));
            _generalDoc.SetString("CandidateListFontSize", ((int)_numFontSize.Value).ToString());
            _generalDoc.SetBool("ShouldUseNotifyWindow", _chkShowNotify.Checked);

            var outFilters = _generalDoc.GetArray("ActivatedOutputFilters");
            outFilters.RemoveAll(x => x == "ChineseCharacterConvertor-TC2SC");
            if (_chkSimplified.Checked) outFilters.Add("ChineseCharacterConvertor-TC2SC");
            _generalDoc.SetArray("ActivatedOutputFilters", outFilters);

            var aroundFilters = _generalDoc.GetArray("ActivatedAroundFilters");
            aroundFilters.RemoveAll(x => x == "AssociatedPhrase" || x.StartsWith("ReverseLookup-", StringComparison.Ordinal));
            if (_chkAssociatedPhrase.Checked) aroundFilters.Add("AssociatedPhrase");
            string rev = SelectedComboKey(_cmbReverseLookup, "");
            if (!string.IsNullOrEmpty(rev)) aroundFilters.Add(rev);
            _generalDoc.SetArray("ActivatedAroundFilters", aroundFilters);

            string layout = SelectedComboKey(_cmbBpmfLayout, "Standard");
            string selKeys = _cmbSelKeys.SelectedItem != null ? _cmbSelKeys.SelectedItem.ToString() : "123456789";
            _smartDoc.SetString("KeyboardLayout", layout);
            _smartDoc.SetString("CandidateSelectionKeys", selKeys);
            _smartDoc.SetString("ComposingTextBufferSize", ((int)_numBufferSize.Value).ToString());
            _smartDoc.SetBool("ShowCandidateListWithSpace", _chkSpaceShowsCand.Checked);
            _smartDoc.SetBool("ClearComposingTextWithEsc", _chkEscClears.Checked);

            _tradDoc.SetString("KeyboardLayout", layout);
            _tradDoc.SetString("CandidateSelectionKeys", selKeys);

            _cjDoc.SetBool("ComposeWhileTyping", _chkCjAutoCompose.Checked);
            _cjDoc.SetBool("ClearReadingBufferAtCompositionError", _chkCjClearOnError.Checked);
            _cjDoc.SetString("MatchOneChar", _chkCjWildcard.Checked ? "?" : string.Empty);
            _cjDoc.SetString("MatchZeroOrMoreChar", _chkCjWildcard.Checked ? "*" : string.Empty);
            _simplexDoc.SetBool("ComposeWhileTyping", _chkSimplexAutoCompose.Checked);
            _simplexDoc.SetBool("ClearReadingBufferAtCompositionError", _chkSimplexClearOnError.Checked);

            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir), _generalDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "SmartMandarin"), _smartDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "TraditionalMandarin"), _tradDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "Generic-cj-cin"), _cjDoc);
            PlistStore.SaveAtomic(PlistStore.PathForModule(_userDir, "Generic-simplex-cin"), _simplexDoc);
            PlistStore.SignalConfigReload();
        }

        private void RefreshPhraseGrid()
        {
            _phraseGrid.Rows.Clear();
            if (_lblPhraseStatus != null)
            {
                _lblPhraseStatus.Visible = false;
                _lblPhraseStatus.Text = string.Empty;
            }
            try
            {
                int count = PhraseNative.KeyKeyPhrase_GetCount(_userPhraseDbPath);
                if (count < 0)
                {
                    throw new IOException("Unable to open user phrase database: " + _userPhraseDbPath);
                }
                var pBuf = new StringBuilder(256);
                var rBuf = new StringBuilder(512);
                for (int i = 0; i < count; ++i)
                {
                    pBuf.Clear();
                    rBuf.Clear();
                    if (PhraseNative.KeyKeyPhrase_GetRow(_userPhraseDbPath, i, pBuf, pBuf.Capacity, rBuf, rBuf.Capacity) != 0)
                    {
                        string phraseVal = pBuf.ToString();
                        string readingVal = rBuf.ToString();
                        int rowIdx = _phraseGrid.Rows.Add(phraseVal, readingVal);
                        _phraseGrid.Rows[rowIdx].Tag = new PhraseRowKey(phraseVal, readingVal);
                    }
                }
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
        }

        private void AutoFillReadings()
        {
            string phrase = (_txtNewPhrase.Text ?? "").Trim();
            if (string.IsNullOrEmpty(phrase)) return;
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

                string[] readings = PhraseNative.LookupReadingsForChar(_systemDbPath, glyph);
                if (readings.Length == 1)
                {
                    parts.Add(readings[0]);
                }
                else if (readings.Length > 1)
                {
                    parts.Add(PickPolyphoneReading(glyph, readings));
                }
            }
            if (parts.Count > 0)
            {
                _txtNewReading.Text = string.Join(",", parts.ToArray());
            }
        }

        private string PickPolyphoneReading(string ch, string[] readings)
        {
            using (var dlg = new Form
            {
                Text = T("選擇破音字讀音：" + ch, "选择多音字读音：" + ch, "Select Reading: " + ch),
                FormBorderStyle = FormBorderStyle.FixedDialog,
                StartPosition = FormStartPosition.CenterParent,
                Size = new Size(280, 160),
                MaximizeBox = false,
                MinimizeBox = false
            })
            {
                var cmb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Dock = DockStyle.Top };
                cmb.Items.AddRange(readings);
                cmb.SelectedIndex = 0;
                var ok = new Button { Text = T("確定", "确定", "OK"), DialogResult = DialogResult.OK, Dock = DockStyle.Bottom };
                dlg.Controls.Add(cmb);
                dlg.Controls.Add(ok);
                dlg.AcceptButton = ok;
                return dlg.ShowDialog(this) == DialogResult.OK && cmb.SelectedItem != null
                    ? cmb.SelectedItem.ToString()
                    : readings[0];
            }
        }

        private void AddUserPhrase()
        {
            string phrase = (_txtNewPhrase.Text ?? "").Trim();
            string reading = (_txtNewReading.Text ?? "").Trim();
            if (string.IsNullOrEmpty(phrase) || string.IsNullOrEmpty(reading))
            {
                MessageBox.Show(this, T("請輸入詞彙與逗號分隔的注音讀音。", "请输入词汇与逗号分隔的注音读音。", "Please enter both phrase and comma-separated Bopomofo reading."), Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }
            if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, phrase, reading) != 0)
            {
                _txtNewPhrase.Clear();
                _txtNewReading.Clear();
                RefreshPhraseGrid();
                PlistStore.SignalConfigReload();
            }
            else
            {
                MessageBox.Show(this, T("無法新增詞彙，請檢查注音格式（例如：ㄋㄧˇ,ㄏㄠˇ）。", "无法新增词汇，请检查注音格式。", "Failed to add phrase. Verify Bopomofo reading format."), Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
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
                PlistStore.SignalConfigReload();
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
            using (var ofd = new OpenFileDialog { Filter = "Text Files (*.txt)|*.txt|All Files (*.*)|*.*" })
            {
                if (ofd.ShowDialog(this) == DialogResult.OK)
                {
                    if (PhraseNative.KeyKeyPhrase_ImportFile(_userPhraseDbPath, ofd.FileName) != 0)
                    {
                        RefreshPhraseGrid();
                        PlistStore.SignalConfigReload();
                    }
                    else
                    {
                        string errMsg = T(
                            "匯入使用者詞彙失敗，請確認檔案為有效的詞庫備份格式。",
                            "导入用户词汇失败，请确认文件为有效的词库备份格式。",
                            "Failed to import user phrases. Verify that the file is a valid phrase backup.");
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

        private void RefreshCinTableList()
        {
            _lstCinTables.Items.Clear();
            string dir = Path.Combine(_userDir, "DataTables", "Generic");
            if (Directory.Exists(dir))
            {
                string[] files = Directory.GetFiles(dir, "*.cin");
                Array.Sort(files, StringComparer.OrdinalIgnoreCase);
                foreach (string file in files)
                {
                    _lstCinTables.Items.Add(Path.GetFileName(file));
                }
            }
        }

        private void InstallCinDialog()
        {
            using (var ofd = new OpenFileDialog { Filter = "OpenVanilla Table (*.cin)|*.cin" })
            {
                if (ofd.ShowDialog(this) == DialogResult.OK)
                {
                    if (InstallCinFile(_userDir, ofd.FileName))
                    {
                        RefreshCinTableList();
                        PopulatePrimaryImItems();
                        PlistStore.SignalConfigReload();
                    }
                    else
                    {
                        MessageBox.Show(
                            this,
                            T("安裝 .cin 字表失敗，請確認檔案是否可讀取。", "安装 .cin 码表失败，请确认文件是否可读取。", "Failed to install .cin table. Verify that the source file is readable."),
                            Text,
                            MessageBoxButtons.OK,
                            MessageBoxIcon.Error);
                    }
                }
            }
        }

        public static bool InstallCinFile(string userDir, string sourcePath)
        {
            if (string.IsNullOrWhiteSpace(userDir) || string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
                return false;
            try
            {
                // OVIMGenericPackage discovers tables matching "Generic-*", derived from DataTables\Generic\*.cin.
                string destDir = Path.Combine(userDir, "DataTables", "Generic");
                Directory.CreateDirectory(destDir);
                string dest = Path.Combine(destDir, Path.GetFileName(sourcePath));
                if (!string.Equals(Path.GetFullPath(sourcePath), Path.GetFullPath(dest), StringComparison.OrdinalIgnoreCase))
                {
                    File.Copy(sourcePath, dest, true);
                }
                return true;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("[KeyKeyPreferences] Failed to install .cin table: " + ex.Message);
                return false;
            }
        }
    }
}
