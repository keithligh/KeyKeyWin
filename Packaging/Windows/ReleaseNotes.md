## KeyKey for Windows 11 v1.0.31

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **「鬆馳粵拼」正式更名為「鬆馳耶魯」（`RelaxHK`）：**
  - 由於內建 `DataTables/Relaxhk.cin` 個人碼表實質改編自粵語耶魯拼音（與香港粵拼無關），由本版本起統一將顯示名稱由「鬆馳粵拼」（簡體：松驰粤拼）更名為「鬆馳耶魯」（簡體：松驰耶鲁），並同步修正偏好設定、安裝精靈、反查字根與授權說明中的來源描述。
  - 模組識別碼（`Generic-Relaxhk-cin`）、工作列圖示（`鬆`）、偏好設定 `.plist` 鍵值及全數 11,671 筆字根對照完全維持不變，舊版用戶升級後無需重新設定。
- **修正打字後切換標點符號鍵盤、符號表或全／半形時重覆送出上一個中文字的問題（#31）：**
  - 將核心引擎的單次上字與提示音輸出改為一次性消費，避免開啟標點符號鍵盤（`Ctrl + Alt + ,`）、符號表（`Ctrl + Alt + .`）、切換全／半形（`Shift + Space`）或浮動語言列按鈕時重播上一個已上字的字元。
  - 開啟標點符號鍵盤或符號表時，會同時乾淨關閉暫時顯示的聯想字選字窗，避免兩個視窗重疊。
- **修正「香港粵拼（Jyutping）」簡拼混合輸入選字重設循環及混入耶魯／劉錫祥 `j -> z` 候選字的問題（#30）：**
  - 在智慧粵語解碼器中將用戶已釘選詞組邊界設為硬性不可跨越約束（例如輸入 `dukjamj` 選取「讀音」後會鎖定「讀音」並順暢推進至剩餘 `j` 候選字，不再被跨邊界詞條覆蓋或重設回完整拼音）。
  - 在純「香港粵拼（Jyutping）」模式下，當原生粵拼前綴已有匹配（如 `j` 對應 `jiu`/`jam`/`jan`）時不再混入劉錫祥／耶魯 `j -> z`（如「枝」）前綴補全，同時保留非粵拼拼寫（如 `cheung`、`heung`、`shing`）的容錯支援。
- **改善聯想字上下翻頁體驗（#32）：**
  - 聯想字選字窗支援以 `↑` / `↓` 單鍵直接翻頁（直排與橫排一致），並在直排模式下支援以 `←` / `→` 直接翻頁（與速成／倉頡選字窗一致，同時保留 `Shift + ←/→` 選取編輯器文字不干擾）。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.31.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Rename `鬆馳粵拼` to `鬆馳耶魯` (`RelaxHK`):**
  - Updated the Chinese display name of Keith Li's bundled personal `.cin` table (`Generic-Relaxhk-cin`) from `鬆馳粵拼` (`松驰粤拼`) to `鬆馳耶魯` (`松驰耶鲁`) across the cooked lexicon (`KeyKeyLexicon.klm`), `DataTables/Relaxhk.cin` header, Preferences, Setup wizard, Reverse Lookup labels, and attribution docs to accurately reflect its Cantonese Yale origin rather than Jyutping.
  - Preserved the module identifier (`Generic-Relaxhk-cin`), English name (`RelaxHK`), taskbar badge (`鬆`), `.plist` settings, and all 11,671 `%chardef` entries untouched for seamless upgrades.
- **Fix Duplicate Character Commit & Overlapping Associated Phrases on Punctuation/Symbol/Mode Toggles (#31):**
  - Made per-step committed text and error beep single-consumption in `EngineSession` so read-only snapshot calls on `Ctrl + Alt + ,` (Punctuation Keyboard), `Ctrl + Alt + .` (Symbol Table), `Shift + Space` (Full/Half-Width), `Ctrl + Alt + S`, and Floating Bar toggles never replay the previous committed character.
  - Opening the Punctuation Keyboard or Symbol Table now cleanly dismisses any transient Associated Phrase popup so the two windows never overlap.
- **Fix Strict Jyutping Pin Boundary Crossing & Sidney Lau/Yale `j -> z` Prefix Pollution (#30):**
  - Enforced explicit user `CantonesePin` spans as hard non-crossing Viterbi boundaries so pinning a multi-character prefix before an incomplete trailing letter (such as `dukjamj` -> picking `讀音`) stays locked and advances cleanly to trailing `j` without resetting into a loop.
  - In strict `Jyutping` mode, skipped Pass 1 Sidney Lau `j -> z` prefix completion whenever native Jyutping prefix matches already exist (removing `枝` pollution on `dukjamj` / `j` while keeping forgiving non-Jyutping fallbacks like `cheung`, `heung`, and `shing`).
- **Improve Associated Phrase Paging with Arrow Keys (#32):**
  - Made `Up` / `Down` flip Associated Phrase pages in a single keypress in both vertical and horizontal layouts, and mapped bare `Left` / `Right` arrows to Previous / Next Page in vertical layout (matching Cangjie/Quick candidate paging while keeping `Shift + Left/Right` editor text selection non-modal).
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.31.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.31.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.31-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.30...v1.0.31
