## KeyKey for Windows 11 v1.0.38

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **全面升級「混合輸入（倉頡＋粵語＋英譯）」引擎公式（`BlendedMixed`）：**
  - **倉頡三代／五代雙碼自動合併：** 無須背誦或切換版本，在「混合輸入」直接打三代碼（如 `igp` -> 應、`dlwv` -> 樓、`mwyl` -> 面）或香港五代碼（如 `iogp` -> 應、`dllv`／`dlav` -> 樓、`mwsl` -> 面）均可直接出字；偏好設定中的版本選單決定重疊字碼的 `#1` 空白鍵首選，優先版本的完全符合候選字會排在另一版本的不同候選字之前（其餘次要位置可由上下文 Bigram 排序動態提升），三至四碼前綴補完與內嵌倉頡字根亦同步支援雙版本（並保有分表詞頻記錄）。
  - **中英／數字／底線／電郵／網址不斷碼連打與數字後智慧半形標點：** 緩衝上限擴展至 `64` 字元；在「混合輸入」中直打 `tklau315@gmail.com`、`iphone17`、`keykey_mac`、`www.gov.hk`、`https://keithli.com/KeyKeyWin?v=1` 或超出候選數的數字鍵（如 `gpt4`）全程零 Beep 不斷碼、不誤轉全形，同時保留中文候選存在時 `1..9` 正常選字；閒置直打數字後輸入 `:`、`.`、`,` 自動維持半形（`12:30`、`3.14`、`1,000.50`），中文送字後則維持全形中文標點（`你好。`）。
  - **動態剩餘字根提示與乾淨 `z` 前綴規則：** 倉頡三至四碼前綴補完自動轉換剩餘字根名稱顯示（直排 `grmbc (+金) · 倉`／橫排精簡 `+金·倉`、`+戈·倉`）；將「混合輸入」中的 `z` 倉頡查表限定為 `zx*` 標點且不阻斷後續層級，避免 `za..zg` 假名／符號或 `zc*` 相容字蓋過粵拼 `za*`／`zi`／`zau`、粵語縮寫 `zc`/`zd`/`zf` 與英文 `zero`/`zoom`/`zip`。
  - **上下文 Bigram 二次排序（不破壞 `#1` 盲打）：** 利用內建與個人詞庫 Bigram 依上文自動提升 `#2` 及以後候選字排序，同時嚴格鎖定 `#1` 倉頡首選與尾端 `EN` 原字候選位置。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.38.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表、自訂英譯詞表與偏好設定）。

### English

- **Upgraded the `BlendedMixed` (`混合輸入`) Engine Formula (Cangjie + Cantonese + English):**
  - **Seamless CJ3 + CJ5 HK Dual-Code Merging:** Type either Cangjie 3 codes (`igp -> 應`, `dlwv -> 樓`, `mwyl -> 面`) or Hong Kong Cangjie 5 codes (`iogp -> 應`, `dllv`/`dlav -> 樓`, `mwsl -> 面`) directly inside `BlendedMixed` without switching modes. The `CangjieGeneration` setting locks `#1` (the blind-`Space` choice) and orders preferred-generation exact matches ahead of the sibling generation's distinct exact matches (secondary `#2+` slots may also be promoted by bigram context), with per-table `generic_candidate_order` learning, unified `3..4`-key prefix completions, and unified dual-table inline radical display.
  - **Continuous Alphanumeric / Underscore / Email / URL Typing & Contextual Post-Digit Punctuation:** Expanded the `BlendedMixed` buffer cap to `64` characters (`BLENDED_TOKEN_MAX_LEN`). Typing `tklau315@gmail.com`, `iphone17`, `keykey_mac`, `www.gov.hk`, `https://keithli.com/KeyKeyWin?v=1`, or out-of-range trailing digits (`gpt4`) extends the raw ASCII token continuously with zero beep and zero full-width corruption while preserving `1..9` candidate selection whenever Chinese candidates are shown. Idle post-digit `.`, `,`, `:` pass through as half-width ASCII (`12:30`, `3.14`, `1,000.50`) via `kk_session_note_passthrough_key` while Chinese prose punctuation (`你好。`) stays full-width.
  - **Dynamic Remaining-Radical Hints & Clean `zx*` `z`-Prefix Rule:** `3..4`-key Cangjie prefix completions now show human-readable remaining radical hints in both vertical (`grmbc (+金) · 倉`) and horizontal (`+金·倉`) candidate bars. Restricted `z`-prefix Cangjie lookup in `BlendedMixed` to `zx*` punctuation without early-returning so Jyutping `za*`/`zi`/`zau`, Cantonese acronyms `zc`/`zd`/`zf`, and English `zero`/`zoom`/`zip` surface cleanly on Page 1.
  - **Context-Aware `#2+` Bigram Ranking:** Added zero-alloc contiguous `prev` bigram scanning (`collect_bigram_scores_after_prev`) to boost secondary `#2+` candidates from `last_committed` context without mutating locked Slot `#1` blind-`Space` determinism or trailing `EN`.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.38.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.38.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.38-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.37...v1.0.38
