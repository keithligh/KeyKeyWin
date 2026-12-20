## KeyKey for Windows 11 v1.0.20

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **修正通用 `.cin` 輸入法符號字根無法輸入問題（如匯入快碼 `qcode.cin`、行列 30、大易等含 ``[]-=`;',./\`` 字根之表格）：**
  - **標點符號樣式不再攔截 `.cin` 結構性符號字根：** 修正於 **偏好設定 -> 通用** 選用「使用半形標點符號」或「半形標點（逗號與句號除外）」時，首碼及後續碼的符號字根（如 `[` `]` `-` `=` `` ` `` `\` `;` `'` `,` `.` `/`）被標點覆寫表搶先送出而無法組字的問題，還原原版 Yahoo! KeyKey `OVIMGeneric` 行為；非字根標點及倉頡／速成三代／五代原有的標點覆寫行為（如 `a,` 自動送出 `日,`）維持完全不變。
  - **一點通快捷鍵不搶佔 `.cin` 字根鍵：** 當啟用中的 `.cin` 表格以 `` ` `` 或 `~` 作為結構性字根時（例如快碼的 `` ` `` 字根），即使開啟一點通快捷鍵亦不再誤觸發一點通。
  - **相容部分省略 `%keyname` 之 `.cin` 表格：** 修正使用者自訂或轉換的 `.cin` 表格若僅於 `%keyname` 列出 `A-Z`／`0-9` 而遺漏 `%chardef` 實際使用的符號字根時，引擎自動補全缺少的結構性字根名稱，確保所有 `%chardef` 編碼皆可正常輸入。
- **重要提示（必須重新啟動 Windows）：** 安裝或升級至 `v1.0.20` 後，**請務必重新啟動 Windows**（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎與詞庫。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.20.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定），**完成後請重新啟動 Windows**。

### English

- **Fixed Generic `.cin` Structural Punctuation Radicals (e.g. User-Imported QCode `qcode.cin`, Array30, and Dayi Tables Using ``[]-=`;',./\`` Keys):**
  - **Punctuation Override No Longer Hijacks `.cin` Radicals:** Fixed `UseOverrideTable` (`Half-width` and `Mixed-width` punctuation styles under **Preferences -> Generic**) intercepting structural punctuation radicals (``[ ] - = ` \ ; ' , . /``) on both first-key and multi-key composition, restoring authentic Yahoo! KeyKey `OVIMGeneric` precedence while keeping non-radical punctuation and Cangjie/Quick Gen 3/5 override behavior (such as `a,` auto-committing `日,`) 100% unchanged.
  - **`OneKeyTriggerKey` Yields to Active `.cin` Radicals:** When an active `.cin` table uses `` ` `` or `~` as a structural radical (such as `` ` `` in QCode), pressing it composes the radical instead of opening OneKey even if `OneKeyTriggerKey` is enabled.
  - **Partial `%keyname` `.cin` Table Healing:** When a user-imported `.cin` table lists only `A-Z` / `0-9` in `%keyname` while using punctuation radicals inside `%chardef`, `CinTable` now synthesizes the omitted radical keynames automatically so every `%chardef` code stays typable.
- **Important Reboot Notice:** After installing or upgrading to `v1.0.20`, **please reboot Windows** (or close and reopen already-open apps) so every desktop, browser, and system host loads the updated KeyKeyWin engine and lexicon cleanly.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.20.exe` directly while preserving `%APPDATA%\KeyKey` user data, then **reboot Windows**.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.20.exe` (~16.2 MiB, Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.20-win11.zip` (~15.8 MiB)
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.19...v1.0.20
