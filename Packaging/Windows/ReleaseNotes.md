## KeyKey for Windows 11 v1.0.25

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **聯想詞詞庫大幅改良（回應 Issue #20）：**
  - **書面語與香港粵語平衡排序並擴充至每字 72 個聯想詞：** 統一書面繁體中文與香港粵語詞頻評分，將每字聯想詞上限由原本 24 個擴展至 72 個（共 8 頁），同時保留核心港式常用聯想詞（如「唔 -> 該／該晒」、「冇 -> 問題」、「香 -> 港」）；修正原本「我」及「你」缺少「們」（我們／你們）等常用書面詞的情況，並過濾會於非主動輸入時突然彈出的粗俗字詞（主粵拼詞庫仍維持完整）。
  - **「倉頡／速成」分頁同步顯示「啟用聯想詞」開關：** 於 `KeyKey 偏好設定 -> 倉頡／速成` 的速成設定區新增與「一般」分頁雙向同步的 **「啟用聯想詞（選字後按 Shift + 1–9 選詞）」** 選項，方便速成三代／五代用戶直接開啟並使用 `Shift + 1–9` 連續盲打接詞。
- **五筆畫新增可選「UIOJKL」鍵位模式（回應 Issue #22）：**
  - 於 `KeyKey 偏好設定 -> 通用 -> 五筆畫` 新增可選 **「右側字母鍵改用 UIOJKL 模式（六碼／T5 筆畫）」**（`UseUiojklStrokeKeys`，預設關閉以維持既有 macOS `JKLUIO` 鍵位不變）：啟用後右側字母鍵對應為 **`U = 一`、`I = 丨`、`O = 丿`、`J = 丶`、`K = 乛`、`L = *` 萬用鍵**，組字預編區筆畫提示、`` `c `` 反查與既有 `hspnz`、`wsadz` 及 G6 數字小鍵盤單手模式皆完全相容並共用動態詞頻。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.25.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定）。

### English

- **Associated Phrases Lexicon Overhaul & Quick Discoverability (Issue #20):**
  - **Balanced Written TC + Hong Kong Cantonese Ranking & 72-Item Capacity:** Unified Cantonese and general Traditional Chinese scoring in `associated_phrases` and raised per-character capacity from `24` to `72` (8 full pages of 9) while keeping curated HK anchors (`唔 -> 該/該晒`, `冇 -> 問題`, `香 -> 港`) first. Fixes missing everyday written continuations (`我們`, `你們`, `問卷`, `問號`) and filters unsolicited profanity leaks from after-commit popups (without altering the main phonetic lexicon).
  - **Mirrored Associated Phrases Toggle on Cangjie / Quick Tab:** Added an **Enable Associated Phrases (Shift + 1-9)** checkbox directly inside **Preferences -> Cangjie / Quick** synchronized two-way with the General tab toggle so Quick 3/5 users can enable `Shift + 1..9` chained phrase selection directly where they configure Quick.
- **Opt-In 5-Stroke `UIOJKL` Right-Hand Layout (Issue #22):**
  - Added an opt-in **Use UIOJKL right-hand layout (G6 / T5 style)** toggle (`UseUiojklStrokeKeys`, default `false`) under **Preferences -> Generic -> 5-Stroke**: remaps `U I O J K = 一 丨 丿 丶 乛` and `L = *` wildcard across live preedit radical display, lookup, `` `c `` OneKey code lookup, and shared dynamic frequency learning while keeping default macOS `JKLUIO`, `hspnz`, `wsadz`, and G6 one-handed Numpad mode fully compatible.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.25.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.25.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.25-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.24...v1.0.25
