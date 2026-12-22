## KeyKey for Windows 11 v1.0.29

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **從架構根源消除 Windows Defender 誤報（`Trojan:Win32/Wacatac.B!ml` / `(ZipSfx)->KeyKeyUIHost.exe`）：**
  - **整合沉浸式 UI 宿主程式（`KeyKeyUIHost`）至 `KeyKeyTSF64.dll`：** 將原先獨立編譯並重複打包 6 個 Direct2D 視窗類別的 480 KB 原生 `KeyKeyUIHost.exe` 整合至已載入之 `KeyKeyTSF64.dll`（匯出 `KeyKeyRunUiHostW`），並改以精簡 `.NET Framework 4.8` 啟動器（`KeyKeyUIHost.exe`，約 16 KB，啟用 `SetDefaultDllDirectories` 與有效 PE CheckSum）透過標準宣告式 P/Invoke 呼叫，徹底消除重複編譯並維持 UWP / AppContainer 浮動選單零延遲體驗與 `<50 ms` 熱切換退出。
  - **清理 32 位元 `KeyKeyTSF32.dll` 匯入表：** 以 `#ifdef _WIN64` 保護跨執行緒視窗焦點後備路徑，自 32 位元 `KeyKeyTSF32.dll` 移除無效的 `AttachThreadInput` 匯入項目，完全不影響任何 32 位元應用程式或 UWP 功能。
  - **將安裝程式內嵌承載改為標準透明 POSIX USTAR `.tar.gz`（`KKTG2026`）：** 以標準未加密 `GZipStream` + POSIX `ustar` `.tar.gz` 取代安裝檔尾端原始 `PK\x05\x06` ZIP 區段（保留 48 位元組 SHA-256 校驗、核心對應防 TOCTOU 鎖定、防 Tar-Slip 與防符號連結檢查），徹底消除防毒掃描器將單檔安裝程式誤判為 `(ZipSfx)` 自解壓縮木馬容器的觸發條件，並於 CI 流程加入 `MpCmdRun.exe` 自動掃描把關。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.29.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Architectural Fix for Windows Defender False Positive (`Trojan:Win32/Wacatac.B!ml` / `(ZipSfx)->KeyKeyUIHost.exe`):**
  - **Consolidate Immersive UI Host into `KeyKeyTSF64.dll`:** Moved the `KeyKeyUIHost` Medium-IL popup broker entry point (`KeyKeyRunUiHostW`) directly into `KeyKeyTSF64.dll` (eliminating duplicate compilation of all 6 Direct2D popup classes) and replaced the standalone 480 KB native C++ executable with a minimal ~16 KB `.NET Framework 4.8` launcher (`KeyKeyUIHost.exe`, deterministic build with valid PE checksum and `SetDefaultDllDirectories` hardening), preserving UWP / AppContainer rendering and `<50 ms` hot-swap eviction.
  - **Clean 32-bit `KeyKeyTSF32.dll` Import Table:** Guarded the x64-only cross-thread popup focus fallback behind `#ifdef _WIN64` so 32-bit `KeyKeyTSF32.dll` drops the unused `AttachThreadInput` import with zero behavioral change.
  - **Replace EOF `ZipSfx` Payload with Transparent POSIX USTAR `.tar.gz` (`KKTG2026`):** Replaced the raw EOF `PK\x05\x06` ZIP overlay inside `KeyKeyWin-Setup` with a standard unencrypted RFC 1952 `GZipStream` + POSIX `ustar` `.tar.gz` archive (keeping SHA-256 verification, kernel-mapped anti-TOCTOU pinning, and strict Tar-Slip / symlink / decompression-bomb guards), eliminating `(ZipSfx)` dropper container heuristics, and added a Microsoft Defender `MpCmdRun.exe` scan step to CI.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.29.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.29.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.29-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.28...v1.0.29
