## KeyKey for Windows 11 v1.2.2

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **偏好設定與 `.plist` 讀寫穩定性修正（承接 v1.2.1）：**
  - **切換介面語言或「還原預設值」不再覆蓋自訂碼表設定：** 修正「混合與碼表」選項變更事件未檢查 `_suppressDirty` 的問題；於即時切換介面語言或點擊「還原預設值」期間，未完成載入的控制項不會再寫入進行中的 `.cin` 碼表設定（例如 `MaximumRadicalLength` 或自訂萬用字元）。
  - **完整保留原生 XML `.plist` 布林元素（`<true/>` ／ `<false/>`）：** `PlistStore.Load()` 與常用文字讀取器現支援標準 Apple `.plist` `<true/>` 與 `<false/>` 節點，跨平台匯入或手動編輯的 `<false/>` 設定在安裝升級時不再被視為缺漏而重置為 `true`。
  - **色塊按鈕鍵盤操作修正：** 在「外觀與提示」將焦點移至自訂色彩色塊並按 `Enter` 時，現改為正確開啟調色盤（不再誤觸視窗預設「確定」按鈕並關閉偏好設定）；`Space` 鍵開啟調色盤維持不變。
  - **保留倉頡自訂或單側萬用字元：** 編輯倉頡其他設定時，若未實際變更「啟用萬用字元」核取方塊，原有自訂或單側 `MatchOneChar`／`MatchZeroOrMoreChar` 設定會完整保留。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.2.2.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Preferences & `.plist` Stability Hardening (Follow-Up to v1.2.1):**
  - **Prevent Stale `.cin` Overwrites on Language Switch or Restore Defaults:** Guarded Tab 2 option-change and compose-mode handlers with `_suppressDirty` and cleared the active table ID during live UI rebuilds so unpopulated or pre-reset controls never overwrite custom `.cin` settings (such as `MaximumRadicalLength`).
  - **Preserve Native XML `.plist` Boolean Elements (`<true/>` / `<false/>`):** `PlistStore.Load()` and `LoadUserCannedCategories()` now parse native `<true/>` and `<false/>` XML elements alongside `<string>` and `<array>`, ensuring hand-edited or cross-platform `<false/>` preferences survive upgrades untouched.
  - **Keyboard `Enter` Support on Appearance Color Swatches:** `ColorSwatchButton` now claims `Keys.Enter` in `IsInputKey` before the dialog's `AcceptButton` (`OK`), opening the color picker as expected while preserving `Space`, `Escape`, and `Tab`.
  - **Preserve Custom/Partial Cangjie Wildcards:** Unrelated Cangjie edits no longer overwrite custom or partial `MatchOneChar` / `MatchZeroOrMoreChar` pairs unless the user explicitly toggles the wildcard checkbox.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.2.2.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.2.2.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.2.2-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.2.2.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.2.2-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
