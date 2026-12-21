## KeyKey for Windows 11 v1.0.22

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **智慧粵語「首字母簡拼」大幅擴容與真實香港口語詞頻重構（純寬鬆開源語料）：**
  - **新增三大寬鬆授權香港口語語料校準詞頻：** 在嚴守 MIT 授權防火牆前提下，新增固定 SHA-256 校驗的 **HKCanCor（香港粵語語料庫，CC-BY-4.0）**、**CTCPC 現代粵語對話語料（121,138 句，CC0-1.0）** 及 **CanCLID 常用粵語表達表（CC0-1.0）**，以最長匹配口語統計重新校準香港常用詞詞頻，徹底改善過去書面語壓過口語常用詞的問題。
  - **全面解除 `@CI:` 首字母簡拼截斷並啟動即時學習：** 將建置期 `@CI:` 收錄門檻由 `-5.85` 下調至 `-7.20`、每組上限由 `10` 個大幅提升至 `120` 個（對應執行期 12 頁翻頁深度），讓「收工（`sg`）」、「吹水（`cs`）」、「埋單（`md`）」、「凍檸茶（`dlc`／`dnc`）」、「西多士（`sds`）」、「外賣（`o'm`）」、「堂食（`ts`）」、「小巴（`sb`）」、「港鐵（`gt`）」、「塞車（`sc`）」、「宵夜（`sj`）」、「紅磡（`hh`）」、「佐敦（`zd`）」等香港日常用語全面上線，且點選一次即可透過既有 `@C:` 動態詞頻即時置頂。
  - **新耶魯（`NewYale`）原生口語懶音與香港地名慣用首字母支援：** 預設新耶魯模式下直接支援單跳香港口語懶音聲母（`l -> n`、`a/e/o/m -> ng`）及香港慣用拼法首字母（`p -> b`、`t -> z/c/d`、`k -> g/gw`；劉錫祥亦支援 `t -> c/z`），輸入 `tst` -> 「尖沙咀」、`ssp` -> 「深水埗」、`tko` -> 「將軍澳」、`tkw` -> 「土瓜灣」、`tp` -> 「大埔」、`klw` -> 「九龍灣」、`lh` -> 「你好」、`ld` -> 「你哋」、`dlc` -> 「凍檸茶」、`od` -> 「我哋」、`o'm` -> 「外賣」皆可即時命中，同時嚴格保留單音節保護（`fuk` 維持單字「服／福」，`f'u'k` 解「返屋企」；`om` 維持「庵」）。
- **全新獨立開關「首字母混拼」（預設關閉，可於偏好設定自由開關）：**
  - 在 **「偏好設定 -> 廣東話」** 新增獨立勾選項目 **「首字母混拼」**（對應 `SmartCantonese.plist` 的 `EnableMixedPhonologicalAbbreviations`，預設 `false`），可獨立於或配合「首字母簡拼」使用。
  - 開啟後支援詞組內全拼與首字母混打（例如 `tsimst`／`tstsui` -> 「尖沙咀」、`dunglc`／`dlcha`／`dunglcha` -> 「凍檸茶」、`gwongdw`／`gdwaa`／`gwongdwaa` -> 「廣東話」、`sfaan` -> 「食飯」、`chasb`／`csbaau` -> 「叉燒包」、`jeunghy`／`jhyau` -> 「張學友」），並逐音節驗證真實詞庫讀音，絕不拼湊雜訊單字，亦不搶奪完整全拼或單音節候選。
- **重要提示（必須重新啟動 Windows）：** 安裝或升級至 `v1.0.22` 後，**請務必重新啟動 Windows**（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎與詞庫。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.22.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定），**完成後請重新啟動 Windows**。

### English

- **Smart Cantonese Initial Abbreviations (`首字母簡拼`) Spoken-HK Corpus Overhaul (100% Permissive Licenses):**
  - **Three New Permissive Spoken Hong Kong Corpora:** Under KeyKeyWin's strict MIT license firewall, pinned and SHA-256 verified **HKCanCor (`CC-BY-4.0`)**, **CTCPC (`121,138` spoken HK Cantonese sentences, `CC0-1.0`)**, and **CanCLID Cantonese Expressions (`CC0-1.0`)** in `Tools/BuildDatabase.py` to promote authentic spoken Hong Kong phrases above literary written Chinese compounds.
  - **Deep 120-Candidate `@CI:` Indexing & Instant 1-Pick MRU Learning:** Lowered the build-time `@CI:` floor from `-5.85` to `-7.20` and raised both the cook-time bucket limit and runtime candidate cap to `120` (12 candidate pages), bringing everyday Hong Kong terms (`收工`, `吹水`, `埋單`, `凍檸茶`, `西多士`, `外賣`, `堂食`, `小巴`, `港鐵`, `塞車`, `宵夜`, `紅磡`, `佐敦`) directly into reach with instant dynamic `@C:` MRU promotion after a single selection.
  - **Out-of-the-Box `NewYale` Spoken Lazy-Onset & HK Habitual District Abbreviations:** Enabled penalized 1-hop spoken lazy onsets (`l -> n`, `a/e/o/m -> ng`) plus `NewYale` Layer-B3 / `SidneyLau` habitual stop/affricate onsets (`p -> b`, `t -> z/c/d`, `k -> g/gw`; `t -> c/z` in `SidneyLau`) in `scheme_single_onsets` so `tst` -> `尖沙咀`, `ssp` -> `深水埗`, `tko` -> `將軍澳`, `tkw` -> `土瓜灣`, `tp` -> `大埔`, `klw` -> `九龍灣`, `lh` -> `你好`, `ld` -> `你哋`, `dlc` -> `凍檸茶`, `od` -> `我哋`, and `o'm` -> `外賣` work immediately while preserving single-syllable disqualification (`fuk` stays single-char `服`/`福`, `f'u'k` -> `返屋企`, `om` -> `庵`).
- **New Independent Opt-In Mixed Spelling (`首字母混拼`) Toggle (Default OFF):**
  - Added an independent **Mixed abbreviations** checkbox under **Preferences -> Cantonese** (`SmartCantonese.plist` key `EnableMixedPhonologicalAbbreviations`, default `false`).
  - Supports intra-word mixing of full syllables and initial onsets (`tsimst` / `tstsui` -> `尖沙咀`, `dunglc` / `dlcha` / `dunglcha` -> `凍檸茶`, `gwongdw` / `gdwaa` / `gwongdwaa` -> `廣東話`, `sfaan` -> `食飯`, `chasb` / `csbaau` -> `叉燒包`, `jeunghy` / `jhyau` -> `張學友`), verified slot-by-slot against `@CI:` and user `@C:` phrases so it never glues noisy singletons and never overrides complete full-syllable or trailing-prefix decodes.
- **Important Reboot Notice:** After installing or upgrading to `v1.0.22`, **please reboot Windows** (or close and reopen already-open apps) so every desktop, browser, and system host loads the updated KeyKeyWin engine and lexicon cleanly.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.22.exe` directly while preserving `%APPDATA%\KeyKey` user data, then **reboot Windows**.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.22.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.22-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.21...v1.0.22
