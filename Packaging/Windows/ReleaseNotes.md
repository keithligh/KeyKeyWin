## KeyKey for Windows 11 v1.0.35

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **全新內建「混合輸入（倉頡＋粵語＋英譯）」（`BlendedMixed`，圖示「混」）：**
  - 無須切換中英文模式即可一次混合輸入倉頡、粵語及英文，同時保留 **智慧粵語（新耶魯 `NewYale`）** 為 KeyKey 預設輸入法不變。
  - **倉頡零干擾鎖定第 1 位 + 字根補全：** 完整倉頡碼（預設倉頡三代，可在 **偏好設定 -> 倉頡／速成** 切換為香港倉頡五代）一律鎖定候選第 1 位，按 `Space` 即可盲打直出，不破壞原有倉頡肌肉記憶；同時提供未打完倉頡字根的前綴補全候選（例如打 `dllm` 提示 `蠶` `dllmi · 倉`）。
  - **粵語音節與聲母縮寫並行候選：** 同組按鍵即時並行列出目前智慧粵語方案（新耶魯／耶魯／劉錫祥／教院／粵拼）的粵語候選及常用港式聲母縮寫詞（例如 `tlw` 同時顯示 `1 團 (tlw · 倉)` 及 `2 銅鑼灣 (tlw · 粵)`，`szl` 顯示 `寫字樓`，`djs` 顯示 `大嶼山`，`jlc` 顯示 `遊樂場`），組字區保留清晰倉頡字根，候選窗頂列同步顯示原始拉丁按鍵。
  - **純離線英譯粵／繁中 + 直接英文上屏：** 直接輸入英文單字即可即時顯示香港粵語與繁體中文譯詞（例如 `but` -> `但係`/`不過`、`sometimes` -> `有時`/`間唔中`、`forget` -> `唔記得`/`忘記`、`remember` -> `記得`、`bread` -> `麪包`、`lift` -> `𨋢`），按 `Enter` 則可直接送出原始英文單字（如 `meeting`、`email`），免切模式流暢中英夾雜。
- **全新全域選用開關「啟用英譯中／粵候選」（`EnableEnglishTranslation`，預設關閉）：**
  - 於 **偏好設定 -> 一般**（及 **倉頡／速成** 分頁同步鏡像）新增可選開關，開啟後即可於 **所有拉丁字母鍵盤輸入法**（智慧粵語、鬆馳耶魯、新耶魯、倉頡三代／五代、速成三代／五代、五筆畫、漢語拼音與自訂 `.cin` 表格；注音輸入法不套用）即時享有英譯粵／繁中候選。
  - 速成三代／五代開啟全域英譯後，輸入第 3 個英文字母若符合英文詞庫前綴即無縫切換為英譯候選（例如 `b-u` 顯示速成候選，續按 `t` 即刻轉為 `but` -> `但係`/`不過`）；五筆畫支援輸入非筆畫英文字母即時查詢英譯；智慧粵語與漢語拼音則於 3 字以上英文字母組字或超出拼音音節時平滑銜接英譯候選。
  - **純寬鬆授權離線詞庫 + 自訂英譯詞表匯入：** 內建逾 2,000 組精選香港粵語／繁體中文常用英譯詞與 Unicode 16.0.0 Unihan（`Unicode-3.0`）配合 OpenCC 香港字形規範（`Apache-2.0`）構建之純離線詞庫（100% 符合 MIT 專案授權），並支援於偏好設定匯入自訂 `CustomEnglishTranslation.txt` 覆寫詞表（自動偵測 UTF-8 / UTF-16 / Big5-CP950 並即時熱重載）。
- **候選視窗右對齊來源標註與偏好設定文案更新：**
  - 候選視窗新增右對齊淺色來源標註（直排顯示 `<按鍵> · 倉 / 粵 / 英譯 / EN`，橫排顯示精簡 `倉 / 粵 / 譯 / EN` 標記，深淺色及高對比反白列皆清晰易讀），並透過向後相容的 `UiHostProtocol` v2 選用尾端欄位傳遞至獨立 UI 進程，避免升級未重開機前的跨版本相容問題。
  - 同步更新偏好設定「關於」說明、個人詞庫適用範圍提示及已排斥詞彙欄位標題，補齊漢語拼音、混合輸入與 Unicode 16.0.0 Unihan 資訊。
- **修正解除安裝 32 位元 TSF 元件偶發 `regsvr32` 錯誤碼 5 與升級後純英文鎖死問題：** 解除安裝依序取消註冊 64 位元與 32 位元 TSF 元件時不再因 `msctf` 暫態回傳值而誤判失敗中斷；同時修正非同步 `InputScope` 空選取區誤判造成純英文直通、清除安裝升級後殘留的 `InputMethodOverride=0409:00000409` 並將 KeyKey 設為 `0x0404` 預設輸入法，以及避免升級期間未重啟舊進程覆寫新版預設輸入法設定。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.35.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表、自訂英譯詞表與偏好設定）。

### English

- **New Built-In `Mixed (Cangjie + Cantonese + EN)` Input Method (`BlendedMixed`, badge `混`):**
  - Type Cangjie, Cantonese, and English smoothly in a single mode without switching keyboards, while keeping **Smart Cantonese (`NewYale`)** untouched as KeyKey's default input method.
  - **Cangjie #1 Lock & Prefix Completion:** Exact Cangjie matches (Cangjie 3 by default, configurable to Hong Kong Cangjie 5 under **Preferences -> Cangjie**) are always locked at candidate `#1` so blind `Space` commits never break Cangjie muscle memory, accompanied by prefix completions for longer Cangjie codes (e.g. `dllm` suggests `蠶` `dllmi · 倉`).
  - **Parallel Cantonese Syllables & Acronym Phrases:** Simultaneously surfaces Cantonese candidates for the active Smart Cantonese scheme (NewYale / Yale / Sidney Lau / EduHK / Jyutping) plus Hong Kong initial acronyms (e.g. `tlw` shows `1 團 (tlw · 倉)` and `2 銅鑼灣 (tlw · 粵)`, `szl` -> `寫字樓`, `djs` -> `大嶼山`, `jlc` -> `遊樂場`), with Cangjie radicals in the inline preedit and the raw Latin keys shown in the candidate header.
  - **Offline English-to-Cantonese/Traditional Chinese & Direct English Commit:** Type everyday English words to get instant Hong Kong Cantonese and Traditional Chinese translations (`but` -> `但係`/`不過`, `sometimes` -> `有時`/`間唔中`, `forget` -> `唔記得`/`忘記`, `remember` -> `記得`, `bread` -> `麪包`, `lift` -> `𨋢`), or press `Enter` while live composing to commit literal English (`meeting`, `email`) directly.
- **New Global Opt-In `Enable English-to-Cantonese/Chinese Translation` Toggle (`EnableEnglishTranslation`, default `false`):**
  - Available in **Preferences -> General** (and mirrored in **Preferences -> Cangjie**), enabling offline English-to-Cantonese/Traditional candidates across all Latin-key input methods (Smart Cantonese, RelaxHK, NewYale, Cangjie 3/5, Quick 3/5, 5-Stroke, Hanyu Pinyin, and custom `.cin` tables; Bopomofo IMEs are explicitly excluded).
  - Supports seamless 3rd-letter extension in Quick 3/5 (`b-u` shows Quick candidates; typing `t` transitions cleanly to `but` -> `但係`/`不過`), non-stroke English word lookup in 5-Stroke (`forget` -> `唔記得`), and automatic fallback in Smart Cantonese and Hanyu Pinyin.
  - **Strict Permissive Clean-Room Lexicon + Custom Override Import:** Cooks over 2,000 offline English-to-HK-Chinese entries from a clean-room curated MIT table plus filtered Unicode 16.0.0 Unihan (`Unicode-3.0`) normalized with OpenCC HK variants (`Apache-2.0`), with optional user `CustomEnglishTranslation.txt` import (UTF-8 / UTF-16 / Big5-CP950 auto-detection and instant hot-reload).
- **Right-Aligned Candidate Source Annotations & Preferences Copy Polish:**
  - Direct2D `CandidateWindow` renders muted right-aligned source annotations (`<key> · 倉 / 粵 / 英譯 / EN` in vertical layout; compact `倉 / 粵 / 譯 / EN` tags in horizontal layout) with AA contrast on dark highlighted pills, transported over an optional trailing `UiHostProtocol` v2 tail for zero pre-reboot upgrade friction.
  - Updates the Preferences About summary, User Phrases scope note, and Excluded Phrases reading column header to cover Hanyu Pinyin, Mixed Input, and Unicode 16.0.0 Unihan.
- **Fixed Consecutive 64-Bit to 32-Bit TSF Uninstaller `regsvr32` Exit Code 5 & Post-Upgrade English Passthrough:** Reconciles idempotent `msctf.dll` profile/category absence in `DllUnregisterServer` while preserving `E_ACCESSDENIED` checks; fixes the async `InputScope` empty-selection deadlock in `TextService`, clears stale `0409:00000409` `InputMethodOverride` entries left by `ILOT_UNINSTALL` while setting KeyKey as the `0x0404` default profile on reactivation, and prevents un-restarted older processes from overwriting newer `PrimaryInputMethod` settings on disk.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.35.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.35.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.35-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.34...v1.0.35
