## KeyKey for Windows 11 v1.0.19

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **智慧粵語與全鍵盤數字小鍵盤（Numpad）選字及翻頁修正（還原原版 Yahoo! KeyKey 體驗）：**
  - 修正「智慧粵語」開啟候選字窗時，按下全尺寸鍵盤右側數字小鍵盤 `1..9`、`0` 無法直接選字（反而將半形數字插入組字區）的問題；即使已勾選「以數字鍵 1-6 輸入聲調」，數字小鍵盤於候選字窗開啟時仍穩定作為選字鍵（收起候選字窗或未組字時維持原樣透傳，選字鍵設為字母 `asdfghjkl;` 時則不攔截小鍵盤數字）。
  - 全部輸入法（智慧粵語、倉頡、速成、新耶魯、鬆馳粵拼、五筆畫、好打注音、傳統注音、OneKey）開啟候選字窗時均支援以數字小鍵盤 `+` 翻至下一頁、`-` 翻至上一頁。
- **倉頡／速成「常用字集（Big5 + 香港 HKSCS）」生僻字過濾（香港常用字完整保留）：**
  - 於 **偏好設定 -> 倉頡 / 速成**（五代香港及三代獨立設定）新增三段式「輸出字元集範圍」下拉選單：**全部 Unicode 字元（預設）**、**常用字集（Big5 + 香港 HKSCS，隱藏生僻字）**、**僅傳統 Big5 字集**。
  - 選用 **Big5 + 香港 HKSCS**（`.plist` 對應 `UseCharactersSupportedByEncoding = "BIG5-HKSCS"`）可過濾 Ext-A 至 Ext-I 極罕見生僻字，大幅減少翻頁次數，同時完整保留所有香港常用字與粵語用字（如 `邨`、`埗`、`鰂`、`着`、`嚟`、`嗰`、`喺`、`哋`、`啲`、`嘢`、`㗎`、`喆`、`𨋢`、`𠵱`、`𡃁`、`𥄫`、`𠮶`）。
- **候選字視窗自訂調色盤（還原原版 Yahoo! KeyKey `ColorDialog`）：**
  - 於 **偏好設定 -> 外觀** 的「選取反白色彩」、「候選窗背景色彩」與「候選字文字色彩」新增 **「自訂色彩...」**、即時色塊預覽與一鍵 **「調色盤...」** 按鈕，可透過 Windows 調色盤任選任意 `#RRGGBB` 色彩並即時於預覽窗生效；同時相容 `#RGB` 簡寫及舊版 Yahoo! KeyKey `.plist` 色彩格式（`Color <ARGB>`、`Color <R> <G> <B>` 與舊鍵名 `BackgroundColor`／`TextColor`）。
- **重要提示（必須重新啟動 Windows）：** 安裝或升級至 `v1.0.19` 後，**請務必重新啟動 Windows**（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎與詞庫。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.19.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定），**完成後請重新啟動 Windows**。

### English

- **Smart Cantonese & Universal Full-Size Numpad Candidate Selection and Paging (Authentic Yahoo! KeyKey Parity):**
  - Fixed `SmartCantonese` ignoring physical Numpad digits `1..9` and `0` as candidate selection keys when the candidate panel is open (previously inserting ASCII digits into the composing buffer); physical Numpad digits now reliably select candidates whenever numeric selection keys are active (even with `AllowNumericToneInput` enabled), while preserving idle Numpad passthrough, dismissed-panel inline digits, and alphabetic `asdfghjkl;` selection key behavior.
  - Added universal open-panel Numpad `+` (Next Page) and `-` (Previous Page) candidate paging across Smart Cantonese, Generic `.cin` tables (Cangjie, Quick, NewYale, RelaxHK, 5-Stroke), Smart Phonetic, Traditional Phonetic, and OneKey.
- **Cangjie & Quick Big5 + Hong Kong HKSCS-2016 Character-Set Filter:**
  - Replaced the binary Big5 checkbox under **Preferences -> Cangjie / Quick** (independent for Gen 5 HK and Classic Gen 3) with a 3-way **Character Set** selector: **All Unicode Characters (Default)**, **Big5 + Hong Kong HKSCS (Hide Rare Ext-A/B+)** (`UseCharactersSupportedByEncoding = "BIG5-HKSCS"`), and **Traditional Big5 Only** (`"BIG-5"`).
  - Pure-Rust HKSCS-2016 filtering hides rare CJK Extension A through I clutter while keeping 100% of Hong Kong everyday and Cantonese characters (`邨`, `埗`, `鰂`, `着`, `嚟`, `嗰`, `喺`, `哋`, `啲`, `嘢`, `㗎`, `喆`, `𨋢`, `𠵱`, `𡃁`, `𥄫`, `𠮶`).
- **Authentic Yahoo! KeyKey Custom Candidate Color Picker (`ColorDialog`):**
  - Added **Custom Color...**, clickable live color swatches, and 1-click **Pick...** buttons opening Windows `ColorDialog` (`#RRGGBB`) for **Text Highlight**, **Background**, and **Text Color** under **Preferences -> Appearance**, with live preview updates and backward compatibility for `#RGB` shorthand and legacy Yahoo! KeyKey `.plist` values (`Color <ARGB>`, `Color <R> <G> <B>`, `BackgroundColor`, `TextColor`).
- **Important Reboot Notice:** After installing or upgrading to `v1.0.19`, **please reboot Windows** (or close and reopen already-open apps) so every desktop, browser, and system host loads the updated KeyKeyWin engine and lexicon cleanly.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.19.exe` directly while preserving `%APPDATA%\KeyKey` user data, then **reboot Windows**.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.19.exe` (~16.2 MiB, Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.19-win11.zip` (~15.7 MiB)
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.18...v1.0.19
