## KeyKey for Windows 11 v1.0.33

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **浮動語言列全面對齊經典 KeyKey 與 `KeyKeyMac` 設計：**
  - 調整完整浮動語言列按鈕次序為 `[中/英]`、`[半/全]`、`[繁/簡]`、`[☺]`、`[⌨]`、`[⚙]`，與經典 KeyKey 及 `KeyKeyMac` 完全一致。
  - 將符號表按鈕由「符」改回經典清晰 Direct2D 向量笑臉圖示（`☺`），點擊開啟 18 分類符號表／罐頭訊息（`Ctrl + Alt + .`），開啟時自動亮起主題強調色。
  - 新增獨立一鍵 **標點符號鍵盤** Direct2D 向量鍵盤圖示按鈕（`⌨`）於浮動語言列上，免開齒輪選單即可一鍵開關 46 鍵螢幕標點符號鍵盤（`Ctrl + Alt + ,`），並完整支援 UWP／沉浸式應用程式（`KeyKeyUIHost.exe`）及開啟／關閉即時高亮同步。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.33.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Align Desktop Floating Language Bar 1:1 with Classic KeyKey & `KeyKeyMac`:**
  - Reordered Full-Mode Floating Language Bar controls to `[中/英]`, `[半/全]` (`Half`/`Full`), `[繁/簡]` (`TC`/`SC`), `[☺]`, `[⌨]`, and `[⚙]`, matching `KeyKeyMac` and classic KeyKey.
  - Replaced the text `符`/`Sym` button with a crisp Direct2D vector smiley icon (`☺`) for the 18-category Symbols & Snippets picker (`Ctrl + Alt + .`) with active-open accent highlighting across 100% to 250% DPI and Light, Dark, and Classic themes.
  - Added a dedicated 1-click **On-Screen Punctuation Keyboard** Direct2D vector keyboard icon button (`⌨`) directly on the Floating Bar (`Ctrl + Alt + ,`), complete with UWP/AppContainer `KeyKeyUIHost.exe` IPC parity (backward-compatible protocol v2 tail) and live active-highlight synchronization across button click, close button, `Esc`, key commit, and `Ctrl + Alt + ,`.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.33.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.33.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.33-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.32...v1.0.33
