## KeyKey for Windows 11 v1.0.37

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **徹底根治 Windows 11 TSF（Chrome／Electron 等瀏覽器）偶發掉回純英文輸入與升級後熱更新穩定度：**
  - 移除舊版 `isContextDisabledOrPassword` 在 `TF_E_SYNCHRONOUS` 暫時被拒時強制退回純英文的 250 ms 等待機制：未確認為密碼欄的環境改為即時開放中文輸入（同時保持非同步密碼欄偵測，一旦確認為 `IS_PASSWORD` 立即清除組字並鎖定直通），並於同分頁焦點切換時直接透過 `ITfTextEditSink::OnEndEdit` 隨附的 `ecReadOnly` 零鎖即時更新密碼欄狀態（雙向偵測 `IS_DEFAULT <-> IS_PASSWORD` 且於密碼欄內移動游標時永不清除已確認密碼鎖定）；同步修正 `OnChange` 區間狀態寫入順序、補上安裝熱更新 `ReleaseInputProcessor` 後喚醒前景視窗執行緒、確保 `SharedInstance` 永不溫快取已標記 `.keykey_evicted` 的舊版詞庫目錄，並將自動化自檢視窗改為不搶奪前景焦點。
- **修正速成（Quick）退格與五筆畫（5-Stroke）兩字英譯（如 `go`／`to`）及外部 SQLite 寫入偵測邊界：**
  - 開啟「英譯中」時，於速成 3／5 代輸入 `bu` -> `Space` -> `t`（`but`）後按 `Backspace` 會自動重開 `bu` 候選視窗（長英文字如 `forget` 退格亦維持即時英譯），再次輸入 `t` 無須重按空白鍵；五筆畫於已輸入非筆畫英文字母後，後續 `o` 等鍵（如 `go`、`to`、`do`）不再誤判為 `jkluio` 萬用字元 `＊`，並維持純筆畫加 `o`（如 `ho`）萬用查詢不變。
  - `SmartMandarinUserData.db` 本地提交後以同連線 SQLite `PRAGMA data_version` 括號檢查及 `-wal` 關閉驗證保護 `.epoch` 快取標記，徹底關閉外部第三方 SQLite 工具於微秒級時間窗並發寫入導致的延遲重載。
- **最佳化通用 `.cin` 碼表的「英譯中」精準度與單字空白鍵送字體驗：**
  - 對齊「智慧粵語」與「漢語拼音」的精準門檻：當通用 `.cin` 輸入法（如鬆馳耶魯、新耶魯、倉頡、速成及自訂 `.cin`）已配對到中文字時，僅於輸入滿 3 個英文字母時附加精確匹配的 `@E:` 英譯候選（不再於 2 字母碼或已配對中文字碼上展開 24 筆無關英文前綴），保留 1 候選字即時空白鍵送字手感；當 `.cin` 無配對時仍維持 2 字母與前綴英譯補完及 `EN` 英文原字候選。
- **消除「英譯中」候選字觸發的無效 SQLite 詞頻寫入與重設雜訊：**
  - 修正於通用 `.cin`（含五筆畫英譯模式）選取或以 `Ctrl+Backspace` 重設附加 `@E:`／`EN` 候選項目時，誤寫入或刪除 `SmartMandarinUserData.db` 內無法讀取的 `generic_candidate_order` 記錄；重設真正 `.cin` 候選字排序時亦正確保留附加英譯標註。
- **快取候選字視窗 DirectWrite 量測寬度，減少重繪配置開銷：**
  - `CandidateWindow::computeLayout` 於橫排與直排排版時一併快取每個候選字與右對齊標註的量測寬度及格式化文字，讓 `renderToTarget` 於同 DPI 繪製（含滑鼠懸停重繪）時直接重用快取、零額外 `IDWriteTextLayout` 配置（跨 DPI 呼叫則自動回退即時量測），並於無標註時完全略過標註字型格式物件建立。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.37.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表、自訂英譯詞表與偏好設定）。

### English

- **Eliminated Intermittent Windows 11 TSF Pure-English Lockouts & Hardened Post-Upgrade Warm Rebind:**
  - Retired the fail-closed `250 ms` `TF_E_SYNCHRONOUS` `InputScope` timer wait in `TextService`: unconfirmed non-readonly contexts now fail open immediately so transient Chromium/Electron lock refusals never drop Chinese keystrokes to raw English (while confirmed `IS_PASSWORD` stays fail-closed, armed async `IS_PASSWORD` still clears active composition immediately, and `ITfTextEditSink::OnEndEdit` probes `GUID_PROP_INPUTSCOPE` zero-lock via `ecReadOnly` in both directions (`IS_DEFAULT <-> IS_PASSWORD`) while preserving confirmed `IS_PASSWORD` across intra-password edits). Also made `OnChange` compartment sync atomic before `applyStepResult`, guarded `SharedInstance` from ever warm-caching an evicted (`.keykey_evicted`) runtime directory while keeping retired DLLs unpinned for clean unload, added post-`ReleaseInputProcessor` GUI-thread wake in `TsfHotSwapInterop`, and made off-screen self-test dialogs non-activating.
- **Fixed Quick (`速成`) `Backspace`, 5-Stroke (`五筆畫`) `o`-Ending 2-Letter English Words, and External SQLite Stamp Window:**
  - With opt-in `EnableEnglishTranslation` ON, Quick 3/5 (`simplex` / `simplex5-hk`) now reopens the 2-radical Quick popup on `Backspace` from live English (`bu -> Space -> t -> Backspace -> t`) and preserves live English across multi-letter `Backspace` (`forget -> Backspace -> t`), and 5-Stroke (`Generic-stroke5-cin`) keeps non-stroke English buffers out of `jkluio` `'o' -> '*'` wildcard hijacking so 2-letter words like `go`, `to`, and `do` translate cleanly while pure-stroke wildcards (`ho`, `no`) remain intact.
  - Bracketed local `SmartMandarinUserData.db` commits with same-connection SQLite `PRAGMA data_version` and post-close `-wal` unlink verification before updating `last_verified_storage`, closing the microsecond window for external non-KeyKey SQLite writers that do not touch `.epoch`.
- **Refined Generic `.cin` English Translation (`EnableEnglishTranslation`) Precision & 1-Candidate `Space` Commit:**
  - Aligned `compose_generic` with `SmartCantonese` and `HanyuPinyin`: when a `.cin` table (`Relaxhk`, `NewYale`, `Cangjie`, `Quick`, or custom `.cin`) already matched Chinese candidates, English `@E:` appending now requires `len >= 3` and exact matches only (`allow_prefix = false`), eliminating 2-letter pollution and 24-item English prefix flooding while preserving single-candidate live `Space` commits. Zero-match `.cin` lookups keep `len >= 2`, prefix expansion (`allow_prefix = true`), and raw `EN` fallback unchanged.
- **Eliminated Dead SQLite `generic_candidate_order` Writes/Deletes on Appended English Candidates:**
  - Selecting or resetting (`Ctrl+Backspace`) an appended `@E:` or `EN` item inside `CandidateState::Generic` (including `Stroke5` English-only mode) no longer performs unreachable writes or deletes in `SmartMandarinUserData.db`, and resetting a genuine `.cin` candidate now rebuilds cleanly via `compose_generic` without dropping annotations.
- **Cached DirectWrite Candidate & Annotation Metrics Across Layout and Paint (`CandidateWindow`):**
  - `CandidateWindow::computeLayout` now caches per-item candidate width, annotation width, and formatted annotation text for both horizontal and vertical modes so `renderToTarget` allocates `0` extra `IDWriteTextLayout` objects during matching-DPI paints and hover repaints (retaining live measurement fallback on DPI mismatch) and skips `annFmt` creation entirely when no candidate carries an annotation.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.37.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.37.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.37-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.36...v1.0.37
