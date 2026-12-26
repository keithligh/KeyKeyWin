## KeyKey for Windows 11 v1.0.37

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **最佳化通用 `.cin` 碼表的「英譯中」精準度與單字空白鍵送字體驗：**
  - 對齊「智慧粵語」與「漢語拼音」的精準門檻：當通用 `.cin` 輸入法（如鬆馳耶魯、新耶魯、倉頡、速成及自訂 `.cin`）已配對到中文字時，僅於輸入滿 3 個英文字母時附加精確匹配的 `@E:` 英譯候選（不再於 2 字母碼或已配對中文字碼上展開 24 筆無關英文前綴），保留 1 候選字即時空白鍵送字手感；當 `.cin` 無配對時仍維持 2 字母與前綴英譯補完及 `EN` 英文原字候選。
- **消除「英譯中」候選字觸發的無效 SQLite 詞頻寫入與重設雜訊：**
  - 修正於通用 `.cin`（含五筆畫英譯模式）選取或以 `Ctrl+Backspace` 重設附加 `@E:`／`EN` 候選項目時，誤寫入或刪除 `SmartMandarinUserData.db` 內無法讀取的 `generic_candidate_order` 記錄；重設真正 `.cin` 候選字排序時亦正確保留附加英譯標註。
- **快取候選字視窗 DirectWrite 量測寬度，減少重繪配置開銷：**
  - `CandidateWindow::computeLayout` 於橫排與直排排版時一併快取每個候選字與右對齊標註的量測寬度及格式化文字，讓 `renderToTarget` 於同 DPI 繪製（含滑鼠懸停重繪）時直接重用快取、零額外 `IDWriteTextLayout` 配置（跨 DPI 呼叫則自動回退即時量測），並於無標註時完全略過標註字型格式物件建立。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.37.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表、自訂英譯詞表與偏好設定）。

### English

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
