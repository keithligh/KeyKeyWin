## KeyKey for Windows 11 v1.0.31

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **「鬆馳粵拼」正式更名為「鬆馳耶魯」（`RelaxHK`）：**
  - 由於內建 `DataTables/Relaxhk.cin` 個人碼表實質改編自粵語耶魯拼音（與香港粵拼無關），由本版本起統一將顯示名稱由「鬆馳粵拼」（簡體：松驰粤拼）更名為「鬆馳耶魯」（簡體：松驰耶鲁），並同步修正偏好設定、安裝精靈、反查字根與授權說明中的來源描述。
  - 模組識別碼（`Generic-Relaxhk-cin`）、工作列圖示（`鬆`）、偏好設定 `.plist` 鍵值及全數 11,671 筆字根對照完全維持不變，舊版用戶升級後無需重新設定。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.31.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Rename `鬆馳粵拼` to `鬆馳耶魯` (`RelaxHK`):**
  - Updated the Chinese display name of Keith Li's bundled personal `.cin` table (`Generic-Relaxhk-cin`) from `鬆馳粵拼` (`松驰粤拼`) to `鬆馳耶魯` (`松驰耶鲁`) across the cooked lexicon (`KeyKeyLexicon.klm`), `DataTables/Relaxhk.cin` header, Preferences, Setup wizard, Reverse Lookup labels, and attribution docs to accurately reflect its Cantonese Yale origin rather than Jyutping.
  - Preserved the module identifier (`Generic-Relaxhk-cin`), English name (`RelaxHK`), taskbar badge (`鬆`), `.plist` settings, and all 11,671 `%chardef` entries untouched for seamless upgrades.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.31.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.31.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.31-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.30...v1.0.31
