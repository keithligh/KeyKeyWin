## KeyKey for Windows 11 v1.0.34

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **全新獨立正統「漢語拼音」（`HanyuPinyin`，圖示「拼」），支援香港教育標準：**
  - 保留 KeyKey 預設 **智慧粵語（新耶魯 `NewYale`）** 不變，同時新增獨立一級繁體中文 **漢語拼音** 輸入法，以開源社群力量為香港學校、師生與日常 Windows 11 用戶提供完全離線、忠實對齊香港教育課程參考標準的正統普通話繁體輸入選擇（KeyKeyWin 為獨立開源專案，與香港教育局及 Yahoo 無隸屬或合作關係）。
  - **嚴格遵循《漢語拼音方案》與香港教育標準：** 支援標準全拼單字及 2 至 4 字標準詞語輸入（組字區顯示清晰分節拼音、候選窗即打即選、支援分段漸進上屏），嚴格遵守 `ü` 打 `v` 規則（`nv` 女、`lv` 綠、`nve` 虐、`lve` 略，與 `nu`/`lu` 嚴格區分；`j/q/x/y` 依規範作 `ju/qu/xu/yu`），支援隔音符號 `'`（`xi'an` 西安、`qi'e` 企鵝），並提供預設 `1–9` 選字加 `Tab` 即時切換聲調，以及可選的「以數字鍵 1–5 輸入聲調」正音練習模式（涵蓋課本「一」「不」變調）。不設簡拼或模糊音捷徑，忠實配合普通話聲韻母與繁體字形辨識教學。
  - **香港教育局普通話讀音與字形規範：** 採用嚴格寬鬆授權開源語料（新增 SHA-256 校驗的 Unicode 16.0.0 `Unihan.zip` `Unicode-3.0` 及 `OpenCC` `HKVariants` `Apache-2.0`），以《通用規範漢字字典》（`kTGHZ2013`）與《普通話異讀詞審音表》為普通話讀音基準（如 `laji` 垃圾、`xingqi` 星期、`qi'e` 企鵝、`weifeng` 微風、`woniu` 蝸牛、`baokuo` 包括、`yeti` 液體），並依 `kHKGlyph` 香港《常用字字形表》與《香港小學學習字詞表》優先輸出香港教育規範字形（如 `衞生`、`麪包`、`裏面`、`温暖`、`路線`、`着火`/`着急`/`着手`/`跟着` 與 `著名` 分用、香港地名 `邨`/`埗`/`鰂` 及社區詞 `八達通`/`課室`）與香港書面引號「」「『』」。
  - **全面銜接反查、一點通、詞庫與偏好設定：** 升級「反查漢語拼音」直接輸出帶完整一至四聲與輕聲標調的普通話讀音（修正舊版漏標第一聲及採用台灣國語讀音的問題）；「一點通」新增 `` `p<拼音> `` 反查；「偏好設定」第 5 分頁整合為 **「拼音／注音」** 並新增漢語拼音選項，「詞庫」新增 **「漢語拼音」** 讀音自動填入與自訂詞彙管理，安裝精靈亦新增漢語拼音選項（維持智慧粵語預設及粵拼排最後）。
- **升級後立即啟用與 TSF 焦點穩定性強化：** 修正互動式安裝／升級完成後若桌面原本停留在英文鍵盤時未自動切換至 KeyKey（`0x0404`）的情況，並在 TSF 接收前景鍵盤焦點或即時按鍵時主動清除殘留的執行緒失焦旗標，同時為非同步 `InputScope` 讀取加入 RAII 釋放保護，避免升級或視窗切換後出現短暫無法彈出候選字窗或維持英文直出的情況。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.34.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表、自訂聯想詞表與偏好設定）。

### English

- **New Standalone Orthodox `Hanyu Pinyin` (`漢語拼音`, badge `拼`) Aligned with Hong Kong Education Standards:**
  - Keeps **Smart Cantonese (`NewYale`)** untouched as KeyKey's default while bundling a first-class, standalone Traditional Chinese **Hanyu Pinyin** input method (`HanyuPinyin`), offered humbly as an offline community open-source option for Hong Kong students, teachers, schools, and everyday Windows 11 users who wish to input Hong Kong Traditional Chinese with orthodox Putonghua Hanyu Pinyin (KeyKeyWin is an independent open-source project and is not affiliated with the Hong Kong EDB or Yahoo).
  - **Strict `Scheme of Hanyu Pinyin` (`《漢語拼音方案》`) Orthodoxy:** Full-syllable input (`全拼`) for both single characters and 2 to 4 syllable dictionary vocabulary with clean segmented Pinyin preedit, live candidate selection, and progressive prefix commit. Enforces strict `v` for `ü` (`nv` 女, `lv` 綠, `nve` 虐, `lve` 略, distinct from `nu`/`lu`, while `j/q/x/y` use standard `ju/qu/xu/yu`), supports `'` syllable separator (`xi'an` 西安, `qi'e` 企鵝), offers direct `1-9` / `Space` selection plus `Tab` live tone cycling by default alongside an opt-in `1-5` numeric tone-drill mode (including EDB textbook `一`/`不` tone sandhi), and deliberately omits initial-only shortcuts or fuzzy-accent crutches so typing reinforces standard initials, finals, tones, and Traditional character recognition.
  - **Putonghua Readings & HK EDB Glyph Fidelity (Strict Permissive Clean-Room Sources):** Adds SHA-256-verified Unicode 16.0.0 `Unihan.zip` (`Unicode-3.0`: `kTGHZ2013`, `kMandarin`, `kHanyuPinlu`, and `kHKGlyph`) and `OpenCC` `HKVariants*` (`Apache-2.0`) to cook disjoint `@P:` / `@PT:` / `@PR:` Putonghua tables with heteronym-safe Taiwan-to-Putonghua disambiguation (`laji` 垃圾, `xingqi` 星期, `qi'e` 企鵝, `weifeng` 微風, `woniu` 蝸牛, `baokuo` 包括, `yeti` 液體), HK EDB standard Traditional forms (`衞生`, `麪包`, `裏面`, `温暖`, `路線` keeping `線`, reading-split `着` vs `著`, plus HK community vocabulary `邨`/`埗`/`鰂`/`八達通`/`課室`), and Hong Kong corner quotation marks (`「 」` / `『 』`).
  - **Full Ecosystem Integration:** Upgrades `ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin` to emit standard Putonghua tone diacritics including Tone 1, adds One-Key `` `p<pinyin> `` lookup, retitles Preferences Tab 5 to **Pinyin / Phonetic** (`拼音／注音`) with dedicated `HanyuPinyin` settings (`com.keykeywin.KeyKey.HanyuPinyin.plist`), adds **Hanyu Pinyin** mode to the User Phrase Editor, and adds `Hanyu Pinyin` to `KeyKeySetup.exe` while keeping Smart Cantonese default and LSHK Jyutping last.
- **Post-Upgrade Activation & TSF Focus Hardening:** Interactive GUI installation and upgrades now reliably activate KeyKey (`0x0404`) even when the desktop was on US English before setup; TSF also clears stale thread-focus-loss flags on foreground key focus and live keystrokes and protects queued async `InputScope` probes with RAII cleanup so dropped sessions cannot leave an editor stuck in English pass-through or delay the candidate window.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.34.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.34.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.34-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.33...v1.0.34
