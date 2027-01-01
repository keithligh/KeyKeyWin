## KeyKey for Windows 11 v1.2.0 (2027 New Year Release)

**2027 新年特別版 · 2027 New Year Release**

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **粵語優先：空白鍵預設翻至下一頁候選字：**
  - 為配合香港粵語多頁同音候選字的日常選字節奏，「智慧粵語」、「混合輸入」及「漢語拼音」的空白鍵預設改為 **「翻到下一頁候選字」**（`UseSpaceAsFirstCandidateSelectionKey = false`，與好打注音、鬆馳耶魯、新耶魯及速成保持一致；單頁候選下「混合輸入」與「漢語拼音」按空白鍵仍直接送出首選，純倉頡亦保留經典單頁空白鍵送出行為）。
  - 升級自舊版本的用戶會完整保留原有個人 `.plist` 設定，不會被覆蓋；如欲改回空白鍵翻頁或空白鍵送出首選，可隨時於偏好設定各輸入法分頁一鍵切換。
- **智慧粵語整句連打大升級（引入真實香港口語詞際二元模型）：**
  - 從現已驗證的香港粵語口語語料（HKCanCor `CC-BY-4.0` 與 CTCPC `CC0-1.0`）直接抽取並校準逾 `20,000` 組真實粵語句子詞際二元組（例如「我 -> 覺得」、「佢 -> 話」、「一 -> 個」、「唔 -> 知」、「都 -> 係」），並全面轉換為現代香港常用粵字（自動按讀音分流 `𡃉 -> 㗎 / 嘅` 及規範 `噉 -> 咁` 等學術用字，零異體洩漏）。
  - 採用以目標字組首選機率為錨點的校準演算法，加強整句長文同音字上下文選字與「混合輸入」第二候選起上下文加權的同時，嚴格保留現有二字詞組完整性（絕不誤拆「我係」、「香港」、「唔知」等常用詞）。
- **英譯中／粵詞庫擴充逾 9 倍（涵蓋逾 18,000 個常用英文詞）：**
  - 補齊一批香港日常生活高頻英譯詞條（如 `gas -> 煤氣／氣體／汽油／石油氣`、`petrol -> 電油`、`mortgage -> 按揭`、`chocolate -> 朱古力`、`aircon -> 冷氣`、`hotpot -> 打邊爐`、`fridge -> 雪櫃`、`plug -> 插蘇` 等）。
  - 引入嚴格寬鬆授權的 Unicode CLDR `release-49-1`（粵語 `yue` 與香港繁體 `zh_Hant_HK`，`Unicode-3.0`）及 Open Multilingual Wordnet（WordNet 3.0、中研院 CWN 與 NTU COW，`WordNet Permissive License`，經 OpenCC 統一轉換為香港教育局標準字形並以本機語料驗證），以四層優先級排序並擴大前綴掃描上限（`48 -> 192`），配合三字粵拼避碰保護，確保不干擾「混合輸入」與「智慧粵語」原有粵語／倉頡首選。
- **安裝程式瘦身（零功能縮水）：**
  - 移除封裝中與 `KeyKeyLexicon.klm` 重複的散裝內建 `.cin` 副本、精簡粵語聲母簡拼索引（`@CI:`）的罕用低頻尾端，並啟用 Rust 體積最佳化（`opt-level = "s"`）與 MSVC 連結器無用碼回收（`/OPT:REF /OPT:ICF`），在擴充詞庫的同時仍將單檔安裝程式縮減至約 `17.7 MiB`（`18.6 MB`），所有完整粵語詞庫、變調音標及內建碼表 100% 完整保留。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.2.0.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Cantonese-First Default: Space Cycles to Next Candidate Page:**
  - Because Hong Kong Cantonese typing frequently spans multiple pages of homophones, `Smart Cantonese`, `Mixed Input`, and `Hanyu Pinyin` now default `Space` to **Next candidate page** (`UseSpaceAsFirstCandidateSelectionKey = false`), aligning with `Smart Phonetic`, `RelaxHK`, `NewYale`, and `Quick 3/5` (`Mixed Input` and `Hanyu Pinyin` still commit `#1` on single-page lists, and classic `Cangjie 3/5` retains its traditional single-page Space commit).
  - Existing users upgrading from earlier versions keep their saved `.plist` preferences untouched and can switch per IME anytime in Preferences.
- **Smarter Whole-Sentence Cantonese Decoding (Real Spoken HK Sentence-Level Bigrams):**
  - Extracts, modernizes, and calibrates over `20,000` real spoken Hong Kong Cantonese word-to-word sentence bigrams directly from our already-pinned permissive corpora (`HKCanCor` `CC-BY-4.0` at 3x weight + `CTCPC` `CC0-1.0` at 1x weight), normalizing academic glyphs into everyday Hong Kong Cantonese orthography (including reading-aware `𡃉 -> 㗎` on `gaa` vs `嘅` on `ge`).
  - Anchors bigram weights to each target reading's top unigram probability so `Smart Cantonese` sentence decoding and `Mixed Input` `#2+` contextual ranking connect naturally across clauses without ever splitting attested two-character phrases.
- **Over 9x Larger English-to-Chinese/Cantonese Translation Dictionary (`@E:`, 18,000+ Words):**
  - Adds curated Hong Kong everyday terms that were previously missing (including `gas -> 煤氣 / 氣體 / 汽油 / 石油氣`, `petrol -> 電油`, `mortgage -> 按揭`, `chocolate -> 朱古力`, `aircon -> 冷氣`, `hotpot -> 打邊爐`, `fridge -> 雪櫃`, `plug -> 插蘇`, and more).
  - Integrates strictly permissive Unicode CLDR `release-49-1` (`yue` + `zh_Hant_HK`, `Unicode-3.0`) and corpus-attested Open Multilingual Wordnet (`WordNet 3.0`, Academia Sinica CWN, and NTU COW under the WordNet Permissive License, normalized to Hong Kong EDB glyphs via OpenCC `Apache-2.0`) in a strict 4-tier hierarchy, raises the `@E:` prefix scan cap (`48 -> 192`), and applies a 3-letter Cantonese syllable guard so everyday Cantonese and Cangjie queries stay collision-free.
- **Leaner Installer Footprint (Zero Feature Loss):**
  - Eliminates duplicate loose built-in `.cin` copies already embedded in `KeyKeyLexicon.klm`, prunes the low-frequency tail of the opt-in Cantonese acronym index (`@CI:`), and enables Rust size optimization (`opt-level = "s"`) plus MSVC dead-code stripping (`/OPT:REF /OPT:ICF`), shrinking the single-file installer to ~`17.7 MiB` (`18.6 MB`) while keeping the full Cantonese vocabulary, changed-tone annotations, and built-in tables 100% intact.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.2.0.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.2.0.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.2.0-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.2.0.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.2.0-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
