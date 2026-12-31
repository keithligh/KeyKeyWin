## KeyKey for Windows 11 v1.1.4

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **聯想詞新增「空白鍵翻頁」選項（`AssociatedPhraseSpacePages`，預設關閉）：**
  - 可於「偏好設定 -> 一般」或「偏好設定 -> 倉頡／速成」勾選「按空白鍵翻頁聯想詞（多頁時翻至下一頁）」。
  - 啟用後，當聯想詞視窗有 2 頁以上時，按空白鍵可直接翻至下一頁（最後一頁自動循環回第 1 頁）；若只有 1 頁或未啟用此選項，按空白鍵會維持原本的關閉聯想詞並輸入空白行為，不會卡住空白鍵。
- **智慧粵語新增「候選字詞旁顯示粵拼與聲調」選項（`ShowCantonesePronunciation`，預設關閉）：**
  - 可於「偏好設定 -> 粵語 -> 輸入行為」勾選「候選字詞旁顯示粵拼與聲調（如 `hoeng1 gong2`）」。
  - 啟用後，候選字詞旁會顯示標準香港粵拼及聲調數字（無論使用新耶魯、耶魯、劉錫祥、教院或粵拼輸入皆適用），並支援破音字辨別（例如輸入 `haang` 顯示 `行 haang4`、輸入 `hong` 顯示 `行 hong4`）與複合詞變調（例如 `阿爸阿媽 aa3 baa4 aa3 maa1`），且可與英譯候選並存。
- **特別鳴謝：**
  - 感謝 **@SklyC** 於 `keithligh/KeyKeyMac#7` 提出聯想詞空白鍵翻頁的實用建議。
  - 感謝 **@elias-thorn** 於 `keithligh/KeyKeyLinux#1` 提出粵語候選字顯示粵拼與聲調的構想。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.1.4.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Opt-In Spacebar Page-Cycling for Associated Phrases (`AssociatedPhraseSpacePages`, default off):**
  - Enable **"Space cycles associated phrase pages (multi-page)"** in **Preferences -> General** or **Preferences -> Cangjie & Quick**.
  - When enabled and the Associated Phrases popup spans 2 or more pages, pressing bare `Space` advances to the next page (wrapping back to page 1 after the last page). On single-page popups or when disabled, `Space` keeps its existing dismiss-and-insert behavior so normal spacing is never trapped.
- **Opt-In Inline Cantonese Jyutping + Tone Annotations (`ShowCantonesePronunciation`, default off):**
  - Enable **"Show Cantonese Jyutping + tone next to candidates (e.g. hoeng1 gong2)"** in **Preferences -> Cantonese -> Typing**.
  - Displays canonical LSHK Jyutping with tone digits next to `SmartCantonese` candidates across all 5 Cantonese input schemes, with context-aware homograph disambiguation (`行` shows `haang4` for `haang` and `hong4` for `hong`), compound changed-tone (`pinjam`) support (`阿爸阿媽` shows `aa3 baa4 aa3 maa1`), and clean coexistence with English translation annotations.
- **Community Credits:**
  - Thank you to **@SklyC** for proposing Spacebar page-cycling in Associated Phrases (`keithligh/KeyKeyMac#7`).
  - Thank you to **@elias-thorn** for proposing inline Cantonese Jyutping and tone annotations (`keithligh/KeyKeyLinux#1`).
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.1.4.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.1.4.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.1.4-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.1.4.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.1.4-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.1.3...v1.1.4
