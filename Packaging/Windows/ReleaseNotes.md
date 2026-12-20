## KeyKey for Windows 11 v1.0.21

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **全面重構 Windows 安裝／解除安裝執行檔結構，大幅降低 Chrome、Microsoft Defender 與防毒軟件誤報：**
  - **純原生編譯解除安裝程式（零 PowerShell／零 Base64 指令）：** 將 `KeyKeyUninstall.exe` 全面改寫為純編譯 C# 執行（完全移除隱藏 `powershell.exe`、`-EncodedCommand` 與 `-ExecutionPolicy Bypass` 呼叫），並改以獨立編譯清理程式完成解除安裝後的暫存目錄回收，不再觸發防毒軟件常見的指令碼載入器誤判。
  - **原生 Win32／.NET 權限與完整性標籤管理（零隱藏 `icacls.exe` 呼叫）：** 以原生 `.NET` DACL API 及 Win32 `advapi32!SetNamedSecurityInfoW` 直接設定 AppContainer 權限與 Low／Medium Mandatory Integrity 標籤，安裝與解除安裝全程不再啟動隱藏命令列工具，同時修復暫存隔離目錄建立時的檔案鎖定競爭視窗。
  - **純淨無指令碼安裝套件：** `KeyKeyWin-Setup-1.0.21.exe` 內嵌壓縮套件及 `C:\Program Files\KeyKeyWin` 不再包含 `.cmd`、`.ps1` 或 `.cs` 原始碼檔案（舊版升級時自動清理殘留頂層指令碼）；便攜版（`Portable`）指令碼改為直接載入同目錄已編譯的 `KeyKeyUninstall.exe`，免除執行期 `Add-Type` 編譯。
  - **低熵值 PE 結構（`KKPL2026` PE EOF Overlay）與完整 PE 校驗碼：** 將壓縮安裝資料由 `.text` 程式碼區段移至經 SHA-256 驗證的標準 PE 檔尾覆蓋區（`KKPL2026`），使 `KeyKeyWin-Setup-1.0.21.exe` 的程式碼區段由 `16.86 MB`（熵值 `7.97`）降至不足 `600 KB`（所有 PE 區段熵值均低於 `6.5`），並為所有發佈執行檔與 DLL 寫入 `/deterministic` 除錯資訊與有效非零 PE 標頭校驗碼（`CheckSum`）。
- **重要提示（必須重新啟動 Windows）：** 安裝或升級至 `v1.0.21` 後，**請務必重新啟動 Windows**（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎與詞庫。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.21.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定），**完成後請重新啟動 Windows**。

### English

- **Comprehensive Installer & Uninstaller Binary Hygiene Overhaul to Eliminate Static AV / Chrome / Defender False-Positive Triggers:**
  - **100% Compiled C# Uninstaller (Zero PowerShell / Zero `-EncodedCommand`):** Rewrote `KeyKeyUninstall.exe` to run canonical uninstallation and post-exit self-cleanup directly in compiled C# via `TsfHotSwapInterop.UninstallMachinePackage`, removing all hidden `powershell.exe`, `-EncodedCommand`, and `-ExecutionPolicy Bypass` invocations.
  - **Native `.NET` / Win32 ACL & Mandatory Integrity Labels (Zero Hidden `icacls.exe` Spawns):** Replaced every `icacls.exe` console child spawn with native `.NET` `DirectorySecurity`/`FileSecurity` DACLs and Win32 `advapi32!SetNamedSecurityInfoW` Low/Medium Mandatory Integrity Labels, and closed the empty quarantine directory cleanup TOCTOU window via a pinned directory handle.
  - **Script-Free Setup & Program Files Footprint:** Removed `.cmd`, `.ps1`, and `.cs` files from `KeyKeyWin-Setup-1.0.21.exe`'s payload and `C:\Program Files\KeyKeyWin` (automatically sweeping legacy top-level scripts on upgrade). Portable archive CLI scripts now load pre-compiled `KeyKeyUninstall.exe` in memory without runtime `Add-Type` compilation.
  - **Low-Entropy PE Layout (`KKPL2026` PE EOF Overlay) & Valid PE Checksums:** Moved `KeyKeyPayload.zip` out of `.text` into a SHA-256-verified `KKPL2026` PE EOF overlay so `KeyKeyWin-Setup-1.0.21.exe` drops from a `16.86 MB` (`7.97` entropy) `.text` section to `< 600 KB` (all PE sections `< 6.5` entropy), and stamped `/deterministic` debug directories plus valid non-zero PE header checksums across every shipped executable and DLL.
- **Important Reboot Notice:** After installing or upgrading to `v1.0.21`, **please reboot Windows** (or close and reopen already-open apps) so every desktop, browser, and system host loads the updated KeyKeyWin engine and lexicon cleanly.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.21.exe` directly while preserving `%APPDATA%\KeyKey` user data, then **reboot Windows**.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.21.exe` (~16.2 MiB, Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.21-win11.zip` (~15.8 MiB)
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.20...v1.0.21
