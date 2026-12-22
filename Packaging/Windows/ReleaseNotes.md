## KeyKey for Windows 11 v1.0.28

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **修正中英文即時切換時聯想詞殘留導致英文進入中文組字的錯誤（#24）：**
  - 啟用 **「聯想詞」** 後，剛輸入完中文字並立即按 `Shift`、點擊浮動列「中／英」或從工作列切換至英文（或切換輸入法）時，系統現在會同步關閉聯想詞與候選視窗，避免下一個英文字母誤觸中文組字（無需先手動按 `Esc` 清除字根）。
  - 點擊浮動列切換按鈕時亦優先鎖定目前組字中的視窗上下文，確保內嵌組字底線乾淨結束。
- **修正中文模式下 `Caps Lock` 大寫英文與 `Caps Lock + Shift` 大小寫邏輯，並為倉頡／速成／通用表格補齊 `Shift + 字母` 大寫選項（#26）：**
  - 在未啟用「使用 Caps Lock 切換中／英文」時，開啟鍵盤 `Caps Lock` 後於所有中文輸入法（倉頡、速成、粵拼、五筆畫、好打粵語、好打注音、傳統注音、自訂 `.cin`）按字母鍵皆一致直接輸出大寫英文（`A`–`Z`），同時保留數字選字與中文標點；`Caps Lock + Shift` 亦正確依照設定輸出大寫或小寫，不再令大寫英文無法輸入。
  - 在 **「偏好設定 -> 倉頡與速成」** 及 **「通用」** 分頁新增 **「按 Shift + 字母輸出大寫英文」** 選項（預設關閉以維持經典 KeyKey 小寫臨時英文習慣；需要微軟倉頡大寫習慣的用戶可個別勾選）。
- **迷你浮動列新增「全形／半形」狀態切換按鈕（#25）：**
  - 迷你模式現顯示 `[⋮ K] [粵/英] [半/全] [⚙]`（英文介面為 `H`/`F`），保持超精簡寬度同時一目了然目前是否誤觸 `Shift + Space` 全形模式，並支援滑鼠點擊切換（同時支援 Win32 與 UWP 視窗）。
- **改良一點通（OneKey）`` `c `` 反查資訊與偏好設定說明（#23）：**
  - 一點通 `` `c `` 反查現同時顯示 **粵拼 (`Jyutping`)** 與 **耶魯 (`Yale`)** 讀音（粵拼模式下粵拼優先），在注音模式或啟用注音反查時亦一併顯示 **注音** 讀音，並支援直接以 2 碼速成碼查詢。
  - 在 **「偏好設定 -> 一般」** 的「字根 / 讀音反查」下方加入一行提示，清楚區分送出字後自動顯示的「反查提示」與按 `` ` `` 啟動的「一點通」指令。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.28.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Fix Associated-Phrase Candidate Leak When Switching Chinese to English (#24):**
  - Toggling to English (or switching input methods) via `Shift`, the Floating Bar, or the Windows language indicator immediately after committing Chinese with **Associated Phrases** enabled now cleanly clears any open candidate popup so subsequent English letters pass straight through without getting trapped in Chinese composition.
  - Floating Bar toggle actions now also target the active composition context first so inline underlines terminate cleanly.
- **Fix `Caps Lock` Uppercase & `Caps Lock + Shift` in Chinese Mode + Add Generic `Shift + Letter` Uppercase Option (#26):**
  - When **Caps Lock toggles Chinese / English** is OFF, turning hardware `Caps Lock` ON now consistently outputs uppercase ASCII (`A`–`Z`) across all Chinese input methods (Cangjie, Quick, RelaxHK, NewYale, 5-Stroke, Smart Cantonese, Smart/Traditional Phonetic, and custom `.cin`) while keeping candidate digits and Chinese punctuation intact, and fixes `Caps Lock + Shift` case handling.
  - Added per-module opt-in **Shift + Letter outputs uppercase English** (`ShiftKeyAlwaysCommitUppercaseCharacters`, default OFF to preserve classic KeyKey lowercase inline English) on both the **Cangjie & Quick** and **Generic** Preferences tabs.
- **Add Compact Half/Full-Width (`半`/`全`, `H`/`F`) Pill to Mini Floating Bar (#25):**
  - Mini Mode now displays `[⋮ K] [<Badge>] [半/全] [⚙]` (highlighted when Full-Width is active and clickable to toggle across both Win32 and UWP hosts) so accidental `Shift + Space` Full-Width toggles are immediately visible.
- **Improve One-Key `` `c `` Reverse-Lookup Metadata & Preferences Helper Hint (#23):**
  - One-Key `` `c `` now shows both **Jyutping (`粵拼`)** and **Yale (`耶魯`)** readings (prioritizing Jyutping when Smart Cantonese uses Jyutping), includes **Bopomofo (`注音`)** whenever the active IM or Reverse Lookup is Mandarin, and falls back to 2-key Quick tables (`Generic-simplex-cin` / `Generic-simplex5-hk-cin`).
  - Added a 1-line helper note under **Reverse Lookup** in **Preferences -> General** clarifying post-commit Reverse Lookup tooltips vs One-Key (`` ` ``) commands.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.28.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.28.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.28-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.27...v1.0.28
