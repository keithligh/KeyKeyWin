## KeyKey for Windows 11 v1.0.36

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **根治候選詞視窗偶發消失與無預警進入純英文模式（Windows 11 TSF 結構性重構）：**
  - **重寫 `InputScope` 密碼欄位偵測流程：** 移除會於 `msctf.dll` 永遠回傳空屬性的 `GetProperty(GUID_PROP_INPUTSCOPE)` 回退路徑（僅查詢標準應用程式屬性 `GetAppProperty`），改為於視窗切換焦點（`ActivateEx` / `OnSetFocus` / `OnSetThreadFocus`）主動預先探測，並對忙碌宿主程式（如 Chromium / Electron / WinUI 3 / Office）卡住超過 250 毫秒的未快取非同步探測解除鎖死，同時在非同步回報密碼欄時即時清除組字，徹底杜絕「只出英文、候選窗消失，過一段時間才恢復」的惡性迴圈。
  - **修正同上下文密碼欄殘留與按鍵放開誤刪浮動組字：** 同一瀏覽器視窗由密碼欄切回一般輸入框時清除殘留密碼快取；按鍵放開（`OnTestKeyUp` / `OnKeyUp`）遇暫態鎖定拒絕時不再誤刪進行中的浮動組字與候選視窗。
  - **強化輸入模式狀態同步與非同步編輯工作階段：** 於 `ITfCompartmentEventSink::OnChange` 驗證目前系統鍵盤設定檔是否仍為 KeyKey，避免 `Win+Space` 或切換英文介面瞬間收到的外部 `OPENCLOSE=0` 將 KeyKey 永久翻成英文模式；保護進行中的 `TF_S_ASYNC` 非同步編輯與候選窗呈現不再被後續非編輯步驟誤取消。
- **消除選字熱路徑的 SQLite UI 執行緒磁碟同步阻塞：**
  - 修正已初始化個人詞庫（`SmartMandarinUserData.db`）重開連線時漏設連線層級 `PRAGMA synchronous = NORMAL`、導致每次選字均於前景程式 UI 執行緒觸發 `PRAGMA synchronous = FULL` 磁碟同步與 WAL 檢查點阻塞的問題；將熱路徑按鍵查詢/寫入的鎖等待上限收斂為 25 毫秒並限制未寫入暫存佇列上限。
  - 修正本機選字寫入後清空 `last_verified_storage` 而自毀 `.epoch` 零查詢快取路徑的問題，讓後續按鍵恢復零 SQLite 開檔開銷。
- **多執行緒宿主視窗、獨立 UI 進程與引擎設定保護：**
  - 強化 `KeyKeyUIHost` 委派與多執行緒共存：確認遠端 UI 進程可用前不再提前隱藏本地候選視窗（並自動重試啟動）；同進程副執行緒發送浮動列更新時不再誤關主組字執行緒的候選視窗。
  - 強化彈出視窗 `GW_OWNER` 過濾（排除隱藏、最小化、DWM 遮蔽及工具視窗）與多執行緒視窗類別註冊（補齊 `ERROR_CLASS_ALREADY_EXISTS`）。
  - 修正設定檔暫態讀取失敗誤覆寫 `com.keykeywin.KeyKey.plist`、自訂 `.cin` 暫態掃描失敗清空清單，以及 `BlendedMixed` 萬用字元零配對產生空候選狀態的邊界問題；並新增可選零開銷診斷開關 `KEYKEY_TSF_DIAG=1`。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.36.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表、自訂英譯詞表與偏好設定）。

### English

- **Structural Fix for Intermittent Missing Candidate Selector & Silent English Passthrough (Windows 11 TSF):**
  - **Rewrote `InputScope` password probing:** Removed the `GetProperty(GUID_PROP_INPUTSCOPE)` fallback that always synthesizes an empty property on `msctf.dll` (now querying `GetAppProperty` exclusively), added proactive focus pre-probing on `ActivateEx` / `OnSetFocus` / `ensureActiveContext` / `OnSetThreadFocus`, and bounded stalled uncached async probes at 250 ms (while keeping the async callback armed to immediately clean up if `IS_PASSWORD` arrives), breaking the self-reinforcing Chromium / Electron / WinUI 3 / Office English-passthrough lockout loop.
  - **Fixed single-context password stickiness and key-up composition drops:** Refocusing within a shared browser `ITfContext*` clears stale cached password state, and transient `TF_E_SYNCHRONOUS` on `OnTestKeyUp` / `OnKeyUp` no longer tears down active floating-buffer compositions.
  - **Hardened compartment sync and `TF_S_ASYNC` candidate presentation:** `ITfCompartmentEventSink::OnChange` now verifies via `ITfInputProcessorProfileMgr::GetActiveProfile` that KeyKey is still the active keyboard profile before honoring external `OPENCLOSE=0` / `CONVERSION=0` flips, and non-editing steps no longer cancel in-flight `TF_S_ASYNC` composition/candidate updates.
- **Eliminated Hot-Path UI-Thread SQLite `synchronous=FULL` Disk-Sync Stalls:**
  - Restored per-connection `PRAGMA synchronous = NORMAL` on already-initialized `SmartMandarinUserData.db` write opens (`user_version >= 3`), preventing synchronous `FlushFileBuffers` disk flushes on the foreground app's TSF UI thread on every candidate selection, capped interactive hot-keystroke `busy_timeout` at 25 ms, and bounded in-memory dirty retry queues.
  - Fixed local commits clearing `last_verified_storage` and self-invalidating the zero-SQLite `.epoch` sidecar fast path on the very next idle keystroke.
- **Hardened Multi-Thread Popups, `KeyKeyUIHost`, and Engine Hot-Reload Safety:**
  - `shouldDelegateToUiHost` now verifies `KeyKeyUIHost.exe` availability (and retries launch) before hiding local popups, and `KeyKeyUIHost` protects an active composing thread's `CandidateWindow` from same-PID sibling `ShowFloatingBar` updates.
  - `resolveActiveOwnerHwnd` filters out minimized, DWM-cloaked, and tool-window owners (preferring visible hosts) while `IsPopupOwnerDegraded` / `NeedsPopupOwnerOrBandRebind` rebind degraded owners back to unowned; `CandidateWindow`, `FloatingBarWindow`, and `NotifyWindow` accept `ERROR_CLASS_ALREADY_EXISTS` on concurrent multi-UI-thread registration.
  - Prevented transient plist read errors from overwriting `com.keykeywin.KeyKey.plist`, prevented transient `.cin` scan/parse errors from clearing `user_cins` or latching stale stamps, closed `BlendedMixed` wildcard zero-match empty-visible candidate state, and added opt-in zero-overhead `KEYKEY_TSF_DIAG=1` tracing.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.36.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.36.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.36-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.35...v1.0.36
