## KeyKey for Windows 11 v1.0.26

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **新增可選「聯想詞庫模式」（廣東話口語優先／傳統書面語）：**
  - 於 `KeyKey 偏好設定 -> 一般` 與 `倉頡／速成` 分頁新增雙向同步的 **「聯想詞庫模式」** 選單（`AssociatedPhraseMode`，預設維持 **廣東話口語優先**，確保既有粵語聯想詞排序完全不變）：
    - **廣東話口語優先（預設）：** 保留 `v1.0.25` 港式口語核心詞與書面常用詞平衡排序（例如「我 -> 哋、係、們」、「對 -> 唔住、於」、「點 -> 解、樣」）。
    - **傳統書面語：** 專為公文寫作與香港中文打字測試設計，僅採用開源許可書面繁體詞頻並優先提升港澳通用書面詞，排除口語粵字、語氣助詞及口語搭配（例如「我 -> 們、的、覺得、國」、「對 -> 於、象、方」、「茶 -> 葉、壺、會」、「係 -> 數、為」、「問 -> 題、卷、答」）。
  - 兩套聯想詞庫均預先編譯進 `KeyKeyLexicon.klm` 零拷貝記憶體映射檔（`@W:` 命名空間），打字熱路徑零 SQLite 查詢，儲存偏好設定後即時跨程序生效。
- **新增「自訂聯想詞表」匯入與重設功能：**
  - 支援進階用戶與打字測試考生於 `KeyKey 偏好設定 -> 一般` 或 `倉頡／速成` 分頁一鍵匯入／重設純文字自訂聯想詞表（儲存於 `%APPDATA%\KeyKey\CustomAssociatedPhrases.txt`，相容 Windows 11 AppContainer 沙盒權限並於儲存後即時生效）。
  - 自動偵測 **UTF-8、UTF-16 LE/BE 與 Big5/CP950** 編碼，同時支援「每行一個多字詞」（如 `我們`、`我國`）及「字頭＋分隔符＋排序詞尾」（如 `我	們,國,的` 或 CSV `我,們,國,的`）兩種純文字格式，並驗證阻擋空白或損毀檔案；自訂詞尾會依檔案順序置頂於 `Shift + 1..9` 最前位，其餘位置自動銜接所選內建詞庫並去重（每字上限 72 個）。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.26.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Selectable Associated Phrase Lexicon Mode (Cantonese Everyday / Traditional Written Chinese):**
  - Added a synchronized **Assoc. Phrase Mode** selector (`AssociatedPhraseMode`, defaulting to **Cantonese Everyday** so existing users keep current `v1.0.25` rankings unchanged) on both **Preferences -> General** and **Preferences -> Cangjie / Quick**:
    - **Cantonese Everyday (Default):** Preserves `v1.0.25` curated Hong Kong anchors and unified Cantonese + written Traditional Chinese continuations.
    - **Traditional Written Chinese:** Built strictly from SHA-256-verified permissive open-source Traditional Chinese sources for formal clerical writing and Chinese typing tests, prioritizing shared Hong Kong formal vocabulary while excluding spoken-only Cantonese characters, particles, and colloquial compounds (e.g., `我 -> 們, 的, 覺得, 國`, `對 -> 於, 象, 方`, `茶 -> 葉, 壺, 會`, `係 -> 數, 為`, `問 -> 題, 卷, 答`).
  - Both lexicons are pre-cooked into zero-copy memory-mapped `KeyKeyLexicon.klm` (`@W:` namespace, zero SQLite queries on keystrokes) and switch live across running sessions on save.
- **Optional Custom Associated-Phrase Override Table (`CustomAssociatedPhrases.txt`):**
  - Added **Import...** and **Reset** controls on both **General** and **Cangjie / Quick** tabs to load a plain-text custom associated-phrase table into `%APPDATA%\KeyKey\CustomAssociatedPhrases.txt` with AppContainer-safe atomic writes and instant hot-reload on Save/Apply.
  - Supports automatic **UTF-8, UTF-16 LE/BE, and Big5/CP950** encoding detection, both single-phrase-per-line (`我們\n我國`) and `<head><TAB/space/=/,><tail1,tail2,...>` (including CSV `我,們,國,家`) formats, and validation against empty or malformed entries. User custom tails prepend in exact file order (`Shift + 1..9`) ahead of deduplicated active built-in tails (capped at 72 per head).
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.26.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.26.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.26-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.25...v1.0.26
