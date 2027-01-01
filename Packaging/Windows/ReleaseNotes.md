## KeyKey for Windows 11 v1.2.1

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **粵語優先預設：智慧粵語三大拼音輔助功能開箱即用：**
  - 全新安裝或尚未設定舊值的用戶，在「智慧粵語」分頁下的 **「懶音容錯」**（`FuzzyLazySounds`）、**「首字母簡拼」**（`EnablePhonologicalAbbreviations`，例如 `mgs -> 唔該晒`、`tst -> 尖沙咀`、`dlc -> 凍檸茶`）及 **「首字母混拼」**（`EnableMixedPhonologicalAbbreviations`，例如 `dunglc -> 凍檸茶`、`gwongdw -> 廣東話`）現改為預設啟用（`true`），首次上手即可享受最流暢的香港粵語拼音體驗。
  - 升級自舊版本的用戶若曾明確取消勾選上述任何一項，原有 `.plist` 個人選擇會完整保留，絕不被覆蓋。
- **粵語與混合輸入排序優化：**
  - 內建輸入法清單與選單順序調整為：**`#1 智慧粵語` -> `#2 混合輸入（倉頡＋粵語＋英譯）` -> `#3 新耶魯（單字碼表）` -> `#4 鬆馳耶魯`**（其後為速成三代、倉頡三代、速成五代、倉頡五代、五筆畫、漢語拼音、好打注音、傳統注音），並同步調整安裝精靈第一步的版面排序；「新耶魯（單字碼表）」維持初次安裝預設隱藏，避免與「智慧粵語」混淆，可隨時於偏好設定勾選開啟。
- **偏好設定分頁更名更清晰：**
  - 偏好設定第二個分頁標題由 **「粵語設定」** 更名為 **「智慧粵語設定」**，清楚界定此頁專屬於智慧粵語引擎的方案、簡拼與連打設定，並統一以單一清單定義內建輸入法排序。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.2.1.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Cantonese-First Defaults: All 3 Smart Cantonese Helpers Enabled Out of the Box:**
  - Under the `Smart Cantonese` Romanization panel, **Fuzzy Cantonese pronunciation** (`FuzzyLazySounds`), **Initial abbreviations** (`EnablePhonologicalAbbreviations`, e.g. `mgs -> 唔該晒`, `tst -> 尖沙咀`, `dlc -> 凍檸茶`), and **Mixed abbreviations** (`EnableMixedPhonologicalAbbreviations`, e.g. `dunglc -> 凍檸茶`, `gwongdw -> 廣東話`) now default to enabled (`true`) for new installations and unset profiles.
  - Existing users upgrading from earlier versions who explicitly unchecked any of these options keep their saved `.plist` preferences untouched.
- **Refined Built-In Input Method Order:**
  - Built-in input methods across the menu, `Ctrl+\` cycle, Preferences, and Setup Wizard are now ordered: **`#1 Smart Cantonese` -> `#2 Mixed (Cangjie + Cantonese + EN)` -> `#3 NewYale (Single-Char Table)` -> `#4 RelaxHK`** (followed by Quick 3, Cangjie 3, Quick 5 HK, Cangjie 5 HK, 5-Stroke, Hanyu Pinyin, Smart Phonetic, Traditional Phonetic). `NewYale (Single-Char Table)` remains suppressed by default on fresh installs unless explicitly enabled in Preferences.
- **Clearer Preferences Labeling:**
  - Renamed the Cantonese preferences tab heading from **Cantonese Settings** to **Smart Cantonese Settings** (`智慧粵語設定` / `智慧粤语设置`) to make clear that its options govern the `Smart Cantonese` engine.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.2.1.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗

- **安裝及一鍵升級程式：** `KeyKeyWin-Setup-1.2.1.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版：** `KeyKeyWin-Portable-1.2.1-win11.zip`
- **SHA-256 校驗碼：** `SHA256SUMS.txt`

### Downloads & Checksums

- **Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.2.1.exe` (Windows 11 x64 + WOW64)
- **Portable Archive:** `KeyKeyWin-Portable-1.2.1-win11.zip`
- **Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
