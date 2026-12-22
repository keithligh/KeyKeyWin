## KeyKey for Windows 11 v1.0.30

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **修復符號表（`SymbolWindow`）於 Windows 10 及 Windows 11 下拉分類消失與無法點選 `£` 等符號問題：**
  - **防止分類下拉選單觸發短暫焦點轉移時關閉符號表：** 同步保護 TSF 三個焦點遺失回呼（`ITfThreadMgrEventSink::OnSetFocus(nullptr)`、`ITfThreadFocusSink::OnKillThreadFocus`、`ITfKeyEventSink::OnSetFocus(FALSE)`）及遠端 `KeyKeyUIHost` 的 `HideSymbolWindow` 延遲隱藏確認機制，使展開「常用符號 / 單位貨幣」等 18 類下拉選單時符號視窗維持顯示、選取分類後自動還原焦點與可見狀態，並在真實切換至其他應用程式時正確隱藏。
  - **修正符號按鈕微幅手抖被誤判為拖曳視窗：** 僅在標題列或空白邊框按下滑鼠時才啟用視窗拖曳，點擊符號格子（例如「單位貨幣」中的 `£`）、分類下拉鈕或分頁按鈕時即使滑鼠輕微移動超過 4 像素亦能準確輸入符號，不再被吞掉點擊。
- **修復「速成五代（香港）」輸入 `zc`、`zb`、`zd`、`zx` 等 `z*` 編碼時標點符號未排在最前的問題：**
  - 於詞庫編譯流程中為 `Generic-simplex5-hk-cin`（`速成五代（香港）`）優先以經典 OpenVanilla 速成標點符號（`zb -> ，`、`zc -> 、 ︴ ﹀ ①..⑩`、`zd -> 。 ﹏ 「`、`zx -> ︱ ︾ ‵` 等）打頭陣，並保留 `z*` 符號順序，不再被 Unicode 相容漢字或部首擠到後頁，與「速成三代」及微軟速成操作習慣一致；所有非 `z*` 候選字排序維持不變。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.30.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Fix Symbol Picker (`SymbolWindow`) Category Dropdown Disappearing & Unclickable `£` on Windows 10 and Windows 11:**
  - **Preserve Symbol Picker Across Transient Dropdown Focus Loss:** Guarded all three TSF focus-loss callbacks (`ITfThreadMgrEventSink::OnSetFocus(nullptr)`, `ITfThreadFocusSink::OnKillThreadFocus`, `ITfKeyEventSink::OnSetFocus(FALSE)`) plus remote `KeyKeyUIHost` `HideSymbolWindow` deferred-hide acknowledgements while the 18-category dropdown menu is open, restored wanted symbol windows on `OnSetThreadFocus`, and refreshed document focus cleanly on menu return (still hiding cleanly if the user switches to another app).
  - **Prevent Click Micro-Jitter From Triggering Window Drag:** Restricted `SymbolWindow` drag-move initiation to non-interactive header/frame regions so clicking symbol cells (such as `£` under Units & Currency), the category dropdown, or pager controls never gets swallowed into an accidental window drag on 4 px mouse movement.
- **Fix Quick 5 HK (`速成五代（香港）`) `z*` Punctuation & Symbol Priority:**
  - Seeded `Generic-simplex5-hk-cin` `z*` buckets in the lexicon cooker first with classic MIT OpenVanilla Quick punctuation and symbols (`zb -> ，`, `zc -> 、 ︴ ﹀ ①..⑩`, `zd -> 。 ﹏ 「`, `zx -> ︱ ︾ ‵`, etc.) before `Cangjie5_HK` `zx*` symbols and compatibility ideographs/radicals, matching Quick 3 and Microsoft Quick expectations without altering any non-`z` Quick 5 candidates.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.30.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.30.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.30-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.29...v1.0.30
