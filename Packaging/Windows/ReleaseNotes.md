## KeyKey for Windows 11 v1.2.1

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **粵語優先預設：智慧粵語三大拼音輔助功能開箱即用：**
  - 全新安裝或尚未設定舊值的用戶，在「智慧粵語」分頁下的 **「懶音容錯」**（`FuzzyLazySounds`）、**「首字母簡拼」**（`EnablePhonologicalAbbreviations`，例如 `mgs -> 唔該晒`、`tst -> 尖沙咀`、`dlc -> 凍檸茶`）及 **「首字母混拼」**（`EnableMixedPhonologicalAbbreviations`，例如 `dunglc -> 凍檸茶`、`gwongdw -> 廣東話`）現改為預設啟用（`true`），首次上手即可享受最流暢的香港粵語拼音體驗。
  - 升級自舊版本的用戶若曾明確取消勾選上述任何一項，原有 `.plist` 個人選擇會完整保留，絕不被覆蓋。
- **粵語與混合輸入排序優化：**
  - 內建輸入法清單與選單順序調整為：**`#1 智慧粵語` -> `#2 混合輸入（倉頡＋粵語＋英譯）` -> `#3 新耶魯（單字碼表）` -> `#4 鬆馳耶魯`**（其後為速成三代、倉頡三代、速成五代、倉頡五代、五筆畫、漢語拼音、好打注音、傳統注音），並同步調整安裝精靈第一步的版面排序；「新耶魯（單字碼表）」維持初次安裝預設隱藏，避免與「智慧粵語」混淆，可隨時於偏好設定勾選開啟。
- **偏好設定全新 8 分頁人性化介面重整：**
  - 將舊版分散的 9 個分頁（「倉頡／速成」與「通用」重複設定）整合為直覺的 **8 個分頁**（**一般 ｜ 智慧粵語 ｜ 混合與碼表 ｜ 拼音／注音 ｜ 個人詞庫 ｜ 符號常用 ｜ 外觀與提示 ｜ 關於**）：
    - **「一般」分頁：** 將 **「介面語言」** 提升至頂部（免捲動即可切換），將互斥的 Shift／Caps Lock 核取方塊改為單一 **「中／英切換鍵」** 下拉選單，統一停用未啟用時的自訂英譯匯入按鈕並加入 `.txt/.tsv/.csv` 格式提示，快捷鍵衝突時顯示清晰提示訊息。
    - **「智慧粵語」分頁：** 以自然語句重新命名緩衝區與游標選項，啟用數字標調時自動提示與數字選字鍵的互動方式，並附上常用快捷鍵小貼士。
    - **「混合與碼表」分頁：** 以單一主從清單統合 `#2 混合輸入`、粵語單字碼表、倉頡／速成三代與五代、五筆畫及自訂 `.cin`，依目前所選輸入法只顯示相關選項（不再對粵語碼表顯示字根最大長度），並以清晰二選一單選鈕取代互斥核取方塊。
    - **「拼音／注音」分頁：** 頂部新增 **漢語拼音 ｜ 好打注音 ｜ 傳統注音** 切換列，每頁只顯示該引擎專屬選項（零捲動截斷），並提供傳統注音獨立選字鍵設定。
    - **「個人詞庫」與「符號常用」分頁：** 將 **「刪除選取」** 移至頂部工具列並依選取狀態啟用／停用、加入即時儲存說明與輸入框提示文字；「符號常用」對內建唯讀分類與缺少系統詞庫情況提供清晰引導橫幅。
    - **「外觀與提示」分頁：** 改為左右並排佈局讓 **即時候選字預覽** 常駐右側零捲動、簡化色彩選擇列為「預設下拉選單＋調色盤色塊」、集中顯示模式切換提示視窗與浮動列相關開關。
    - **全域底部工具列安全網：** 新增 **「還原預設值...」**（保留語言、個人詞庫、常用文字與自訂 `.cin`）、隨頁可開合的 **「試打區」**、按「套用」時的 **`✓ 已套用`** 即時回饋，以及尚有未儲存變更時的關閉前確認提示。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）一鍵升級，或直接執行 `KeyKeyWin-Setup-1.2.1.exe`（完整保留 `%APPDATA%\KeyKey` 個人詞庫與設定）。

### English

- **Cantonese-First Defaults: All 3 Smart Cantonese Helpers Enabled Out of the Box:**
  - Under the `Smart Cantonese` Romanization panel, **Fuzzy Cantonese pronunciation** (`FuzzyLazySounds`), **Initial abbreviations** (`EnablePhonologicalAbbreviations`, e.g. `mgs -> 唔該晒`, `tst -> 尖沙咀`, `dlc -> 凍檸茶`), and **Mixed abbreviations** (`EnableMixedPhonologicalAbbreviations`, e.g. `dunglc -> 凍檸茶`, `gwongdw -> 廣東話`) now default to enabled (`true`) for new installations and unset profiles.
  - Existing users upgrading from earlier versions who explicitly unchecked any of these options keep their saved `.plist` preferences untouched.
- **Refined Built-In Input Method Order:**
  - Built-in input methods across the menu, `Ctrl+\` cycle, Preferences, and Setup Wizard are now ordered: **`#1 Smart Cantonese` -> `#2 Mixed (Cangjie + Cantonese + EN)` -> `#3 NewYale (Single-Char Table)` -> `#4 RelaxHK`** (followed by Quick 3, Cangjie 3, Quick 5 HK, Cangjie 5 HK, 5-Stroke, Hanyu Pinyin, Smart Phonetic, Traditional Phonetic). `NewYale (Single-Char Table)` remains suppressed by default on fresh installs unless explicitly enabled in Preferences.
- **Redesigned 8-Tab User-Centered Preferences UI:**
  - Consolidated the fragmented 9-tab layout (eliminating duplicate Cangjie/Quick editors and developer `Generic` jargon) into **8 intuitive tabs**: **General | Smart Cantonese | Mixed & Tables | Pinyin / Phonetic | Phrases | Snippets | Appearance | About**:
    - **General:** Promoted **Interface Language** above the fold, unified fighting Shift / Caps Lock checkboxes into one **Chinese/EN Toggle** dropdown, gated Custom English Table buttons consistently with `.txt/.tsv/.csv` format hints, and added an inline notice when `Ctrl+Alt` shortcuts collide.
    - **Smart Cantonese:** Renamed heading to **Smart Cantonese Settings** (`智慧粵語設定`), humanized buffer length and mid-sentence cursor copy, added dynamic guidance when numeric tones `1-6` overlap digit selection keys, and added a concise power-shortcut tip.
    - **Mixed & Tables:** One authoritative master-detail list unifying `#2 Mixed`, Cantonese `.cin` tables, Cangjie/Quick Gen 3 & Gen 5, 5-Stroke, and custom `.cin` tables, showing only contextual controls for the selected table and replacing fighting checkboxes with a clear two-way compose mode radio choice.
    - **Pinyin / Phonetic:** Added a top 3-engine segmented switcher (**Hanyu Pinyin | Smart Phonetic | Traditional Phonetic**) with zero scroll clipping and an independent selection-key dropdown for Traditional Phonetic.
    - **Phrases & Snippets:** Moved **Delete** next to **Edit...** with selection-aware enabling, added immediate-save clarity and input cue banners, and added clear banners on Snippets for read-only built-in categories or missing lexicon diagnostics.
    - **Appearance:** Switched to a side-by-side layout keeping the **Live Preview** sticky beside controls, simplified color rows to two widgets (Preset dropdown + Color Swatch button), moved mode-switch toast here, and gated transparent floating bar on floating bar visibility.
    - **Global Footer Safety Nets:** Added reversible **Restore Defaults...** (preserving language, user phrases, snippets, custom tables, and `.cin` files), a collapsible **Sandbox** drawer usable from any tab, a **`✓ Applied`** feedback pulse, and an unsaved-changes close confirmation dialog.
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
