## KeyKey for Windows 11 v1.0.32

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **新增「組字時按 Shift 送出已輸入英文字母」選項（#34）：**
  - 於「偏好設定 -> 一般」新增「組字時按 Shift 送出已輸入英文字母」勾選項目（預設關閉，維持經典 KeyKey 行為；勾選時會自動啟用「使用 Shift 鍵切換中／英文」）。
  - 啟用後，在中文組字過程中短按 `Shift` 會將尚未選字的拼音、字根或注音按鍵還原為原始輸入的英文字母並送出，同時切換至英文模式（例如忘記切換英文輸入 `git` 後按一下 `Shift` 再續打 `hub`，即可直接得到 `github`；再次短按 `Shift` 即可切回中文）。
  - 全面涵蓋四大輸入法引擎（智慧粵語、倉頡／速成／鬆馳耶魯／新耶魯／五筆畫等 `.cin` 表格、智慧注音與傳統注音）；在智慧粵語與智慧注音中若已主動選取前段中文字，則會保留已選取的中文字並僅將後段未選字按鍵還原為英文（例如已選「我」再輸入 `github.com` 按 `Shift` 會輸出 `我github.com`）。
  - 嚴格隔離非 `Shift` 切換路徑：組字中點擊標點符號鍵盤、符號表、`Ctrl + \` 切換輸入法、`Caps Lock` 切換或點擊浮動語言列仍完整維持原有中文行為。
- **擴展 `Shift + Enter` 原始英文上字至所有 `.cin` 表格輸入法：**
  - 倉頡、速成、鬆馳耶魯、新耶魯、五筆畫及自訂 `.cin` 表格現在均與智慧粵語一致，組字中（含候選窗開啟時）按 `Shift + Enter` 可直接送出當前已輸入的英文字母並留在中文模式（即使未啟用單鍵 `Shift` 切換亦可使用，完全不影響 IDE 連按兩下 `Shift` 快捷鍵）。
- **強化 TSF `Shift` 短按與首字組字切換穩定性：**
  - 消除 `OnTestKeyUp` 與 `OnKeyUp` 跨越 300ms 邊界時可能漏觸發切換的競態，並在 `OnKeyUp` 同步解除 Excel 首字提升監聽狀態，確保單字組字後立即按 `Shift` 能穩定替換組字並切換至英文。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.32.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Add Opt-In "Shift while composing outputs typed English" Option (#34):**
  - Added a new **Shift while composing outputs typed English** checkbox (`CommitRawAsciiOnShiftToggle`, default `false`) under **Preferences -> General** directly below **Shift toggles Chinese / English** (clicking it automatically enables Shift toggle and disables Caps Lock toggle).
  - When enabled, tapping bare `Shift` mid-composition converts uncommitted phonetic/radical/Bopomofo keystrokes back into the raw typed English letters, commits them, and switches to English mode (matching Google Input Tools / Rime `commit_code`: typing `git` -> `Shift` -> `hub` outputs `github`, and tapping `Shift` again returns to Chinese).
  - Works uniformly across all four engine families (`SmartCantonese`, `Generic` `.cin` tables including Cangjie/Quick/RelaxHK/NewYale/5-Stroke/custom `.cin`, `SmartMandarin`, and `TraditionalMandarin`). Explicitly selected/pinned leading Chinese phrases in `SmartCantonese` and `SmartMandarin` are preserved ahead of the unpinned raw ASCII tail (e.g. pinned `我` + `github.com` + `Shift` commits `我github.com`), and Full-Width mode converts ASCII characters consistently.
  - Strictly isolated from non-Shift paths: clicking the Punctuation Keyboard or Symbol Table, cycling input methods with `Ctrl + \`, toggling via `Caps Lock`, or clicking the Floating Bar continues to follow classic KeyKey residue/discard rules.
- **Extend Always-On `Shift + Enter` Raw ASCII Commit to `Generic` `.cin` Input Methods:**
  - Cangjie, Quick, RelaxHK, NewYale, 5-Stroke, and custom `.cin` tables now match `SmartCantonese`: pressing `Shift + Enter` while radicals are buffered (directly or with the candidate panel open) commits the raw typed ASCII letters and stays in Chinese mode, even when bare `Shift` toggle stays off for IDE Double-Shift compatibility.
- **Harden TSF `Shift` Tap Timing & First-Key Promotion Handling:**
  - Latched accepted `OnTestKeyUp(VK_SHIFT)` decisions across `OnKeyUp(VK_SHIFT)` to eliminate the 300ms boundary race, and added first-key promotion disarming in `OnKeyUp` for reliable 1-key Excel composition rescue on bare `Shift`.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.32.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.32.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.32-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.31...v1.0.32
