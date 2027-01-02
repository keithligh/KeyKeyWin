<div align="center">
  <img src="docs/assets/keykey-logo.png" alt="KeyKey for Windows 11 標誌" width="108" height="108" />
  <h1>KeyKey for Windows 11</h1>
  <p>
    <strong>經典 KeyKey 打字靈魂，為 Windows 11 原生重鑄。</strong><br />
    以<strong>粵語輸入為核心</strong>，同時齊備<strong>12 種繁體中文輸入法</strong>的完整套件：內建連續整句<strong>智慧粵語</strong>、<strong>混合輸入（倉頡＋粵語＋英譯）</strong>、<strong>全輸入法「入英出中／粵」</strong>、<strong>速成／倉頡（3代與5代）</strong>、<strong>五筆畫</strong>、<strong>正統漢語拼音（香港繁體）</strong>、<strong>好打／傳統注音</strong>、檔案總管雙擊即用 <strong><code>.cin</code> 自訂碼表</strong>，以及零外部依賴、完全離線的<strong>純 Rust 引擎</strong>。
  </p>

  <table>
    <tr>
      <td align="center">
        🍎 <strong>同時提供 macOS 與 Ubuntu Linux 原生正式版！</strong> 立即前往 <strong><a href="https://github.com/keithligh/KeyKeyMac">KeyKey for macOS (<code>KeyKeyMac</code>) →</a></strong> &nbsp;|&nbsp; 🐧 <strong><a href="https://github.com/keithligh/KeyKeyLinux">KeyKey for Linux (<code>KeyKeyLinux</code>) →</a></strong><br />
        <sub>Windows 11、macOS（Apple Silicon 與 Intel 通用）及 Ubuntu Linux（IBus + GTK）共用同一套純 Rust 核心、12 種輸入法、<code>.plist</code> 設定與個人詞庫 &nbsp;·&nbsp; 預設配搭 <a href="https://github.com/keithligh/NewYale"><strong>新耶魯 (NewYale)</strong></a> 粵語方案</sub>
      </td>
    </tr>
  </table>

  <p>
    <sub>KeyKeyWin 由 <strong>Keith Li</strong> 創作，歡迎於 <a href="https://www.linkedin.com/in/keithlihk/">LinkedIn</a> 或 <a href="https://keithli.com">keithli.com</a> 追蹤我</sub>
  </p>

  <p>
    <strong>繁體中文</strong> &nbsp;|&nbsp; <a href="README.en.md"><strong>English</strong></a>
  </p>

  <p>
    <a href="https://github.com/keithligh/KeyKeyWin/releases/latest"><img src="docs/assets/badge-release.svg" alt="最新版本 v1.1.4" height="24" /></a>
    <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/badge-star-zh.svg" alt="GitHub: 按 Star 支持專案" height="24" /></a>
    <a href="#下載及安裝"><img src="docs/assets/badge-platform.svg" alt="Windows 11 x64 與 WOW64 x86" height="24" /></a>
    <a href="#內建輸入法與常用快捷鍵"><img src="docs/assets/badge-hk.svg" alt="內建輸入法：粵、鬆、耶、速、倉、筆、拼、注、.cin" height="24" /></a>
    <a href="#核心系統架構"><img src="docs/assets/badge-rust.svg" alt="純 Rust 核心：零外部套件" height="24" /></a>
    <a href="#私隱保障與開源詞庫授權"><img src="docs/assets/badge-privacy.svg" alt="離線輸入法引擎、零追蹤" height="24" /></a>
    <a href="LICENSE.txt"><img src="docs/assets/badge-license.svg" alt="MIT 開源授權" height="24" /></a>
    <a href="README.en.md"><img src="docs/assets/badge-lang-en.svg" alt="README: English" height="24" /></a>
  </p>

  <p>
    <a href="#下載及安裝"><strong>下載及安裝</strong></a> &nbsp;·&nbsp;
    <a href="#熱門功能一覽現已內建"><strong>熱門功能一覽</strong></a> &nbsp;·&nbsp;
    <a href="#內建輸入法與常用快捷鍵"><strong>12 種輸入法與快捷鍵</strong></a> &nbsp;·&nbsp;
    <a href="#macos-與-linux-版本及新耶魯生態"><strong>macOS · Linux 與新耶魯</strong></a> &nbsp;·&nbsp;
    <a href="#支援香港教育標準的正統漢語拼音輸入法">漢語拼音</a> &nbsp;·&nbsp;
    <a href="#初心與理念">初心與理念</a> &nbsp;·&nbsp;
    <a href="#介面預覽">介面預覽</a> &nbsp;·&nbsp;
    <a href="#為何選擇-keykeywin">為何選擇 KeyKeyWin</a> &nbsp;·&nbsp;
    <a href="#核心系統架構">系統架構</a> &nbsp;·&nbsp;
    <a href="#參與貢獻與安全政策">參與貢獻</a> &nbsp;·&nbsp;
    <a href="#從原始碼編譯與測試">從原始碼編譯</a>
  </p>

  <br />
  <img src="docs/assets/hero-showcase.png" alt="KeyKeyWin 原生 Direct2D 介面預覽：浮動語言列、Windows 11 淺色與經典紫黑 10 鍵候選窗、18 分類符號表及耶魯反查提示" width="100%" />
</div>

<br />

---

## 熱門功能一覽（現已內建）

**KeyKey 以粵語輸入為核心，同時亦是一套完整的繁體中文多輸入法套件。** 無論你習慣粵語拼音、速成、倉頡、五筆畫、漢語拼音、注音，還是想在打中文時直接「入英出中」，以下大家最常查詢的功能都已直接內建於 Windows、macOS 與 Linux 三平台共用引擎中：

| 你想找的功能 | 支援情況與開啟位置 |
| :--- | :--- |
| **粵語以外的其他輸入法** | **全部內建（共 12 種 + 無限自訂 `.cin`）：** 除了智慧粵語、鬆馳耶魯、新耶魯，同時原生內建 **速成三代／五代（香港）**、**倉頡三代／五代（香港）**、**五筆畫**（支援 `hspnz`、`wsadz`、`uiojkl` 及 G6 單手數字小鍵盤）、**混合輸入**、**正統漢語拼音（香港繁體）**、**好打注音**、**傳統注音**，以及雙擊即匯入的自訂 `.cin` 碼表。 |
| **入英出中／粵（打英文單字直出中文）** | **全輸入法適用（毋須切換字典）：** 打開 **偏好設定 → 一般**（或 **倉頡／速成**），勾選 **「啟用英譯中／粵候選」**。無論使用 **速成、倉頡、粵語、漢語拼音還是五筆畫**，輸入 `apple`、`forget`、`but`、`lift` 等英文單字時，候選窗會於原有候選後列出「蘋果」、「唔記得」、「但係」、「𨋢」（標註 `· 英譯`），並內建 2,000+ 詞條及 **自訂英譯詞表匯入**。 |
| **混合輸入（倉頡＋粵語＋英譯免切換）** | **內建獨立模式（狀態徽章 `混`）：** 單一模式同時支援 **倉頡三代＋五代雙碼**（含 3–4 碼字根前綴補完提示）、**粵語拼音**、**英譯中／粵**，以及無縫輸入網址、Email 與英數字串（如 `www.gov.hk`、`gpt4`、`12:30`）。 |
| **聯想詞與空白鍵翻頁** | **全輸入法適用：** 內建 **廣東話口語優先（預設）** 與 **傳統書面語** 雙詞庫，並支援 **自訂聯想詞表匯入**；可於 **偏好設定 → 一般 / 倉頡／速成** 勾選 **「按空白鍵翻頁聯想詞（多頁時翻至下一頁）」**（單頁時按空白鍵照常關閉並輸入空白，絕不卡鍵）。 |
| **候選字詞旁顯示粵拼與聲調** | **智慧粵語內建選項：** 於 **偏好設定 → 粵語 → 輸入行為** 勾選 **「候選字詞旁顯示粵拼與聲調（如 `hoeng1 gong2`）」**，跨全部 5 套粵語方案顯示標準香港粵拼及聲調，支援破音字辨別（`行 haang4 / hong4`）與複合詞變調（`阿爸阿媽 aa3 baa4 aa3 maa1`）。 |
| **防誤觸快捷鍵與 Caps Lock 提示** | **寫程式與日常打字零干擾：** `Shift` 切換、`Caps Lock` 切換、`Shift + Space` 全半形、`Ctrl + Alt + S` 繁簡切換與一點通 `` ` `` 預設全部關閉（按需於設定啟用）；當鍵盤 Caps Lock 開啟時，浮動列與工作列會清晰顯示 `[ A ]`。 |

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/guide-english-translation.png" alt="KeyKey 偏好設定：啟用英譯中／粵候選（所有英文字母輸入法適用）" width="100%" /><br />
      <sub><strong>入英出中／粵：</strong>勾選一次即可於速成、倉頡、粵語、漢語拼音、五筆畫等全部英文字母輸入法使用，亦可匯入自訂英譯詞表。</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/guide-associated-phrases.png" alt="KeyKey 偏好設定：啟用聯想詞、詞庫模式與自訂聯想詞表" width="100%" /><br />
      <sub><strong>聯想詞與空白鍵翻頁：</strong>自由切換廣東話口語／傳統書面語詞庫、匯入自訂聯想詞表，並可選用空白鍵多頁翻頁。</sub>
    </td>
  </tr>
</table>

---

## 初心與理念

**KeyKeyWin 源於一份熱愛，並與原生 macOS（Apple Silicon 與 Intel 通用）姊妹版 [`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac) 及 Ubuntu Linux 原生姊妹版 [`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux) 三大桌面平台同行。** 過去近二十年，無數用家鍾愛經典 KeyKey，不是因為它花巧，而是因為它恰如其分：反應迅捷、浮動列清爽自然、候選字排序貼心順手、自訂 `.cin` 碼表隨插即用。我們打造 KeyKeyWin，正是希望把這份熱愛延續到現代。

同時，我們亦希望透過順手自然的粵語輸入法，**守護並傳承粵語「我手寫我口」的書寫藝術**。能夠隨心所欲地打出日常粵語（如 `唔該晒`、`喺邊度`、`屋企`、`傾偈`），是粵語使用者珍貴的語言文化與生活印記。KeyKeyWin 在齊備全套繁體中文輸入法（速成、倉頡、五筆畫、注音與自訂 `.cin`）的基礎上，堅持以粵語輸入為先，讓粵語用家可以毫無阻礙地寫出自己的聲音。

**由零開始的淨室（Clean-Room）重構，並非分支（Fork），為未來二十年而建。** KeyKeyWin 不含任何 2008–2009 年舊版程式碼，亦**不是**舊專案的 Fork 或相容性封裝層。由零外部依賴的純 Rust 語言引擎與 `"KKLM2026"` 零拷貝共享記憶體詞庫，到原生處理程序內 Windows TSF COM 伺服器、每螢幕高 DPI Direct2D/DirectWrite 介面，以及系統原生 `winsqlite3.dll` WAL 詞庫同步，每一個環節均以當代系統工程技術與方法論由零打造，不依賴任何額外執行階段套件，期望它能穩健地陪伴用家走過 Windows 11 以至未來二十年甚至更長遠的各代 Windows 系統。

<p align="center">
  <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/star-banner-zh.svg" alt="請在 GitHub 右上角點按 Star 支持 KeyKeyWin" width="100%" /></a>
</p>

---

## 熟悉手感，粵語優先的全套繁體中文體驗

如果你曾經非常喜歡經典 KeyKey 爽快直接的打字節奏、輕巧浮動語言列與零臃腫介面，又希望在現代 Windows 11 擁有一套以粵語為先、同時齊備速成、倉頡、五筆畫、注音與自訂 `.cin` 的完整繁體中文輸入法，**KeyKeyWin** 正是為你而設。

- **貼近香港日常口語的智慧粵語、鬆馳耶魯與新耶魯：** 支援連續多字詞整句輸入，內建**新耶魯（NewYale，跨習慣融合預設）**、**耶魯粵語（Yale）**、**劉錫祥（Sidney Lau）**、**教院拼音（EduHK）**及**香港粵拼（LSHK Jyutping，最低優先次序）**，並隨附作者 Keith Li 基於耶魯個人持續修訂的碼表**鬆馳耶魯（RelaxHK）**（提供寬鬆拼法容錯，接受多種常見廣東話懶音變體）以及跨習慣單字碼表**新耶魯（NewYale）**（源自獨立開源專案 [`keithligh/NewYale`](https://github.com/keithligh/NewYale)，融合耶魯、劉錫祥、傳統香港人名／地名、教院、廣東拼音並將粵拼排於最後）。智慧粵語在預設**新耶魯（NewYale）**方案下開箱即內建單步日常口語懶音容錯（`n/l`、`ng/∅`、`m/ng`、`gw/g`、`kw/k`、`-n/-ng`、`-t/-k`）；偏好設定內提供選用實驗性**首字母簡拼**（預設停用；如 `mgs → 唔該晒`、`jhy → 張學友`、`gdw／gwdw → 廣東話`，遇有效單音節自動退讓絕不搶字）及嚴格單一標準方案（耶魯、劉錫祥、教院、粵拼，以及新耶魯的雙步進階容錯）之**懶音容錯**開關，並全輸入法支援粵語優先**聯想詞**（`唔 → 該／該晒`、`傾 → 偈`、`搭 → 𨋢`）、可自訂空白鍵送出候選字（預設）或翻頁與自動常用詞頻學習。
- **齊備所有香港與經典 KeyKey 輸入法：** 隨時一鍵切換經典 **速成三代**、**倉頡三代**、**速成五代（香港）**、**倉頡五代（香港）**、**五筆畫**、**正統漢語拼音（香港繁體）**、**好打注音**與**傳統注音**；倉頡與速成預設採用 `BIG5-HKSCS` 常用字集（免除生僻擴展字方格，亦可隨時改為全部 Unicode），完整保留香港繁體標準字形（`裏`、`着`、`羣`、`啓`、`峯`、`污`、`衞`、`綫`、`邨`、`滙`、`恒`、`麪`、`菓`、`鈎`）及香港增補字符集第二平面字元（如 `𨋢`），絕不出現私用區（PUA）亂碼豆腐方格；聯想詞同時提供**廣東話口語優先（預設）**、**傳統書面語**兩種內建詞庫及**自訂聯想詞表**匯入。
- **雙擊即匯入自訂 `.cin` 碼表：** 手上有慣用的 `.cin` 表格（例如 `HK.cin`、粵語形碼或個人速記碼表）？只需於檔案總管直接雙擊檔案（自動支援 UTF-8、UTF-16 及 Big5/CP950），即可立即啟用並自動依最近使用頻率排序候選字。
- **全面原生支援 Windows 11，100% 離線輸入法引擎：** 支援每螢幕獨立 DPI 高清繪製，提供 *Windows 11 自動深淺色（Fluent）* 與懷舊 *經典 KeyKey 紫黑主題*，在 Chrome、Edge、新版記事本、Windows Terminal、WinUI 3、Office、開始功能表以至全螢幕遊戲同樣流暢，**打字全程零聯網、零遙測追蹤、無廣告、無需另裝任何執行階段元件，並與 macOS 版 [`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac) 及 Ubuntu Linux 版 [`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux) 完全互通 `.plist` 設定與個人詞庫**。

---

## 支援香港教育標準的正統「漢語拼音」輸入法

KeyKeyWin 繼續堅持以 **智慧粵語（新耶魯 `NewYale`）** 作為預設輸入法；同時，為方便香港學生、教師、學校及習慣以普通話拼音書寫香港繁體中文的用家，我們在 `v1.0.34` 起隨附獨立的一級繁體中文 **漢語拼音（`HanyuPinyin`，狀態徽章 `拼`）** 輸入法。我們期望以謙卑務實的開源社群力量，為日常課堂練習、功課撰寫與公文輸入多提供一個安靜、準確且完全離線的原生 Windows 11 選擇。

- **嚴格依循《漢語拼音方案》正統拼寫：** 支援單字及 2 至 4 字標準詞語全拼輸入，組字區清晰顯示分節拼音，並支援分段漸進上屏。嚴格區分 `ü`（打 `v`：`nv → 女`、`lv → 綠`、`nve → 虐`、`lve → 略`）與 `u`（`nu`、`lu`），依標準省略 `j/q/x/y` 後的兩點（`ju/qu/xu/yu`），支援隔音符號 `'`（`xi'an → 西安`、`qi'e → 企鵝`），預設支援 `1–9` 直接選字及 `Tab` 即時切換聲調，並可於 **偏好設定 → 拼音／注音** 開啟 **「以數字鍵 1–5 輸入聲調」** 正音練習模式（涵蓋課本「一」「不」變調）。不設簡拼或模糊音捷徑，專心配合標準聲韻母、聲調與繁體字形辨識練習。
- **對齊香港教育課程普通話讀音與香港繁體字形：** 詞庫建基於經 SHA-256 校驗的寬鬆授權開源語料（Unicode 16.0.0 `Unihan.zip` 與 `OpenCC` `HKVariants`），以《通用規範漢字字典》（`kTGHZ2013`）與《普通話異讀詞審音表》為普通話標準讀音基準（如 `laji → 垃圾`、`xingqi → 星期`、`qi'e → 企鵝`、`weifeng → 微風`、`woniu → 蝸牛`、`baokuo → 包括`、`yeti → 液體`），並依香港《常用字字形表》（`kHKGlyph`）與《香港小學學習字詞表》優先呈現香港規範繁體字形（如 `衞生`、`麪包`、`裏面`、`温暖`、`路線`、按讀音區分 `着` 與 `著`，以及 `邨`、`埗`、`鰂`、`八達通`、`課室` 等香港生活詞彙）與香港書面引號「」／『』。
- **開箱即用，與既有 KeyKey 體驗無縫銜接：** 安裝精靈、浮動語言列選單、`Ctrl + \` 切換、「偏好設定 → 拼音／注音」、「反查漢語拼音」（完整顯示一至四聲與輕聲標調）、一點通 `` `p<拼音> `` 反查及「偏好設定 → 詞庫」漢語拼音自訂詞彙管理均已完整整合；完全離線運作，零追蹤、零廣告，可直接部署於個人或校園 Windows 11 電腦。

---

## 下載及安裝

> [!TIP]
> **正在使用 Mac 或 Ubuntu Linux（或跨平台使用）？** 我們亦提供原生 **macOS 通用正式版**（Apple Silicon `arm64` 與 Intel `x86_64`）：**[KeyKey for macOS（`keithligh/KeyKeyMac`）→](https://github.com/keithligh/KeyKeyMac)**（`.pkg` 與 `.dmg`），以及原生 **Ubuntu Linux 正式版**（Ubuntu 22.04 / 24.04 `IBus + GTK`，支援 X11 與 Wayland，`amd64` / `arm64` `.deb`）：**[KeyKey for Linux（`keithligh/KeyKeyLinux`）→](https://github.com/keithligh/KeyKeyLinux)**，三平台 `.plist` 設定與個人詞庫完全互通。

**Windows 11（`x64` 及 `x86`）：** 所有元件打包於單一約 `19.7 MiB` 安裝程式，無需另外下載 VC++ Redistributable 或 `.NET`。

| 安裝檔案 | 說明 | 檔案大小 |
| :--- | :--- | ---: |
| **[`KeyKeyWin-Setup-1.1.4.exe`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Setup-1.1.4.exe)** | **推薦：** 單檔 Windows 11 圖形介面安裝程式（`繁體中文` / `English` / `简体中文`） | `~19.7 MiB` |
| [`KeyKeyWin-Portable-1.1.4-win11.zip`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Portable-1.1.4-win11.zip) | 免安裝壓縮包（內附 PowerShell 安裝／移除腳本） | `~19.2 MiB` |
| [最新版本下載頁（Releases）](https://github.com/keithligh/KeyKeyWin/releases/latest) | 版本更新紀錄與 [`SHA256SUMS.txt`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/SHA256SUMS.txt)（精確檔案大小與 SHA-256 校驗值） | - |

> [!NOTE]
> **Windows on ARM（ARM64 實驗性預覽版 · 非官方支援）：** 我們於 [GitHub Releases（Pre-releases）](https://github.com/keithligh/KeyKeyWin/releases) 提供選用的 **實驗性 ARM64 / ARM64X 預覽版**（標記 `arm64-experimental-v*`）。由於作者並無 Windows ARM64 實體機可供本地測試，此版本**並非官方支援版本，更新頻率亦會低於正式 x64 版本**；標準 Intel / AMD x64 電腦請維持下載正式版。非常歡迎擁有 Snapdragon / ARM64 Windows 11 筆電的朋友與貢獻者於 [Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48) 協助測試及回饋意見！

### 3 步圖形介面安裝（安裝後請重新啟動 Windows）

1. **下載並雙擊 [`KeyKeyWin-Setup-1.1.4.exe`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Setup-1.1.4.exe)** *（由於屬未簽署的開源執行檔，若 Windows SmartScreen 彈出提示，按「**其他資訊**」→「**仍要執行**」即可）*。
2. **一頁完成個人化設定：** 點按「**下一步 &gt;**」，選擇介面語言（`繁體中文`、`简体中文` 或 `English`）、預設主要輸入法（*智慧粵語：新耶魯*、*混合輸入（倉頡＋粵語＋英譯）*、*新耶魯單字 `.cin`*、*智慧粵語：傳統耶魯*、*鬆馳耶魯（RelaxHK）*、*速成三代*、*倉頡三代*、*速成五代（香港）*、*倉頡五代（香港）*、*五筆畫*、*好打注音*、*漢語拼音（普通話繁體）* 或 *智慧粵語：香港粵拼*）及配色風格（*Windows 11 自動深淺色* 或 *經典 KeyKey 紫黑主題*），亦可在精靈內直接預先匯入自訂 `.cin` 檔案，然後按「**立即安裝**」。
3. **完成安裝後請重新啟動 Windows，再於任何位置按 `Win + Space`** 切換至 **KeyKey**。重新啟動可確保所有系統視窗與應用程式完整載入新版 KeyKeyWin 引擎並正常運作。

### 如何更新版本

- **一鍵應用程式內檢查更新：** 點按浮動語言列的 `⚙`（或右鍵點按工作列 KeyKey 圖示）→ **檢查更新...**，或開啟 **偏好設定 → 關於 → 檢查更新**。`KeyKeyPreferences.exe` 會透過 HTTPS 查詢 GitHub Releases，自動核對下載安裝檔的 `SHA256SUMS.txt` 校驗值，再啟動一鍵 **立即升級** 精靈。
- **直接覆蓋升級安裝：** 您亦可直接下載並執行最新版 `KeyKeyWin-Setup-X.Y.Z.exe`，無需先行移除舊版。兩種方式均會 100% 完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、粵語常用詞頻、自訂 `.cin` 碼表及偏好設定；**升級完成後請重新啟動 Windows**，以確保所有應用程式順利載入新版本。

<details>
<summary><strong>免安裝 ZIP、靜默命令列部署與零殘留完整解除安裝</strong></summary>

<br />

- **靜默圖形安裝程式：**
  ```powershell
  .\KeyKeyWin-Setup-1.1.4.exe --quiet
  ```
- **免安裝 ZIP 壓縮包：** 解壓 [`KeyKeyWin-Portable-1.1.4-win11.zip`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Portable-1.1.4-win11.zip) 後雙擊 `Install-KeyKeyWin.cmd`，或於 PowerShell 執行：
  ```powershell
  powershell -ExecutionPolicy Bypass -File KeyKeyWin\Install-KeyKeyWin.ps1
  ```
- **乾淨解除安裝：** 隨時前往 **Windows 11 設定 → 應用程式 → 已安裝的應用程式 → KeyKey for Windows 11**（會開啟 `KeyKeyUninstall.exe`，預設將 `%APPDATA%\KeyKey` 個人詞庫與自訂 `.cin` 表格安全保留於 Medium 完整性層級，亦可勾選一併徹底刪除個人資料及 `%LOCALAPPDATA%\KeyKeyWin\Updates` 更新暫存），或以指令靜默解除安裝：
  ```powershell
  & "$env:ProgramFiles\KeyKeyWin\KeyKeyUninstall.exe" --quiet
  ```

</details>

---

## macOS 與 Linux 版本及新耶魯生態

| 姊妹開源專案 | 平台／定位 | 為何與 KeyKeyWin 完美配搭 |
| :--- | :--- | :--- |
| **[`keithligh/KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)** | **macOS 原生通用姊妹版**（Apple Silicon `arm64` 與 Intel `x86_64` `InputMethodKit` + AppKit） | 同時使用 Mac 電腦，或想推薦給身邊用 Mac 的親友與同事？**[`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)** 是原生 macOS 旗艦姊妹版本（支援 macOS 13 Ventura 或更新版本），共用同一套零外部依賴純 Rust 核心、`"KKLM2026"` 零拷貝詞庫、12 種內建輸入法、`.plist` 偏好設定與 `SmartMandarinUserData.db` SQLite WAL 個人詞庫，在 Windows 11 與 macOS 之間無縫延續相同的打字手感與自訂詞彙。 |
| **[`keithligh/KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)** | **Ubuntu Linux 原生姊妹版**（Ubuntu 22.04 / 24.04 `IBus` + GTK，X11 & Wayland，`amd64` / `arm64` `.deb`） | 同時使用 Ubuntu Linux 工作站或開發機？**[`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)** 是原生 Linux 姊妹版本（提供 `amd64` 與 `arm64` `.deb` 一鍵安裝套件），與 Windows 11 及 macOS 共用同一套純 Rust 核心、`"KKLM2026"` 零拷貝詞庫、12 種內建輸入法、`.plist` 偏好設定與 `SmartMandarinUserData.db` 個人詞庫，三平台體驗一致。 |
| **[`keithligh/NewYale`](https://github.com/keithligh/NewYale)** | **新耶魯（`NewYale`）香港粵語方案及 `.cin` 碼表**（收錄 `27,050` 漢字及 HKSCS） | **[`NewYale`（新耶魯）](https://github.com/keithligh/NewYale)** 是**專為配搭 `KeyKeyWin`、`KeyKeyMac` 與 `KeyKeyLinux` 而淨室研發**的多習慣香港粵語拼音方案，同時驅動連續整句**智慧粵語**（預設方案）及內建 **`NewYale.cin`** 單字碼表的離線動態詞頻學習。無須重新學過一套拼音，亦免打聲調數字 `1–6`，即可自然混用**耶魯拼音**、**香港身份證與街牌英文拼法**（`gwaan`／`kwan`／`guan` 皆可直出 `關`）、**劉錫祥**、**教院**、**廣東**及單步口語**懶音**。 |

---

## 介面預覽

以下所有截圖均直接擷取自 KeyKeyWin 正式編譯的 **Direct2D / DirectWrite** 輸入法介面與 **Per-Monitor DPI V2** 偏好設定程式（`150%`–`200%` 高解析度縮放）。

### 原生螢幕輔助工具與 Windows 11 工作列狀態圖示

<p align="center">
  <img src="docs/assets/tsf-tools-showcase.png" alt="KeyKeyWin 46 鍵螢幕標點符號鍵盤、深色 Fluent 符號表、橫式經典候選窗與 Windows 11 深淺色高 DPI 工作列模式圖示" width="100%" />
</p>

<p align="center">
  <sub><strong>上排：</strong>46 鍵 QWERTY 螢幕標點符號鍵盤（<code>Ctrl + Alt + ,</code>）與深色 Fluent 18 分類符號表（<code>Ctrl + Alt + .</code>） · <strong>中排：</strong>橫式經典候選字列 · <strong>下排：</strong>清晰銳利的 <code>100% / 150% / 200%</code> 深淺色工作列模式徽章（<code>粵 鬆 速 倉 筆 注 A 全 簡</code>）。</sub>
</p>

### 偏好設定與個人化調整（`KeyKeyPreferences.exe`）

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-cantonese.png" alt="KeyKeyPreferences 智慧粵語設定分頁" width="100%" /><br />
      <sub><strong>智慧粵語（<code>粵語</code>）：</strong>切換新耶魯（預設）／耶魯／劉錫祥／教院／粵拼、香港懶音容錯、空白鍵功能與常用詞頻學習設定。</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-cangjie.png" alt="KeyKeyPreferences 倉頡與速成五代及三代設定分頁" width="100%" /><br />
      <sub><strong>倉頡與速成（<code>5代 / 3代</code>）：</strong>獨立管理香港五代與經典三代設定、萬用字元（<code>*</code> / <code>?</code>）、標點樣式及非 Big5 香港字集輸出。</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-generic-cin.png" alt="KeyKeyPreferences 通用形碼與自訂 .cin 碼表管理分頁" width="100%" /><br />
      <sub><strong>通用與自訂 <code>.cin</code> 管理（<code>通用</code>）：</strong>統一管理內建香港形碼模組及一鍵匯入自訂 <code>.cin</code> 表格，支援即時組字與動態字頻調整。</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-appearance.png" alt="KeyKeyPreferences 外觀主題與即時候選字預覽分頁" width="100%" /><br />
      <sub><strong>外觀與即時預覽（<code>外觀</code>）：</strong>自由切換 Windows 11 系統主題與經典 KeyKey 紫黑配色、直／橫式候選窗、自訂色彩與浮動語言列半透明效果。</sub>
    </td>
  </tr>
</table>

---

## 內建輸入法與常用快捷鍵

### 12 種內建輸入法 + 無限擴充自訂 `.cin` 碼表

| 輸入法 | 狀態徽章 | 特色與核心能力 |
| :--- | :---: | :--- |
| **智慧粵語（`SmartCantonese`）** | `粵` | 連續多音節 Viterbi 引擎，支援**新耶魯（NewYale，跨習慣融合預設）**、**耶魯粵語**（原生支援低調 `-h` 如 `yaht → 日`、`mh → 唔`、`haih → 係`，以及字母標調 `v/x/q` 與可選數字聲調 `1–6`）、**劉錫祥**、**教院拼音**及**香港粵拼（LSHK Jyutping，最低優先次序）**；預設**新耶魯**內建單步口語懶音容錯，並提供選用**候選字詞旁顯示粵拼與聲調**（`hoeng1 gong2`、`阿爸阿媽 aa3 baa4 aa3 maa1`、破音字 `行 haang4 / hong4`）、**首字母簡拼／混拼**、**英譯中／粵**、每鍵即時 `1–9, 0` 選字、由左至右漸進選詞，以及全輸入法雙模式聯想詞（支援空白鍵翻頁與自訂詞表）。 |
| **混合輸入（`BlendedMixed`）** | `混` | 免切中英一站式混打：**倉頡三代＋五代雙碼優先合併**（含精準碼後 3–4 碼前綴補完與剩餘字根提示如 `喿 (+木)`）＋ **粵語口語** ＋ **英譯中／粵** ＋ **URL／Email／英數字串原樣直出**（`www.gov.hk`、`gpt4`、`12:30`），毋須頻繁切換輸入法或中英文狀態。 |
| **鬆馳耶魯（`RelaxHK`）** | `鬆` | 作者 Keith Li 基於耶魯個人持續修訂的 `.cin` 碼表（`DataTables/Relaxhk.cin`，共 11,671 筆字根對照），提供寬鬆拼法容錯並接受多種常見廣東話懶音變體，支援即時選字、空白鍵翻頁與常用字置頂（MRU）。 |
| **新耶魯（`NewYale`）** | `耶` | 內建跨習慣香港粵語單字 `.cin` 碼表（`DataTables/NewYale.cin`，源自 [`keithligh/NewYale`](https://github.com/keithligh/NewYale)，共 179,651 筆對照／2,488 鍵／27,050 字），融合耶魯、劉錫祥、傳統香港人名／地名、教院、廣東拼音（粵拼排最後）並具單步懶音容錯，支援即時選字、空白鍵翻頁與動態常用字學習。 |
| **速成三代** | `速` | 經典 KeyKey 速成三代（預設排於五代之前，預設 `BIG5-HKSCS` 字集免除生僻字方格），經精選字表 NFC 正規化去重，徹底清除 PUA 亂碼豆腐字，並具備獨立的 `3代` 偏好設定。 |
| **倉頡三代** | `倉` | 經典 KeyKey 倉頡三代（預設 `BIG5-HKSCS` 字集，完整涵蓋 98.8% HKSCS 香港字），保留傳統首選次序（`dlwv → 樓`、`mwyl → 面`、`hi → 么/鬼`、`oinr → 含`），零 PUA 亂碼字。 |
| **速成五代（香港）** | `速` | 正宗香港五代速成，預設開啟常用字置頂動態排序與 `BIG5-HKSCS` 字集，`z*` 鍵位保留經典標點優先排序，完整覆蓋香港標準字形與 HKSCS 字元。 |
| **倉頡五代（香港）** | `倉` | 香港倉頡五代碼表，保留香港標準寫法（`裏`、`着`、`羣`、`啓`、`邨`、`滙`、`恒`、`麪`），並支援 `<首碼>*<尾碼>` 配對萬用字元優先排序。 |
| **五筆畫** | `筆` | 同時支援標準 `hspnz`、香港粵語順手鍵位 `wsadz` 及左手／右手六碼 `jklui`／`uiojkl`（`o`/`l` 為 `*` 萬用字元）鍵位，並可於**偏好設定 → 通用 → 五筆畫**選用 G6 數字小鍵盤單手模式（`78945 = 一丨丿丶乛`、`6 = *`、`.` 刪筆／返回、`0` 鎖定 `1–9` 選字、`+ / -` 翻頁）。 |
| **漢語拼音（`HanyuPinyin`）** | `拼` | 支援香港教育標準的正統普通話繁體漢語拼音（全拼單字及 2–4 字標準詞語），嚴格 `ü → v`（`nv`/`lv`/`nve`/`lve`）與 `'` 隔音符號，以《通用規範漢字字典》與香港《常用字字形表》為讀音及字形基準，支援 `Tab` 切換聲調、可選 `1–5` 數字聲調練習模式、反查漢語拼音及詞庫自訂詞管理。 |
| **好打注音（`SmartMandarin`）** | `注` | 連續整句繁體注音 Viterbi 引擎，採用 2026 McBopomofo + OpenFormosa 語料並內建 `BopomofoCorrection` 簡拼糾錯。 |
| **傳統注音（`TraditionalMandarin`）** | `注` | 經典逐字注音模式，提供獨立鍵盤排列與可選 Big5 字集篩選。 |
| **自訂 `.cin` 碼表** | `泛` | 檔案總管雙擊或拖放匯入 UTF-8、UTF-16 或 Big5/CP950 `.cin` 表格（如 `HK.cin`），支援即時組字、`1–9, 0` 選字鍵回退、`%keep_key_case`、HKSCS 第二平面字元（`𨋢`）與累積詞頻排序。 |

### 日常常用快捷鍵

| 快捷鍵 | 功能說明 |
| :--- | :--- |
| `Win + Space` | 將 Windows 輸入語言切換至 **KeyKey** |
| `Shift` *（單擊，選用）* 或 `Caps Lock` *（選用）* | 切換中文／英文模式 *（預設停用，避免干擾 PyCharm 連按兩下 `Shift` 等 IDE 快捷鍵；可於「偏好設定 → 一般」啟用）* |
| `Ctrl + \` | 循環切換已啟用的 KeyKey 輸入法模組 |
| `1–9, 0` | 每次按鍵即時以 10 鍵數字直接選取候選字詞 |
| `Space` | 直接送出首選／反白候選字 *（預設）* 或翻到下一頁候選字 *（可於「偏好設定 → 粵語」自訂）* |
| `Ctrl + 2..6` 或 `Shift + ←/→` + `Enter` | 打字途中即時儲存個人粵語自訂詞彙 |
| `Tab` | 粵語輸入時手動斷詞分節 |
| `Ctrl + Alt + .` | 開啟 18 分類 **符號與常用文字選擇器** |
| `Ctrl + Alt + ,` | 開啟 46 鍵 **螢幕標點符號鍵盤** |
| `Shift + Space` *（選用）* | 切換全形／半形輸出 *（預設停用，防快速連打誤觸；可於「偏好設定 → 一般」啟用，或點按浮動列 `[半]`／`[全]`）* |
| `Ctrl + Alt + S` *（選用）* | 選用全域快捷鍵：切換繁體／簡體中文輸出（`OpenCC` 繁轉簡；預設停用，不在英文及 `.cin` 模式下全域攔截 IDE 快捷鍵，浮動列 `[繁]`／`[簡]` 隨時可按） |
| `Ctrl + Alt + G` *（選用）* | 選用快捷鍵：重複輸出上一次送出的文字 *（預設停用）* |
| `Ctrl + 9` | 呼叫即時 **數學運算器（Evaluator）** |
| `` ` `` *（選用）* | 選用 **一點通（One-Key）** 選單 *（預設停用，確保反引號絕不干擾寫程式或 Markdown）* |

---

## 為何選擇 KeyKeyWin

**KeyKeyWin** 是**由零編寫的淨室架構（Clean-Room Build），並非舊版分支（Fork）**，亦不因遷就跨平台抽象層而犧牲桌面體驗；每個子系統均專為 **Windows 11 與未來各代 Windows** 的長遠穩定運作而設。

| 比較項目 | 2009 舊版 KeyKey／傳統封裝 | KeyKeyWin（`v1.1.4`，2026） |
| :--- | :--- | :--- |
| **語言核心引擎** | C++98 原始指標、2009 SQLite `3.6.11` 與 2007 Expat `2.0.1` | 純 Rust `EngineRust/`，**零外部 Cargo 套件**，靜態連結 CRT（`/MT`、`+crt-static`，**免裝 VC++ 執行階段**） |
| **詞庫記憶體佔用** | 每鍵查詢 SQLite 或每個程式各自載入獨立複本 | **`KKLM2026`（`KeyKeyLexicon.klm`，約 `45.3 MiB`）** 零拷貝 `MapViewOfFile` 跨所有 `x64` 與 `WOW64` 程式共享實體記憶體（約 `19.7 MiB` 安裝包） |
| **個人詞庫同步** | 跨處理程序 `BaseIMEServer.exe` RPC（於 AppContainer / UIPI 失效） | 直接連結 Windows 11 內建 **`winsqlite3.dll`（WAL 模式）**，以 `data_version` 版本號實現跨程式無鎖即時同步 |
| **粵語與香港支援** | 僅支援簡單 `.cin` 查表或偏重台灣注音 | **連續智慧粵語 Viterbi 引擎**（新耶魯預設／耶魯／劉錫祥／教院／粵拼排最後）+ Keith Li **鬆馳耶魯（RelaxHK）** + 跨習慣 **新耶魯（NewYale）** + 精修香港 **速成／倉頡 `3代` 與 `5代`** + 正統 **漢語拼音（香港繁體）** + HKSCS 第二平面 |
| **Windows 11 原生體驗** | 舊式 IMM32 `.ime` 與 `.NET 2.0` 視窗 | 原生處理程序內 `x64` + `x86` **TSF（`IMMERSIVESUPPORT`）**、每螢幕 DPI **Direct2D/DirectWrite** 與全螢幕 UILess 支援 |
| **授權與詞庫來源** | 難以稽核的舊式二進位資料庫或混合 Copyleft／非商用語料 | **MIT 開源授權**；**27 個經 SHA-256 校驗的寬鬆授權上游資料集** + 內嵌 WHATWG HKSCS-2016（`CC0-1.0`）+ Keith Li `DataTables/Relaxhk.cin`（`MIT`）與 `DataTables/NewYale.cin`（`MIT`／`CC-BY-4.0`）（零 `BSD-3-Clause`、零 `GPL`/`LGPL`/`NC`） |
| **版本更新與升級** | 2009 年起停止維護；需手動移除再重裝 | **使用者主動觸發的 SHA-256 校驗內建更新器** + 一鍵覆蓋升級，100% 保留 `%APPDATA%\KeyKey` 個人資料（安裝／升級後重新啟動 Windows） |

<details>
<summary><strong>為何 2009 年原版 KeyKey 無法在 Windows 11 正常運作？</strong></summary>

<br />

1. **過時的 IMM32 `.ime` 載入器：** 現代 Windows 11 應用程式（WinUI 3、UWP、新版記事本、Windows Terminal、Edge/WebView2、開始功能表、搜尋列與設定）一律要求具備 `IMMERSIVESUPPORT` 與 `SYSTRAYSUPPORT` 的 TSF（`ITfTextInputProcessorEx`）輸入法。
2. **失效的跨程序 MS-RPC 與混合 `.NET 2.0` 伺服器（`BaseIMEServer.exe`）：** 舊式 `ncalrpc` 缺乏 AppContainer／Low-IL 存取權限設定，Windows 11 預設不再附帶 `.NET 2.0/3.5`，而 `SendInput` 模擬按鍵亦無法跨越 UIPI 權限邊界。
3. **二十年前的舊核心與靜態詞庫：** 內嵌 2009 年 SQLite `3.6.11`、2007 年 Expat `2.0.1`、C++98 舊模組以及 2008–2009 靜態詞典，無法滿足現代 Windows 11 安全性與當代香港粵語及繁體中文詞彙需求。

</details>

---

## 核心系統架構

<p align="center">
  <img src="docs/assets/architecture-overview.svg" alt="KeyKeyWin 系統架構圖：編譯期 27 個寬鬆授權語料建置流程與 Windows 11 零拷貝處理程序內 TSF + Rust 執行架構" width="100%" />
</p>

### 1. 零外部套件純 Rust 語言核心（`EngineRust/`）
以全新編寫的記憶體安全純 Rust 引擎（`keykey_engine.lib`）取代舊式 C++98 語言引擎、SQLite `3.6.11` 與 Expat `2.0.1`，[`EngineRust/Cargo.toml`](EngineRust/Cargo.toml) 宣告**零個外部 crate 依賴**。編譯期採用靜態 MSVC CRT（`+crt-static` / `/MT`），杜絕供應鏈膨脹並確保在全新 Windows 11 系統上零 `VC++ Redistributable` 依賴，透過精簡 C ABI 與原生 C++17 TSF COM 介面層銜接。

### 2. 跨程式共享實體記憶體詞庫（`KeyKeyLexicon.klm`，`"KKLM2026"` v2）
`KeyKeyLexicon.klm`（`"KKLM2026"` v2，約 `45.2 MiB`）是從零設計的 **2026 原創 11 區段二進位格式**（`EngineRust/src/klm.rs`），透過 Win32 `CreateFileMappingW` / `MapViewOfFile` 以唯讀方式映射至記憶體，配合邊界檢查小端序切片讀取與 FNV-1a 完整性校驗。Windows 11 會自動將唯讀映射頁在所有已開啟的 64 位元與 32 位元 WOW64 程式之間共享**同一份實體 RAM**，實現低於 1 毫秒冷啟動（同時保留唯讀 `KeyKey.db` SQLite 兼容回退機制）。

### 3. Windows 11 內建 SQLite WAL 與跨程式即時同步
個人詞庫學習與動態候選字頻率直接連結 Windows 11 系統內建並由 OS 維護的 `winsqlite3.dll`，採用 `PRAGMA journal_mode=WAL` 及 `user_db_meta.data_version` 版本協調機制。在 `KeyKeyPreferences.exe`（`KeyKeyPhraseHelper.dll`）編輯詞庫或在任何視窗習得的常用詞，都會即時同步至其他進行中的應用程式，無需重啟或擔心檔案鎖定；資料存放於經 SID 解析的 Roaming `%APPDATA%\KeyKey`，妥善隔離 Desktop 與 AppContainer 權限（Low-IL / Medium-IL）。

### 4. 原生 Windows 11 TSF COM 伺服器與升級機制
- **雙架構處理程序內 COM（`KeyKeyTSF64.dll` 與 `KeyKeyTSF32.dll`）：** 註冊 Windows 11 通用繁體中文 `0x0404` 設定檔（`bEnabledByDefault = FALSE`），並以加法模式透過 `input.dll!InstallLayoutOrTip` 啟用（清除 KeyKey 自身的舊版 `0x0C04` 設定檔；當 `zh-Hant-HK` 下沒有其他 `0C04:` 輸入法時寫入 `TransientLangId = 0x0404`，否則保留原值），完整共存 Windows 內置速成／倉頡與魔改 XP 舊速成；同時實作 `IMMERSIVESUPPORT`、`SYSTRAYSUPPORT`、`UIELEMENTENABLED`、`INPUTMODECOMPARTMENT`、`COMLESS`、`DISPLAYATTRIBUTEPROVIDER` 與宿主視窗 Z-Band 繼承，確保在 UWP 與 Windows 搜尋列（winbar）正常顯示輸入欄與選字窗。
- **Direct2D + DirectWrite 每螢幕 DPI 介面與輕量 UWP 介面助手（`KeyKeyUIHost.exe`）：** 全部六個彈出視窗（`FloatingBarWindow`、`InputBufferWindow`、`CandidateWindow`、`PunctuationKeyboardWindow`、`SymbolWindow`、`NotifyWindow`）統一採用 `ID2D1DCRenderTarget` + 32-bpp DIB + `BitBlt` 軟體繪製管線（支援 `zh-HK` 字形塑形與 HKSCS 第二平面回退），確保 Windows 搜尋列等 LPAC 介面實色顯示；遇上受限於 Band-15／DWM 遮蔽的桌面 UWP 應用程式（例如 Microsoft Store）時，動態交由輕量（約 408 KiB）、完全離線的中權限 `KeyKeyUIHost.exe` 介面助手繪製（零 Rust、SQLite 與網路函式庫），並保留全螢幕 UILess 應用程式使用的 `ITfCandidateListUIElement`。
- **Chromium 零 `SetText` 翻頁與並存升級機制：** 空白鍵純翻頁絕不在 Chromium `TSFTextStore` 內重複寫入 `ITfRange::SetText`。升級安裝會寫入全新的並存 `runtime-<stamp>` 目錄以避免檔案鎖定錯誤，於短暫喚醒視窗執行緒後呼叫 `ITfInputProcessorProfileMgr::ReleaseInputProcessor(..., TF_RIP_FLAG_FREEUNUSEDLIBRARIES)`，並重新啟動 `KeyKeyUIHost.exe`（內建 `UiHostProtocol` v1／v2 向下相容，確保重開機前 UWP 選字窗仍正常運作）。新開啟的應用程式會立即載入新版引擎，而 `KeyKeySetup.exe` 亦會列出仍持有舊版處理程序內 TSF DLL 的已開啟程式，提醒關閉重開該程式或重新啟動 Windows。
- **離線 TSF 防火牆與 SHA-256 校驗手動更新器：** `KeyKeyTSF64.dll`、`KeyKeyTSF32.dll`、`KeyKeyPhraseHelper.dll` 與 `KeyKeyUIHost.exe` 維持零網路函式庫匯入；版本檢查僅於使用者在 `KeyKeyPreferences.exe` 主動點按時透過 HTTPS 執行，具備嚴格 GitHub 重新導向白名單、`SHA256SUMS.txt` 與 GitHub API 雙重雜湊驗證、ACL 保護的 `%LOCALAPPDATA%\KeyKeyWin\Updates` 暫存目錄，以及 `--upgrade` 一鍵交接 `KeyKeySetup.exe`。

---

## 私隱保障與開源詞庫授權

### 私隱承諾
- **輸入法引擎與介面助手 100% 完全離線：** `KeyKeyTSF64.dll`、`KeyKeyTSF32.dll`、`KeyKeyPhraseHelper.dll` 與 `KeyKeyUIHost.exe` 絕不含任何網路程式碼，亦絕不上傳你的任何打字內容或個人詞庫。
- **僅於主動點按時檢查更新：** `KeyKeyPreferences.exe` 於啟動及背景均零聯網，**僅在您主動點按「檢查更新」時**才透過 HTTPS 連線至 GitHub Releases，並於啟動升級前嚴格驗證下載檔的 `SHA256SUMS.txt` 數位校驗值。
- **零遙測、無系統背景服務：** 沒有統計追蹤、沒有自動回報程式、也沒有常駐 Windows 系統服務。唯一的工作階段輔助程式是 `KeyKeyUIHost.exe`（僅約 408 KiB 的純離線中權限 Win32 介面繪製助手，專責為 Band-15 UWP 沙盒程式繪製選字窗，並於解除安裝時完整移除）；所有個人設定皆以清晰可讀的原子 XML `.plist` 與本機 SQLite WAL 儲存於 `%APPDATA%\KeyKey`。

### 可重現的 27 個寬鬆授權語料建置流程（`Tools/BuildDatabase.py`）
每次建置詞庫都會下載並以 SHA-256 校驗來自 **11 個寬鬆開源專案的 27 個上游資料檔**（連同內嵌 WHATWG HKSCS-2016 `CC0-1.0` 字集表與隨附之 `Relaxhk.cin`、`NewYale.cin`，並於 `KeyKeyDbCooker.exe` 內建支援 `--from-source-only` 離線無網建置模式）：

| 上游資料來源 | 檔案數 | 授權條款 | 於 `KeyKeyLexicon.klm` 之用途 |
| :--- | :---: | :---: | :--- |
| `openvanilla/OpenVanilla` | 6 | `MIT` | 經典倉頡三代、速成三代、注音與標點 `.cin` 碼表 |
| `rime/rime-cantonese`（CanCLID） | 2 | `CC-BY-4.0` | 現代香港粵語單字與多字詞彙表 |
| `yuetyam/jyutping` | 2 | `CC0-1.0` | 粵語字頻統計與五筆畫碼表 |
| `Jackchows/Cangjie5` | 1 | `MIT` | 倉頡五代香港字形碼表（`Cangjie5_HK.txt`） |
| `openvanilla/McBopomofo` | 4 | `MIT` | 2026 繁體中文注音詞庫、標準詞彙與字頻語料 |
| `chiakich/ChiaKey-Lexicon`（OpenFormosa CV25） | 1 | `CC0-1.0` / `CC-BY-4.0` | 繁體中文雙詞（Bigram）語言模型資料 |
| `BYVoid/OpenCC` | 5 | `Apache-2.0` | 繁體轉簡體及香港標準異體字詞轉換表（含 `HKVariants.txt` 與 `HKVariantsPhrases.txt`） |
| `fcbond/hkcancor` | 1 | `CC-BY-4.0` | 香港粵語語料庫（口語詞頻與聯想詞） |
| `CTCPC`（via `pycantonese`） | 1 | `CC0-1.0` | 現代香港粵語口語對話語料 |
| `CanCLID/expressions` | 3 | `CC0-1.0` | 香港粵語日常習慣用語與縮寫語料 |
| `Unicode 16.0.0 Unihan` | 1 | `Unicode-3.0` | 正統漢語拼音讀音（`kTGHZ2013`/`kMandarin`/`kHanyuPinlu`）與香港《常用字字形表》（`kHKGlyph`） |
| Keith Li（`DataTables/Relaxhk.cin`） | 1 | `MIT` | 隨附基於耶魯個人修訂的鬆馳耶魯（RelaxHK）`.cin` 碼表，具寬鬆廣東話懶音拼法容錯 |
| Keith Li（[`keithligh/NewYale`](https://github.com/keithligh/NewYale)，`DataTables/NewYale.cin`） | 1 | `MIT` / `CC-BY-4.0` | 隨附新耶魯（NewYale）跨習慣香港粵語 `.cin` 碼表（粵拼最低優先；衍生自 YuetYam `CC0-1.0` 與 Rime Cantonese `CC-BY-4.0`） |

### 淨室架構保證與經實證校驗的授權防火牆
- **100% 淨室 MIT 原始碼（非 Fork）：** `EngineRust/`、`WindowsModern/`、`Packaging/`、`Tools/` 與 `Tests/` 內全部原始碼皆由零編寫並採用 **MIT 授權條款**（[`LICENSE.txt`](LICENSE.txt)）；**零外部 Cargo 套件依賴**、**零第三方執行期 DLL**（僅連結 Windows 系統原生函式庫與靜態 MSVC CRT），且**完全不含任何舊式 `BSD-3-Clause` 原始碼或二進位資料庫（`KeyKeySource.db`）**。
- **27 個寬鬆授權語料逐一校驗：** `KeyKeyDbCooker.exe` 僅讀取 `Tools/BuildDatabase.py` 中以確切 Git Commit SHA／版本與 SHA-256 雜湊值鎖定的 27 個指定上游檔案（絕不以萬用字元掃描目錄，並內建 `--from-source-only` 離線 MIT 回退模式）。全部 11 個上游專案授權（`MIT`、`CC0-1.0`、`CC-BY-4.0`、`Apache-2.0`、`Unicode-3.0`）皆已直接核對其鎖定紀錄之原始授權檔案，完整版權與授權全文已收錄於 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)，並隨原始碼、安裝程式與免安裝壓縮包一併提供。
- **嚴格排除非寬鬆授權來源：** Copyleft（`GPL` / `LGPL`，包括 `CanCLID/rime-cantonese-schemes`、`rime/rime-essay`、`rime/rime-stroke`、`rime/rime-cangjie` 與 `chewing/libchewing-data`）、`ODbL-1.0`（`jyut6ping3.maps.dict.yaml`、`chiaki-tw-homophone-bigram-clean`）、相同方式分享（`CC-BY-SA`）、非商業條款（`words.hk` / `wordshk.txt`、`chiaki-tw-homophone-bigram`、`chiaki-tw-pmi-bigram`）以及舊式 `BSD-3-Clause` 程式碼與二進位詞庫一律**嚴格排除**。

---

## 從原始碼編譯與測試

### 開發環境需求
- Windows 11（或 Windows 10），並已安裝 **Rust**（`x86_64-pc-windows-msvc` 與 `i686-pc-windows-msvc` 目標）、**MSVC 2019+ BuildTools**、**CMake**、**Ninja** 與 **Python 3**（Windows 11 已內建 `.NET Framework 4.8`）。

### 編譯、建置詞庫、測試與打包

```powershell
# 0. 安裝 64 位元與 32 位元 MSVC Rust 編譯目標
rustup target add x86_64-pc-windows-msvc i686-pc-windows-msvc

# 1. 執行純 Rust 語言引擎單元測試
cargo test --manifest-path EngineRust\Cargo.toml

# 2. 設定並編譯 x64 TSF DLL、Rust KeyKeyDbCooker.exe、偏好設定與解除安裝程式
Tools\Build-KeyKeyWin.bat x64

# 3. 下載、以 SHA-256 校驗並建置 KeyKey.db + KeyKeyLexicon.klm 至 build\data
#    （如處於離線環境，可加上 --from-source-only 使用內建 MIT 表格建置）
python Tools\BuildDatabase.py --cooker build-x64\KeyKeyDbCooker.exe --repo-root . --output build\data\Databases\KeyKey.db

# 4. 執行 x64 CTest 完整測試套件（Core、TSF COM/Direct2D、Preferences DPI 自我檢測、解除安裝測試）
ctest --test-dir build-x64 --output-on-failure

# 5. 編譯並測試 x86（Win32 WOW64 支援）
Tools\Build-KeyKeyWin.bat x86
ctest --test-dir build-x86 --output-on-failure

# 6. 打包單檔圖形安裝程式（dist\KeyKeyWin-Setup-1.1.4.exe）、免安裝 ZIP 與 SHA256SUMS.txt
powershell -ExecutionPolicy Bypass -File Packaging\Windows\Stage-Distribution.ps1
```

<details>
<summary><strong>專案目錄結構</strong></summary>

```text
KeyKeyWin/
├── DataTables/        # 隨附 Relaxhk.cin（Keith Li 個人鬆馳耶魯，MIT）與 NewYale.cin（新耶魯，MIT / CC-BY-4.0）
├── EngineRust/        # 純 Rust 輸入法核心（零外部套件）與 KeyKeyDbCooker 詞庫建置器
├── WindowsModern/
│   ├── Core/          # C++17 靜態封裝與 PhraseBridge 輔助 DLL
│   ├── TSF/           # 處理程序內 x64/x86 TSF COM 伺服器與 Direct2D/DirectWrite 介面
│   ├── Preferences/   # .NET 4.8 Per-Monitor DPI V2 偏好設定、詞庫編輯器與 SHA-256 更新器
│   ├── Installer/     # 單檔一鍵升級／安裝精靈與零殘留解除安裝程式
│   └── Resources/     # 高 DPI KeyKey.ico 圖示與資訊清單
├── Tools/             # Build-KeyKeyWin.bat、BuildDatabase.py、GenerateKeyKeyIcon.cs
├── Packaging/         # Windows 安裝包組裝與 PowerShell 安裝／移除腳本
├── Tests/             # KeyKeyCoreTests 與 KeyKeyTsfTests（含 Direct2D WIC 畫面稽核）
└── docs/assets/       # README 截圖、向量徽章與系統架構圖
```

</details>

---

## 支持與推廣

<p align="center">
  <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/badge-star-zh.svg" alt="GitHub: 按 Star 支持專案" height="24" /></a>&nbsp;
  <a href="https://github.com/keithligh/KeyKeyWin/releases"><img src="docs/assets/badge-watch-zh.svg" alt="版本通知: Watch 新版本" height="24" /></a>&nbsp;
  <a href="#初心與理念"><img src="docs/assets/badge-community-zh.svg" alt="文化傳承: 守護粵語 我手寫我口" height="24" /></a>
</p>

如果 KeyKeyWin 讓你重拾當年經典 KeyKey 爽快順手的打字節奏，或者幫助你在 Windows 11 更自在地書寫香港粵語，歡迎在 GitHub 頁面的右上角點按 **Star** 支持這個開源專案。每一顆 Star 都能讓更多粵語與繁體中文用家發現 KeyKeyWin；你亦可以點按 **Watch → Custom → Releases** 追蹤後續版本更新，或隨時於輸入法選單點按「**檢查更新...**」一鍵升級，並分享給身邊懷念 KeyKey 的朋友；同時亦歡迎瀏覽 macOS 原生版本 [`keithligh/KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)、Ubuntu Linux 原生版本 [`keithligh/KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)，以及專為 `KeyKeyWin`、`KeyKeyMac` 與 `KeyKeyLinux` 研發的多習慣香港粵語方案 [`keithligh/NewYale`](https://github.com/keithligh/NewYale)。

---

## 參與貢獻與安全政策

- **三平台共用引擎上游主倉庫（SSOT）：** `KeyKeyWin` 是 Windows、macOS（[`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)）與 Linux（[`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)）共用 Rust 核心（`EngineRust/`、`DataTables/`、`Tools/BuildDatabase.py`）的唯一上游真相來源。歡迎提交錯誤回報、功能討論或 Pull Request 前先參閱 **[`CONTRIBUTING.md`](CONTRIBUTING.md)**（使用 AI Coding Agent 的開發者請同時參閱 **[`AGENTS.md`](AGENTS.md)**）。
- **安全回報與社群準則：** 請參閱 **[`SECURITY.md`](SECURITY.md)**（含發佈校驗與程式碼簽章政策）及 **[`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)**。

---

## 作者

KeyKeyWin 由 **Keith Li** 創作，歡迎於 [LinkedIn](https://www.linkedin.com/in/keithlihk/) 或 [keithli.com](https://keithli.com) 追蹤我。  
<sub>KeyKeyWin created by Keith Li, follow me on <a href="https://www.linkedin.com/in/keithlihk/">LinkedIn</a> or <a href="https://keithli.com">keithli.com</a>.</sub>

KeyKeyWin 以 MIT 開源授權釋出，衷心期望它能陪伴用家與開發者走過未來二十年甚至更長的日子。誠摯歡迎各位開發者研究、改編或 Fork 本專案。若你以此為基礎建立分支或衍生作品，除了依 MIT 條款保留 [`LICENSE.txt`](LICENSE.txt) 外，若能一併保留上述原作者署名，將非常感激。

---

## 授權條款

本專案採用 **MIT 授權條款（MIT License）**（詳見 [`LICENSE.txt`](LICENSE.txt)）。所有 KeyKeyWin 原始碼均以 MIT 授權釋出，所有編譯詞庫均嚴格採用相容的寬鬆授權資料集（`MIT`、`CC0-1.0`、`CC-BY-4.0`、`Apache-2.0`、`Unicode-3.0`；零 `BSD-3-Clause`）；完整上游出處與 SHA-256 校驗紀錄請參閱 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。

<sub>KeyKeyWin 為獨立開發的開源社群專案，與香港特別行政區政府教育局（EDB）及 Yahoo 均無任何隸屬、認可或贊助關係。</sub>
