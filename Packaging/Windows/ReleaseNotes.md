## KeyKey for Windows 11 v1.0.27

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **倉頡三代／速成三代躍升主選單首位（保留五代香港選用）：**
  - 將主流港澳台用戶熟悉的 **「速成三代」** 與 **「倉頡三代」**（與 Windows 內建倉頡／速成相容，如 `樓 = DLWV`、`面 = MWYL`）排列於 **「速成五代（香港）」** 與 **「倉頡五代（香港）」** 之前，涵蓋語言列／浮動列輸入法清單、偏好設定模組管理、字根反查清單、`倉頡／速成` 分頁預設版本（若現有主要輸入法為五代則維持顯示五代）、安裝精靈與 OneKey 反查回退。
  - **「速成五代（香港）」** 與 **「倉頡五代（香港）」** 維持完整內建與獨立設定檔，升級不覆寫您現有的主要輸入法設定。
- **補齊「速成三代」香港增補字符集（HKSCS）約 1,000 個缺字：**
  - 詞庫編譯器由已清洗的 `倉頡三代` 碼表自動取首尾字根補齊 `速成三代` 原本缺少的香港常用字與第二平面粵字（如 `𨋢 (jt)`、`𠵱 (rv)`、`𡃁 (ru)`、`𥄫 (be)`、`𠮶 (rl)`），全數追加於既有候選字之後（NFC 去重），完全不改變既有速成三代選字順位（如 `hi -> 凡`、`dv -> 樓`、`ml -> 面`）。
- **四套內建倉頡／速成預設採用「Big5 + 香港 HKSCS 常用字集」：**
  - 全新設定的 `倉頡三代`、`速成三代`、`倉頡五代（香港）` 與 `速成五代（香港）` 預設過濾 `UseCharactersSupportedByEncoding = BIG5-HKSCS`，開箱即隱藏系統缺字造成的 `[?]` 生僻擴展區豆腐格，同時完整保留 Big5 與香港 HKSCS 粵字（如 `邨`、`啲`、`着`、`嚟`、`𨋢`）。
  - 用戶仍可隨時於 `偏好設定 -> 倉頡／速成 -> 輸出字元集範圍` 切換回 **「全部 Unicode 字元」** 或 **「僅傳統 Big5 字集」**；已明確儲存「全部 Unicode」的設定檔及所有自訂 `.cin`、粵拼、五筆畫碼表均維持不過濾。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.27.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **Cangjie 3 / Quick 3 Promoted Ahead of Gen 5 HK (Gen 5 HK Retained):**
  - Ordered mainstream Windows-compatible **Quick 3 (`速成三代`)** and **Cangjie 3 (`倉頡三代`)** (e.g., `樓 = DLWV`, `面 = MWYL`) ahead of **Quick 5 (HK)** and **Cangjie 5 (HK)** across the Language Bar / Floating Bar menu, Preferences Module Management, Reverse Lookup list, the **Cangjie / Quick** tab default generation (while keeping Gen 5 selected if your primary IM is Gen 5), the Setup wizard, and OneKey lookup fallback.
  - **Quick 5 (HK)** and **Cangjie 5 (HK)** remain fully available with decoupled per-module settings, and upgrades preserve your existing primary input method untouched.
- **Quick 3 (`Generic-simplex-cin`) HKSCS Parity Backfill (~1,000 HK Characters):**
  - The lexicon cooker now backfills missing single-character Hong Kong HKSCS and Plane-2 Cantonese entries (including `𨋢 (jt)`, `𠵱 (rv)`, `𡃁 (ru)`, `𥄫 (be)`, `𠮶 (rl)`) from cleaned `Generic-cj-cin` by `first + last` radical strictly after existing `simplex-ext.cin` candidates (NFC-deduplicated), achieving 1:1 HKSCS parity with Cangjie 3 without shifting any classic Quick 3 candidate slot (`hi #1 = 凡`, `dv = 樓`, `ml = 面`).
- **Default `Big5 + Hong Kong HKSCS` Character-Set Filter for Built-In Cangjie / Quick:**
  - The 4 built-in Cangjie and Quick modules (`Generic-cj-cin`, `Generic-simplex-cin`, `Generic-cj5-hk-cin`, `Generic-simplex5-hk-cin`) now default `UseCharactersSupportedByEncoding` to `BIG5-HKSCS` out of the box, hiding rare CJK Ext-B..I `[?]` tofu boxes while keeping every Big5 and Hong Kong HKSCS character (`邨`, `啲`, `着`, `嚟`, `𨋢`).
  - Users can switch to **All Unicode Characters** or **Traditional Big5 Only** anytime in **Preferences -> Cangjie / Quick -> Character Set**; explicit saved `All Unicode` overrides (`""`) as well as RelaxHK, NewYale, 5-Stroke, and custom `.cin` tables remain unfiltered.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.27.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.27.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.27-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.26...v1.0.27
