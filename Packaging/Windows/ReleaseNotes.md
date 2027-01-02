## KeyKey for Windows 11 v1.2.3

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **實驗性 Windows on ARM（ARM64 / ARM64X）社群測試支援基礎（選用非官方預覽）：**
  - **獨立 opt-in ARM64 實驗性構建管線（絕不影響 x64 正式版）：** 新增獨立的 `ci-arm64-experimental.yml` 手動工作流程、ARM64 CMake 編譯支援（`aarch64-pc-windows-msvc` 原生 `KeyKeyTSF_arm64.dll`），以及採用 Microsoft 官方純轉發器架構（`/DEPENDENTLOADFLAG:0x100`）的 ARM64X `KeyKeyTSF64.dll` 打包腳本。由於作者手邊並無 Windows ARM64 實體機進行本地測試，**ARM64 版本屬於非官方實驗性質，更新頻率將低於正式 x64 版本**，誠邀擁有 ARM64 筆電的社群朋友與開發者前往 [Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48) 協助測試並回饋意見。
  - **COM 註冊與安裝程式 ARM64 感知：** `Registrar.cpp` 在透過 ARM64X 轉發器註冊時會自動將 `InprocServer32` 規範回 `KeyKeyTSF64.dll`；`KeyKeyUninstall.exe` 改以 `AnyCPU` 編譯（x64 Windows 仍維持 64 位元執行，同時相容 ARM64 PowerShell 載入）；安裝程式改用 `IsWow64Process2` 準確偵測 ARM64 硬體，並以嚴格失敗關閉（fail-closed）保護避免在標準 x64 電腦誤裝實驗性 ARM64 套裝。
  - **標準 x64 正式版零風險：** 官方 x64 + WOW64 安裝檔（`KeyKeyWin-Setup-1.2.3.exe`）與便攜版（`KeyKeyWin-Portable-1.2.3-win11.zip`）維持原有 9 個核心檔案，不含任何 ARM64 額外體積，且應用程式內「檢查更新」維持只追蹤正式 x64 版本。
- **升級方式：** 已安裝舊版本的 x64 用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.2.3.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Experimental Windows on ARM (ARM64 / ARM64X) Opt-In Build Infrastructure (Unofficial Preview):**
  - **Isolated Opt-In ARM64 Experimental Pipeline (Zero Risk to Standard x64 Releases):** Adds a standalone manual `ci-arm64-experimental.yml` workflow, native `aarch64-pc-windows-msvc` CMake build support (`KeyKeyTSF_arm64.dll`), and Microsoft's ARM64X pure forwarder builder (`Tools/Build-Arm64XForwarder.ps1` with `/DEPENDENTLOADFLAG:0x100` and live dual-arch loader verification). Because the author does not own Windows on ARM hardware for local testing, **ARM64 builds are experimental, not officially supported, and updated less frequently than official x64 releases**. Community testers and contributors on ARM64 PCs are warmly invited to test pre-releases and share feedback on [Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48).
  - **ARM64-Aware Registration, Installer & AnyCPU Uninstaller:** `Registrar.cpp` normalizes forwarded registration paths back to canonical `KeyKeyTSF64.dll`; `KeyKeyUninstall.exe` now targets `AnyCPU` (preserving 64-bit execution on x64 while enabling `Assembly.Load` in ARM64 PowerShell); Setup detects real ARM64 hardware via `IsWow64Process2`, warns ARM64 users on standard x64 builds, and blocks experimental ARM64 packages fail-closed on standard x64 PCs.
  - **Standard x64 Release Untouched:** Official `KeyKeyWin-Setup-1.2.3.exe` and `KeyKeyWin-Portable-1.2.3-win11.zip` retain the exact 9 script-free runtime files with zero ARM64 size overhead, and in-app **Check for Updates** continues tracking stable x64 releases only.
- **Upgrade Path:** Existing x64 users can upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.2.3.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.2.3.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.2.3-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.2.3.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.2.3-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
