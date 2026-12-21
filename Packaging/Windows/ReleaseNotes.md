## KeyKey for Windows 11 v1.0.23

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **浮動語言列回應速度與前景切換大幅最佳化（解決高負載或升級後卡頓）：**
  - **升級後已開啟程式平滑熱遷移（消除 `Win+Space` 反覆重建卡頓）：** 修復舊版 DLL 在升級後於已開啟的 Chrome、Electron 等應用程式中每次按 `Win+Space` 均銷毀並重建全部 7 個浮動視窗與 Direct2D／DirectWrite 字型快取的問題；首次切換時會一次性卸載舊版詞庫並平滑遷移至新版執行目錄，之後全程保持溫熱快取零重建。
  - **事件驅動即時浮現與同步繪製：** 在 `Win+Space` 或工作列切換輸入法期間改以輕量執行緒本機 `EVENT_SYSTEM_FOREGROUND` 事件掛鉤搭配 `25 ms` 快速後備輪詢取代原本容易被 Windows 11 節能模式（EcoQoS）合併延遲的 `100 ms` `WM_TIMER`，並於顯示、切換狀態及滑鼠懸停時同步呼叫 `UpdateWindow`，即時重繪零延遲。
  - **消除前景執行緒不必要磁碟與 SQLite 輪詢：** 為 `SmartMandarinUserData.db` 跨行程同步加入在寫入交易鎖內同步更新的 40 位元組 `KKEPOCH1` 校驗碼版本副檔（`SmartMandarinUserData.db.epoch`），僅在實際發生跨行程寫入時才開啟 `winsqlite3`（避開無謂開啟與 `200 ms` 鎖定等待，並完整保留唯讀安全回退）；同步以 `GetFileAttributesExW` 閘控 `.keykey_reload_gen` 讀取、快取系統深淺色主題（並於 `WM_SETTINGCHANGE` 即時更新）、快取浮動列 5 組 DirectWrite 字型格式、移除重複全桌面 `EnumWindows` 掃描與非 UWP 視窗 `EnumChildWindows` 掃描。
  - **防無回應視窗卡死選單保護：** 在浮動列右鍵／齒輪選單呼叫 `AttachThreadInput` 前先檢查前一個前景視窗是否無回應（`IsHungAppWindow` 及 `50 ms` `SMTO_ABORTIFHUNG` 探測），避免背景卡死視窗拖慢輸入法選單。
- **重要提示（建議重新啟動 Windows）：** 安裝或升級至 `v1.0.23` 後，建議重新啟動 Windows（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.23.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定）。

### English

- **Floating Bar Responsiveness & UI-Thread Zero-I/O Optimization:**
  - **One-Time Post-Upgrade Warm Migration (Eliminates Repeated `Win+Space` Teardown Thrashing):** Fixed an issue where apps already open during an in-place upgrade kept tearing down all 7 popup `HWND`s and Direct2D/DirectWrite font caches on every `Win+Space` toggle once `.keykey_evicted` existed. Already-open hosts now migrate cleanly once off the retired runtime onto the active runtime and stay warm across all subsequent switches, while active installer/uninstaller eviction signals still tear down immediately.
  - **Event-Driven Instant Reveal & Synchronous Painting:** Replaced the `100 ms` `WM_TIMER`-only deferred reveal (prone to `150-350+ ms` coalescing under high CPU or Windows 11 Efficiency Mode / EcoQoS) with a transient thread-local `EVENT_SYSTEM_FOREGROUND` WinEvent hook plus `25 ms` fallback cadence, and added `UpdateWindow` after `InvalidateRect` on show, state toggles, and hover updates for instant painting.
  - **Eliminated Unnecessary UI-Thread Disk, Registry, & SQLite Polling:** Added a writer-owned 40-byte FNV-1a-checksummed `KKEPOCH1` integer epoch sidecar (`SmartMandarinUserData.db.epoch`) updated strictly inside SQLite `BEGIN IMMEDIATE` write transactions so unchanged focus/key polls skip `winsqlite3` opens and `200 ms` `busy_timeout` waits while failing open cleanly to SQLite whenever the sidecar is absent or invalid; gated `.keykey_reload_gen` reads via `GetFileAttributesExW` plus a `250 ms` C++ poll gate; memoized verified default user-dir ACL checks for `30 s`; cached Windows Light/Dark theme state (invalidated immediately on `WM_SETTINGCHANGE`); cached the Floating Bar's 5 DirectWrite text formats per DPI; removed redundant desktop-wide `EnumWindows`; and restricted `EnumChildWindows` probes to `ApplicationFrameWindow`.
  - **Hung-Window Stall Hardening:** Guarded popup-menu `AttachThreadInput` and foreground restoration with `!IsHungAppWindow` plus a `50 ms` `SMTO_ABORTIFHUNG` probe so frozen background apps cannot stall KeyKey's Floating Bar menus.
- **Important Reboot Notice:** After installing or upgrading to `v1.0.23`, rebooting Windows (or reopening already-open apps) ensures every host process loads the newest KeyKeyWin binary immediately.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.23.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.23.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.23-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.22...v1.0.23
