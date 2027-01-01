## KeyKey for Windows 11 v1.1.5

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **理順粵語輸入法選單定位（消除「智慧粵語」與「新耶魯」重複混淆）：**
  - 「智慧粵語」（預設新耶魯方案，支援連打組詞與 5 套粵語拼音）為主要粵語輸入法；傳統單字 `.cin` 碼表改名為 **「新耶魯（單字碼表）」**，全新安裝時預設隱藏於選單之外，免除新手同時看見兩個新耶魯的困擾。
  - 原先已將「新耶魯」設為主要輸入法的舊版用戶升級後完全保留，且「反查新耶魯」與智慧粵語罕用字支援照常運作；需要純單字碼表時可隨時於「偏好設定 -> 一般設定 -> 輸入法選單管理」重新勾選。
  - 安裝精靈亦同步簡化為 12 項對稱排版，移除重複的單字新耶魯選項。
- **修正混合輸入與漢語拼音空白鍵翻頁，並改為各輸入法獨立設定：**
  - 修正「混合輸入（倉頡＋粵語＋英譯）」與「漢語拼音」先前無法使用「空白鍵翻到下一頁候選字」的問題。
  - 「智慧粵語」（粵語分頁）、「混合輸入」（倉頡／速成分頁）與「漢語拼音」（拼音／注音分頁）各自擁有獨立的「空白鍵功能（送出首選／翻到下一頁）」設定，互不干擾；「智慧粵語」維持既有翻頁焦點與 Enter 確認行為，而「混合輸入」與「漢語拼音」設為翻頁時，多頁候選清單按空白鍵翻至下一頁，單頁候選與英文詞組（如 `hqi -> 我`、`v1.1`）仍可按空白鍵直接送出，不會卡住。
- **精簡偏好設定介面（單一設定歸屬，去除重複控制項）：**
  - 「聯想詞」與「英譯中／粵」統一保留於「偏好設定 -> 一般設定」，移除「倉頡／速成」分頁內重複的 6 組鏡像選項，並於該頁底部提供一鍵跳轉連結，版面更清爽直覺。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.1.5.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Clearer Cantonese IME Lineup (No More Duplicate "NewYale" Confusion):**
  - `Smart Cantonese` (defaulting to NewYale with continuous phrase composition and 5 Cantonese romanization schemes) is the primary Cantonese IME. The legacy single-character `.cin` table is now clearly labeled **"NewYale (Single-Char Table)"** and hidden from the switcher menu by default on fresh installs.
  - Existing users whose primary IME is `Generic-NewYale-cin` are preserved seamlessly on upgrade, Reverse Lookup (`NewYale`) and `Smart Cantonese` rare-character fallback stay 100% intact, and anyone who wants the standalone single-character table can re-enable it anytime in **Preferences -> General -> Module Management**.
  - The First-Run Setup Wizard is also streamlined to a clean 6x2 grid without the duplicate single-char NewYale radio button.
- **Independent Per-IME Spacebar Paging for Cantonese, Mixed Input & Hanyu Pinyin:**
  - Fixed `Mixed Input (Cangjie + Cantonese + EN)` and `Hanyu Pinyin` lacking **"Next candidate page"** support on `Space`.
  - `Smart Cantonese` (**Cantonese** tab), `Mixed Input` (**Cangjie / Quick** tab), and `Hanyu Pinyin` (**Pinyin / Phonetic** tab) each have their own independent **Space Key** setting (default: send candidate #1; optional: next candidate page). `Smart Cantonese` keeps its existing Next-Page focus/Enter behavior, while `Mixed Input` and `Hanyu Pinyin` cycle pages on multi-page lists and still commit single-page lists (such as `hqi -> 我` and `v1.1`) on `Space` without stalling.
- **Streamlined Preferences UI (Single Home per Setting):**
  - Consolidated **Associated Phrases** and **English Translation** exclusively under **Preferences -> General**, removing the 6 duplicated mirror controls from **Cangjie / Quick** and replacing them with a clean one-click jump link at the bottom of the tab.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.1.5.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.1.5.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.1.5-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.1.5.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.1.5-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
