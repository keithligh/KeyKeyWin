<div align="center">
  <img src="docs/assets/keykey-logo.png" alt="KeyKey for Windows 11 Logo" width="108" height="108" />
  <h1>KeyKey for Windows 11</h1>
  <p>
    <strong>The classic KeyKey typing soul, reborn natively for Windows 11.</strong><br />
    A <strong>Cantonese-first, full 12-mode Traditional Chinese IME suite</strong>: continuous <strong>Smart Cantonese</strong>, <strong>Blended Mixed (Cangjie + Cantonese + English)</strong>, global <strong>English-to-Chinese/Cantonese translation</strong>, <strong>Quick &amp; Cangjie (3代 &amp; 5代)</strong>, <strong>5-Stroke</strong>, <strong>Orthodox Hanyu Pinyin (HK Traditional)</strong>, <strong>Phonetic (注音)</strong>, 1-click <strong><code>.cin</code> import</strong>, and an instant, 100% offline <strong>pure-Rust</strong> engine.
  </p>

  <table>
    <tr>
      <td align="center">
        🍎 <strong>Also Available for macOS &amp; Ubuntu Linux!</strong> Get <strong><a href="https://github.com/keithligh/KeyKeyMac">KeyKey for macOS (<code>KeyKeyMac</code>) →</a></strong> &nbsp;|&nbsp; 🐧 <strong><a href="https://github.com/keithligh/KeyKeyLinux">KeyKey for Linux (<code>KeyKeyLinux</code>) →</a></strong><br />
        <sub>Same pure-Rust engine, 12 input methods, <code>.plist</code> settings &amp; user phrase database across Windows 11, Universal macOS, and Ubuntu Linux (IBus + GTK) &nbsp;·&nbsp; Powered by <a href="https://github.com/keithligh/NewYale"><strong>NewYale (新耶魯)</strong></a></sub>
      </td>
    </tr>
  </table>

  <p>
    <sub>KeyKeyWin created by <strong>Keith Li</strong>, follow me on <a href="https://www.linkedin.com/in/keithlihk/">LinkedIn</a> or <a href="https://keithli.com">keithli.com</a></sub>
  </p>

  <p>
    <a href="README.md"><strong>繁體中文</strong></a> &nbsp;|&nbsp; <strong>English</strong>
  </p>

  <p>
    <a href="https://github.com/keithligh/KeyKeyWin/releases/latest"><img src="docs/assets/badge-release.svg" alt="Release v1.1.4" height="24" /></a>
    <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/badge-star-en.svg" alt="GitHub: Star This Project" height="24" /></a>
    <a href="#download-and-install"><img src="docs/assets/badge-platform.svg" alt="Windows 11 x64 and WOW64 x86" height="24" /></a>
    <a href="#input-methods-and-everyday-shortcuts"><img src="docs/assets/badge-hk.svg" alt="Input Methods: Cantonese, Quick, Cangjie, 5-Stroke, Hanyu Pinyin, Phonetic, .cin" height="24" /></a>
    <a href="#under-the-hood-systems-architecture"><img src="docs/assets/badge-rust.svg" alt="Core Engine: Pure Rust, 0 Crates" height="24" /></a>
    <a href="#privacy-and-clean-room-mit-licensing"><img src="docs/assets/badge-privacy.svg" alt="Privacy: Offline IME, 0 Telemetry" height="24" /></a>
    <a href="LICENSE.txt"><img src="docs/assets/badge-license.svg" alt="License: MIT" height="24" /></a>
    <a href="README.md"><img src="docs/assets/badge-lang-zh.svg" alt="README: 繁體中文" height="24" /></a>
  </p>

  <p>
    <a href="#download-and-install"><strong>Download &amp; Install</strong></a> &nbsp;·&nbsp;
    <a href="#already-built-in-popular-features-at-a-glance"><strong>Features at a Glance</strong></a> &nbsp;·&nbsp;
    <a href="#input-methods-and-everyday-shortcuts"><strong>12 Input Methods</strong></a> &nbsp;·&nbsp;
    <a href="#macos-linux-and-newyale-ecosystem"><strong>macOS · Linux &amp; NewYale</strong></a> &nbsp;·&nbsp;
    <a href="#orthodox-hanyu-pinyin-aligned-with-hong-kong-education-standards">Hanyu Pinyin</a> &nbsp;·&nbsp;
    <a href="#our-story">Our Story</a> &nbsp;·&nbsp;
    <a href="#visual-tour">Visual Tour</a> &nbsp;·&nbsp;
    <a href="#why-keykeywin-stands-apart">Why KeyKeyWin</a> &nbsp;·&nbsp;
    <a href="#under-the-hood-systems-architecture">Architecture</a> &nbsp;·&nbsp;
    <a href="#contributing--security">Contributing</a> &nbsp;·&nbsp;
    <a href="#building-and-testing-from-source">Build</a>
  </p>

  <br />
  <img src="docs/assets/hero-showcase.png" alt="KeyKeyWin Native Direct2D UI Showcase: Floating Language Bars, Smart Cantonese Fluent Light & Classic Purple 10-Key Candidates, 18-Category Symbol Picker, and Yale Reverse Lookup" width="100%" />
</div>

<br />

---

## Already Built In: Popular Features at a Glance

**KeyKey is Cantonese-focused, while also shipping as a complete multi-IME Traditional Chinese suite.** Whether you type Cantonese, Quick, Cangjie, 5-Stroke, Hanyu Pinyin, Bopomofo, custom `.cin` tables, or want inline English-to-Chinese lookup without leaving your editor, the most requested features are already built into the shared Windows, macOS, and Linux engine:

| Looking for... | Already Supported & Where to Enable |
| :--- | :--- |
| **Non-Cantonese Traditional Chinese IMEs** | **12 built-in modes + unlimited custom `.cin`:** Alongside Smart Cantonese, RelaxHK, and NewYale, KeyKey natively includes **Quick 3 &amp; Quick 5 (HK)**, **Cangjie 3 &amp; Cangjie 5 (HK)**, **5-Stroke** (`hspnz`, `wsadz`, `uiojkl`, plus one-handed G6 Numpad mode), **Blended Mixed**, **Orthodox Hanyu Pinyin (HK Traditional)**, **Smart Phonetic**, **Traditional Phonetic**, and double-click `.cin` import. |
| **Type English, Output Chinese (`入英出中／粵`)** | **Works across all Latin-key IMEs (no external dictionary needed):** Open **Preferences → General** (or **Cangjie &amp; Quick**) and check **"Enable English-to-Cantonese/Chinese translation"**. Works in **Quick, Cangjie, Cantonese, Hanyu Pinyin, and 5-Stroke** — typing `apple`, `forget`, `but`, or `lift` appends `蘋果`, `唔記得`, `但係`, or `𨋢` (`· 英譯`) behind native matches, with 2,000+ built-in entries plus **custom English word-table import**. |
| **Blended Mixed Input (Cangjie + Cantonese + English)** | **Dedicated built-in mode (badge `混`):** Type **dual-code Cangjie 3 + 5** (with post-exact 3–4 key prefix completions and remaining-radical hints like `喿 (+木)`), **spoken Cantonese**, **English translations**, and seamless ASCII URLs/emails/tokens (`www.gov.hk`, `gpt4`, `12:30`) without switching modes. |
| **Associated Phrases &amp; Spacebar Page-Cycling** | **Available across all input methods:** Includes both **Cantonese Everyday (default)** and **Traditional Written Chinese** lexicons plus **custom phrase-table import**, and an opt-in **"Space cycles associated phrase pages (multi-page)"** checkbox in **Preferences → General / Cangjie &amp; Quick** (single-page popups still dismiss and pass `Space` through cleanly). |
| **Inline Cantonese Jyutping + Tone Annotations** | **Built into Smart Cantonese:** Enable **"Show Cantonese Jyutping + tone next to candidates (e.g. hoeng1 gong2)"** in **Preferences → Cantonese → Typing** to display canonical LSHK Jyutping with tone digits across all 5 Cantonese input schemes, including homograph disambiguation (`行 haang4 / hong4`) and compound changed tones (`阿爸阿媽 aa3 baa4 aa3 maa1`). |
| **Conflict-Free Shortcuts &amp; Caps Lock `[ A ]` Indicator** | **Built for coding and everyday typing:** `Shift` toggle, `Caps Lock` toggle, `Shift + Space` full-width, `Ctrl + Alt + S` TC/SC toggle, and One-Key `` ` `` all default OFF so they never hijack IDE or game shortcuts, and hardware Caps Lock clearly displays `[ A ]` on the Floating Bar and Taskbar. |

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/guide-english-translation.png" alt="KeyKey Preferences: Enable English-to-Cantonese/Chinese translation" width="100%" /><br />
      <sub><strong>Type English, Output Chinese:</strong> One checkbox enables English-to-Chinese/Cantonese candidates across Quick, Cangjie, Cantonese, Pinyin, and 5-Stroke, with custom table import.</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/guide-associated-phrases.png" alt="KeyKey Preferences: Associated Phrases mode and custom table import" width="100%" /><br />
      <sub><strong>Associated Phrases &amp; Space Paging:</strong> Switch between Cantonese Everyday and Written Chinese lexicons, import custom phrase tables, and opt into multi-page Space cycling.</sub>
    </td>
  </tr>
</table>

---

## Our Story

**KeyKeyWin is built out of love, paired with its native Universal macOS (Apple Silicon and Intel) sister edition [`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac) and native Ubuntu Linux sister edition [`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux).** For nearly two decades, countless people loved classic KeyKey, not for gimmicks or bloat, but because it stayed out of your way: instant response, a clean floating bar, thoughtful candidate ordering, and effortless `.cin` tables that felt like second nature. KeyKeyWin exists to carry that love forward into the modern era.

It is also built to **preserve the living art of 「我手寫我口」 (*writing directly as we speak*)** for Cantonese speakers. Expressing everyday spoken Cantonese naturally (`唔該晒`, `喺邊度`, `屋企`, `傾偈`) is a cherished part of Hong Kong and Cantonese culture. While remaining a complete Traditional Chinese IME suite (Quick, Cangjie, 5-Stroke, Phonetic, and custom `.cin`), KeyKeyWin puts natural continuous Cantonese first so Cantonese speakers can write in their own voice effortlessly.

**Built clean-room from the ground up, not a fork, for the next 20+ years.** KeyKeyWin contains zero legacy 2008–2009 source code and is **not** a fork or compatibility wrapper. Every layer, from its zero-dependency pure-Rust linguistic core and `"KKLM2026"` zero-copy memory-mapped lexicon to its native in-process Windows TSF COM servers, Per-Monitor HiDPI Direct2D/DirectWrite UI, and OS-serviced `winsqlite3.dll` WAL database, was engineered from scratch using modern systems technology and methodology, with zero external runtime dependencies, in the hope that this software will live on across Windows 11 and future generations of Windows for the next 20 years and beyond.

<p align="center">
  <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/star-banner-en.svg" alt="Star KeyKeyWin on GitHub to help more Cantonese and Traditional Chinese users discover it" width="100%" /></a>
</p>

---

## Fast, Familiar, Cantonese-First Traditional Chinese Suite

If you loved the crisp speed, floating bar, and zero-bloat feel of classic KeyKey, and want a modern Windows 11 Traditional Chinese IME that puts first-class Cantonese front and center alongside Quick, Cangjie, 5-Stroke, Phonetic, and custom `.cin` tables, **KeyKeyWin** was crafted for you.

- **Type Cantonese the way Hong Kong actually speaks:** Write full multi-syllable phrases naturally in **Smart Cantonese** (**NewYale** multi-habit default, **Yale**, **Sidney Lau (`劉錫祥`)**, **EduHK (`教院拼音`)**, and **LSHK Jyutping** last), switch to Keith Li's bundled personal Yale-derived **RelaxHK Cantonese (`鬆馳耶魯`)** `.cin` (with relaxed spelling tolerance for common `懶音` variants), or use the bundled multi-habit **NewYale Cantonese (`新耶魯`)** single-character `.cin` (from standalone [`keithligh/NewYale`](https://github.com/keithligh/NewYale), uniting Yale, Sidney Lau, traditional HK personal/place-name spellings, EduHK, Guangdong, and Jyutping at lowest priority). In Smart Cantonese, default **NewYale** includes 1-hop spoken lazy-sound tolerance (`n/l`, `ng/∅`, `m/ng`, `gw/g`, `kw/k`, `-n/-ng`, `-t/-k`) out of the box, while Preferences lets you enable **experimental initial abbreviations (`首字母簡拼`)** *(disabled by default; e.g. `mgs → 唔該晒`, `jhy → 張學友`, `gdw / gwdw → 廣東話`, strictly disqualified on valid single syllables so phonetic typing is never hijacked)* or lazy-sound fuzzy matching for strict single-standard schemes (*Yale*, *Sidney Lau*, *EduHK*, *Jyutping*, plus extra 2-hop fuzzy expansion in *NewYale*) and Cantonese-first Associated Phrases (`唔 → 該 / 該晒`, `傾 → 偈`, `搭 → 𨋢`) across every input method, alongside configurable `Space` key behavior (*Send candidate* default, or *Next page*) and live frequency learning.
- **Every Hong Kong & classic KeyKey mode ready out of the box:** Switch instantly between classic **Quick 3 (`速成三代`)**, **Cangjie 3 (`倉頡三代`)**, **Quick 5 (HK)**, **Cangjie 5 (HK)**, **5-Stroke (`五筆畫`)**, **Orthodox Hanyu Pinyin (`漢語拼音`)**, **Smart Phonetic (`好打注音`)**, and **Traditional Phonetic**. Cangjie and Quick default to the `BIG5-HKSCS` character filter (hiding rare Ext-A/B+ tofu boxes while keeping all Big5 + Hong Kong HKSCS characters, with All Unicode still one click away), preserving authentic Hong Kong Traditional glyphs (`裏`, `着`, `羣`, `啓`, `峯`, `污`, `衞`, `綫`, `邨`, `滙`, `恒`, `麪`, `菓`, `鈎`) and HKSCS Plane-2 characters (`𨋢`) with zero Private Use Area boxes; Associated Phrases also offer both **Cantonese Colloquial (default)** and **Traditional Written Chinese** built-in lexicons plus custom table import.
- **Double-click `.cin` custom tables:** Have a beloved custom `.cin` dictionary (`HK.cin`, Cantonese shape tables, or personal shorthand)? Double-click it in Windows Explorer (UTF-8, UTF-16, or Big5) to install it immediately with live dynamic candidate ordering.
- **Native everywhere on Windows 11, 100% offline IME engine:** Crisp Per-Monitor HiDPI rendering in *Windows 11 Fluent Auto* or nostalgic *Classic KeyKey Purple* across Chrome, Edge, New Notepad, Windows Terminal, WinUI 3, Office, Start Menu, and fullscreen games, with **zero cloud typing calls, zero telemetry, zero ads, zero extra runtime downloads, and 100% cross-platform `.plist` settings and SQLite user phrase compatibility with [`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac) and [`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)**.

---

## Orthodox Hanyu Pinyin Aligned with Hong Kong Education Standards

While KeyKeyWin remains Cantonese-first with **Smart Cantonese (`NewYale`)** untouched as its default, `v1.0.34` also bundles a standalone, first-class Traditional Chinese **Hanyu Pinyin (`漢語拼音`, badge `拼`)** input method. Offered humbly as a clean-room open-source contribution, it aims to give Hong Kong students, teachers, schools, and everyday Windows 11 users a calm, accurate, fully offline way to type Hong Kong Traditional Chinese using orthodox Putonghua Hanyu Pinyin.

- **Faithful to the *Scheme of Hanyu Pinyin* (`《漢語拼音方案》`):** Full-syllable (`全拼`) input for single characters and standard 2-to-4-syllable vocabulary, with segmented Pinyin preedit and progressive prefix commit. Enforces strict `v` for `ü` (`nv → 女`, `lv → 綠`, `nve → 虐`, `lve → 略`, distinct from `nu`/`lu`, while `j/q/x/y` follow standard `ju/qu/xu/yu`), supports the `'` syllable divider (`xi'an → 西安`, `qi'e → 企鵝`), pairs `1–9` direct selection with `Tab` live tone cycling by default, and includes an opt-in **Numeric Tone Keys (`1–5`)** drill mode in **Preferences → Pinyin / Phonetic** (covering textbook `一`/`不` tone sandhi). Initial-only shortcuts and fuzzy-accent crutches are intentionally omitted so typing steadily reinforces standard initials, finals, tones, and Traditional character recognition.
- **Hong Kong Education Putonghua Readings & Traditional Glyph Standards:** Built exclusively from SHA-256-verified permissive open-source datasets (Unicode 16.0.0 `Unihan.zip` and `OpenCC` `HKVariants`), following Putonghua standard pronunciation (`kTGHZ2013` / *Putonghua Pronunciation Table for Variant-Reading Words*, e.g. `laji → 垃圾`, `xingqi → 星期`, `qi'e → 企鵝`, `weifeng → 微風`, `woniu → 蝸牛`, `baokuo → 包括`, `yeti → 液體`) and Hong Kong Education Bureau reference Traditional forms (`kHKGlyph` / *List of Graphemes of Commonly-Used Chinese Characters* and *Hong Kong Chinese Lexical Lists for Primary Learning*, e.g. `衞生`, `麪包`, `裏面`, `温暖`, `路線`, reading-split `着` vs `著`, plus everyday Hong Kong vocabulary such as `邨`, `埗`, `鰂`, `八達通`, and `課室`) alongside Hong Kong corner quotation marks (`「 」` / `『 』`).
- **Ready Out of the Box Across KeyKey:** Integrated across the Setup Wizard, Floating Bar menu, `Ctrl + \` switching, **Preferences → Pinyin / Phonetic**, **Reverse Lookup: Hanyu Pinyin** (displaying complete Tones 1–4 and neutral-tone diacritics), One-Key `` `p<pinyin> `` lookup, and the **User Phrase Editor** (`Hanyu Pinyin` mode) — 100% offline, with zero telemetry or ads, suitable for both home and classroom Windows 11 PCs.

---

## Download and Install

> [!TIP]
> **Using a Mac or Ubuntu Linux (or multiple platforms)?** Native desktop editions are also available for **macOS Universal** (Apple Silicon `arm64` & Intel `x86_64`, `.pkg` + `.dmg`): **[KeyKey for macOS (`keithligh/KeyKeyMac`) →](https://github.com/keithligh/KeyKeyMac)**, and **Ubuntu Linux** (Ubuntu 22.04 / 24.04 `IBus + GTK`, X11 & Wayland, `amd64` / `arm64` `.deb`): **[KeyKey for Linux (`keithligh/KeyKeyLinux`) →](https://github.com/keithligh/KeyKeyLinux)** — all three share 100% compatible `.plist` settings & SQLite user phrase databases.

**Windows 11 (`x64` & `x86`):** Everything fits in a single `~19.7 MiB` installer with no VC++ Redistributable or `.NET` download required.

| Package | Description | Size |
| :--- | :--- | ---: |
| **[`KeyKeyWin-Setup-1.1.4.exe`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Setup-1.1.4.exe)** | **Recommended:** Single-file Windows 11 GUI Installer (`繁體中文` / `English` / `简体中文`) | `~19.7 MiB` |
| [`KeyKeyWin-Portable-1.1.4-win11.zip`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Portable-1.1.4-win11.zip) | Portable archive with PowerShell install/uninstall scripts | `~19.2 MiB` |
| [Latest Release (`v1.1.4`)](https://github.com/keithligh/KeyKeyWin/releases/latest) | Release notes & [`SHA256SUMS.txt`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/SHA256SUMS.txt) (exact byte sizes & SHA-256 checksums) | - |

> [!NOTE]
> **Experimental Windows on ARM (ARM64 · Unofficial Preview):** Opt-in **Experimental ARM64 / ARM64X Pre-releases** (`arm64-experimental-v*`) are published under [GitHub Releases](https://github.com/keithligh/KeyKeyWin/releases). Because the author does not own Windows on ARM hardware for local testing, ARM64 builds are **not officially supported and will be updated less frequently than official x64 releases** (standard Intel / AMD x64 PCs should always use the latest stable x64 release). Community testers and contributors on Snapdragon / ARM64 PCs are warmly invited to test and share feedback on [Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48).

### 3-Step GUI Setup (Reboot Required After Install)

1. **Download & run [`KeyKeyWin-Setup-1.1.4.exe`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Setup-1.1.4.exe)** *(if Windows SmartScreen prompts on an unsigned open-source `.exe`, click **More info** → **Run anyway**)*.
2. **Personalize in one screen:** Click **Next &gt;**, then pick your UI language (`繁體中文`, `简体中文`, or `English`), default input method (*Smart Cantonese: NewYale*, *Blended Mixed (Cangjie + Cantonese + English)*, *NewYale single-char `.cin`*, *Smart Cantonese: Classic Yale*, *RelaxHK Cantonese (`鬆馳耶魯`)*, *Quick 3*, *Cangjie 3*, *Quick 5 HK*, *Cangjie 5 HK*, *5-Stroke*, *Smart Phonetic*, *Hanyu Pinyin (Traditional)*, or *Smart Cantonese: LSHK Jyutping*), theme (*Windows 11 Auto* or *Classic KeyKey Purple*), and optionally pre-import a custom `.cin` file, then click **Install Now**.
3. **Reboot Windows, then press `Win + Space` anywhere on Windows 11** to switch to **KeyKey**. Rebooting after installation or upgrade is required so every system host and app loads the new KeyKeyWin engine cleanly and operates properly.

### How to Update

- **1-Click In-App Update:** Click `⚙` on the Floating Bar (or right-click the taskbar icon) → **Check for Updates...** (`檢查更新...`), or open **Preferences → About → Check for Updates**. `KeyKeyPreferences.exe` checks GitHub Releases over HTTPS, verifies the downloaded installer against `SHA256SUMS.txt`, and opens the 1-click **Upgrade Now** wizard.
- **Direct Over-Install:** You can also download and run any newer `KeyKeyWin-Setup-X.Y.Z.exe` directly over an existing installation without uninstalling first. Both methods preserve 100% of `%APPDATA%\KeyKey` (personal phrases, learned Cantonese frequencies, custom `.cin` tables, and preferences). **Reboot Windows after upgrading** so every running process loads the updated engine cleanly.

<details>
<summary><strong>Portable ZIP, Silent CLI Deployment &amp; Clean Zero-Residue Uninstall</strong></summary>

<br />

- **Silent GUI installer:**
  ```powershell
  .\KeyKeyWin-Setup-1.1.4.exe --quiet
  ```
- **Portable ZIP:** Extract [`KeyKeyWin-Portable-1.1.4-win11.zip`](https://github.com/keithligh/KeyKeyWin/releases/download/v1.1.4/KeyKeyWin-Portable-1.1.4-win11.zip) and double-click `Install-KeyKeyWin.cmd`, or run:
  ```powershell
  powershell -ExecutionPolicy Bypass -File KeyKeyWin\Install-KeyKeyWin.ps1
  ```
- **Clean Uninstall:** Remove anytime from **Windows 11 Settings → Apps → Installed apps → KeyKey for Windows 11** (`KeyKeyUninstall.exe` preserves your `%APPDATA%\KeyKey` user phrases and custom `.cin` tables at safe Medium integrity level by default, or deletes all user data including `%LOCALAPPDATA%\KeyKeyWin\Updates` on request), or silently via:
  ```powershell
  & "$env:ProgramFiles\KeyKeyWin\KeyKeyUninstall.exe" --quiet
  ```

</details>

---

## macOS, Linux, and NewYale Ecosystem

| Companion Repository | Platform / Role | Why It Pairs with KeyKeyWin |
| :--- | :--- | :--- |
| **[`keithligh/KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)** | **macOS Universal Native Edition** (Apple Silicon `arm64` &amp; Intel `x86_64` `InputMethodKit` + AppKit) | Also use a Mac, or sharing KeyKey with friends and teammates on macOS? **[`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac)** is the flagship macOS sister edition (macOS 13 Ventura or later) sharing the exact same zero-crate pure-Rust engine, `"KKLM2026"` zero-copy lexicon, 12 built-in input methods, `.plist` preferences, and `SmartMandarinUserData.db` SQLite WAL user phrases, so your typing flow and custom phrases move seamlessly between Windows 11 and macOS. |
| **[`keithligh/KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)** | **Ubuntu Linux Native Edition** (Ubuntu 22.04 / 24.04 `IBus` + GTK, X11 &amp; Wayland, `amd64` / `arm64` `.deb`) | Also running Ubuntu Linux on a workstation or dev box? **[`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux)** is the native Linux sister edition (`amd64` and `arm64` `.deb` packages) sharing the exact same zero-crate pure-Rust engine, `"KKLM2026"` zero-copy lexicon, 12 built-in input methods, `.plist` preferences, and `SmartMandarinUserData.db` SQLite WAL user phrases across all three desktop OSes. |
| **[`keithligh/NewYale`](https://github.com/keithligh/NewYale)** | **新耶魯 (`NewYale`) Cantonese Romanization &amp; `.cin`** (`27,050` characters + HKSCS) | **[`NewYale`](https://github.com/keithligh/NewYale)** was clean-room designed **specifically to be used with `KeyKeyWin`, `KeyKeyMac`, and `KeyKeyLinux`**, powering both continuous **Smart Cantonese** (as its default romanization scheme) and the bundled **`NewYale.cin`** single-character mode with offline dynamic frequency learning. Type Cantonese naturally the way Hong Kongers actually spell, uniting **Cantonese Yale**, **HK ID-card &amp; street-sign English** (`gwaan` / `kwan` / `guan` → `關`), **Sidney Lau**, **EduHK**, **Guangdong**, and 1-hop spoken **`懶音`** without typing tone numbers `1–6`. |

---

## Visual Tour

Every screenshot below is captured directly from KeyKeyWin's production **Direct2D / DirectWrite** typing overlays and **Per-Monitor DPI V2** Preferences UI at `150%`–`200%` HiDPI scaling.

### Native On-Screen Tools & Windows 11 Taskbar Indicators

<p align="center">
  <img src="docs/assets/tsf-tools-showcase.png" alt="KeyKeyWin 46-Key QWERTY Punctuation Keypad, Dark Fluent Symbol Picker, Horizontal Classic Candidate Bar, and Windows 11 Light/Dark HiDPI Taskbar Mode Glyphs" width="100%" />
</p>

<p align="center">
  <sub><strong>Top:</strong> 46-key QWERTY Screen Punctuation Keypad (<code>Ctrl + Alt + ,</code>) &amp; Dark Fluent 18-category Symbol Picker (<code>Ctrl + Alt + .</code>) · <strong>Middle:</strong> Horizontal Classic Candidate Bar · <strong>Bottom:</strong> Crisp <code>100% / 150% / 200%</code> Light &amp; Dark taskbar mode indicators (<code>粵 鬆 速 倉 筆 注 A 全 簡</code>).</sub>
</p>

### Preferences & Customization (`KeyKeyPreferences.exe`)

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-cantonese.png" alt="KeyKeyPreferences Smart Cantonese Settings Tab" width="100%" /><br />
      <sub><strong>Smart Cantonese (<code>智慧粵語</code>):</strong> NewYale (default) / Yale / Sidney Lau / EduHK / Jyutping, Hong Kong lazy-sound fuzzy mergers, configurable <code>Space</code> key &amp; dynamic frequency learning.</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-cangjie.png" alt="KeyKeyPreferences Cangjie and Quick 5 and 3 Settings Tab" width="100%" /><br />
      <sub><strong>Cangjie &amp; Quick (<code>5代 / 3代</code>):</strong> Independent Hong Kong Gen 5 and Classic Gen 3 settings, paired <code>*</code> / <code>?</code> wildcards, punctuation style &amp; HKSCS non-Big5 support.</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-generic-cin.png" alt="KeyKeyPreferences Unified Generic and Custom .cin Tab" width="100%" /><br />
      <sub><strong>Generic Shape &amp; Custom <code>.cin</code> Manager:</strong> Built-in HK shape modules alongside 1-click <code>.cin</code> import, auto-compose fidelity &amp; dynamic usage-frequency ranking.</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/assets/prefs-appearance.png" alt="KeyKeyPreferences Appearance and Live Candidate Preview Tab" width="100%" /><br />
      <sub><strong>Appearance &amp; Live Preview:</strong> Windows 11 Fluent Auto vs. Classic KeyKey Purple, vertical or horizontal candidate bars, custom colors &amp; floating bar transparency.</sub>
    </td>
  </tr>
</table>

---

## Input Methods and Everyday Shortcuts

### 12 Built-In Input Methods + Unlimited Custom `.cin` Tables

| Input Method | Badge | Highlights & Key Capabilities |
| :--- | :---: | :--- |
| **Smart Cantonese (`智慧粵語`)** | `粵` | Continuous multi-syllable Viterbi engine supporting **NewYale** multi-habit (default), **Yale** (native low-register `-h` like `yaht → 日`, `mh → 唔`, `haih → 係`, plus letter tones `v/x/q` & opt-in numeric `1–6`), **Sidney Lau**, **EduHK**, and **LSHK Jyutping** (lowest priority); built-in 1-hop spoken lazy-sound tolerance in default **NewYale**, opt-in **inline Jyutping + tone annotations** (`hoeng1 gong2`, `阿爸阿媽 aa3 baa4 aa3 maa1`, homograph `行 haang4 / hong4`), opt-in initial/mixed abbreviations, global English translation, live `1–9, 0` selection, progressive left-to-right phrase selection, and dual-mode Associated Phrases (with optional Spacebar paging & custom table import). |
| **Blended Mixed (`混合輸入`)** | `混` | All-in-one no-switch mode combining **dual-code Cangjie 3 + 5** (with post-exact 3–4 key prefix completions and remaining-radical hints like `喿 (+木)`), **spoken Cantonese**, **English-to-Chinese/Cantonese translation**, and seamless ASCII URLs/emails/tokens (`www.gov.hk`, `gpt4`, `12:30`). |
| **RelaxHK Cantonese (`鬆馳耶魯`)** | `鬆` | Keith Li's personal Yale-derived Cantonese `.cin` table (`DataTables/Relaxhk.cin`, 11,671 entries) offering relaxed spelling tolerance accepting common Cantonese lazy-sound (`懶音`) variants, live candidates, Space paging, and MRU ordering. |
| **NewYale Cantonese (`新耶魯`)** | `耶` | Bundled multi-habit Hong Kong Cantonese single-character `.cin` table (`DataTables/NewYale.cin` from [`keithligh/NewYale`](https://github.com/keithligh/NewYale), 179,651 entries / 2,488 keys / 27,050 characters) uniting Yale, Sidney Lau, traditional HK personal/place-name spellings, EduHK, Guangdong, and Jyutping (lowest priority) with 1-hop `懶音` tolerance, live candidates, Space paging, and dynamic MRU learning. |
| **Quick 3 (`速成三代`)** | `速` | Classic KeyKey Quick 3 (listed ahead of Gen 5 by default, with `BIG5-HKSCS` default filter hiding rare tofu boxes), curated-base NFC deduplication, zero PUA tofu glyphs, and independent `3代` preferences. |
| **Cangjie 3 (`倉頡三代`)** | `倉` | Classic KeyKey Cangjie 3 (`BIG5-HKSCS` default filter covering 98.8% of HKSCS), matching traditional leading-candidate order (`dlwv → 樓`, `mwyl → 面`, `hi → 么/鬼`, `oinr → 含`) with zero PUA tofu glyphs. |
| **Quick 5 HK (`速成五代（香港）`)** | `速` | Authentic Hong Kong 5th-gen Quick with default recent-frequency ranking, `BIG5-HKSCS` default filter, classic `z*` punctuation priority, HK standard glyphs, and HKSCS coverage. |
| **Cangjie 5 HK (`倉頡五代（香港）`)** | `倉` | Hong Kong Cangjie 5 table preserving HK glyph shapes (`裏`, `着`, `羣`, `啓`, `邨`, `滙`, `恒`, `麪`) and paired `<head>*<tail>` wildcard priority. |
| **5-Stroke (`五筆畫`)** | `筆` | Supports standard `hspnz`, Hong Kong Cantonese `wsadz`, and macOS / G6 `jklui` / `uiojkl` (`o`/`l` = `*` wildcard) keymaps simultaneously, plus an opt-in G6 one-handed Numpad mode (`78945 = 一丨丿丶乛`, `6 = *`, `. = delete/unlock`, `0 = lock for 1–9 selection`, `+ / - = page`, enabled in **Preferences → Generic → 5-Stroke**). |
| **Hanyu Pinyin (`漢語拼音`)** | `拼` | Orthodox Traditional Chinese Putonghua Hanyu Pinyin aligned with Hong Kong education standards (`全拼` single characters and 2–4 syllable vocabulary, strict `ü → v`, `'` divider, `kTGHZ2013` Putonghua readings + `kHKGlyph` HK forms, `Tab` tone cycling, opt-in `1–5` numeric tone-drill mode, Reverse Lookup, and User Phrase Editor support). |
| **Smart Phonetic (`好打注音`)** | `注` | Continuous Traditional Chinese Bopomofo Viterbi engine backed by the 2026 McBopomofo + OpenFormosa corpus, with `BopomofoCorrection`. |
| **Traditional Phonetic (`傳統注音`)** | `注` | Classic character-by-character Bopomofo with independent keyboard layout and optional Big5 filter. |
| **Custom `.cin` Tables (`自訂碼表`)** | `泛` | Double-click or drag-and-drop any UTF-8, UTF-16, or Big5/CP950 `.cin` table (`HK.cin`, etc.) with live auto-compose, `1–9, 0` fallback, `%keep_key_case`, HKSCS Plane-2 (`𨋢`), and accumulated frequency ordering. |

### Everyday Keyboard Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Win + Space` | Switch Windows input language to **KeyKey** |
| `Shift` *(tap, opt-in)* or `Caps Lock` *(opt-in)* | Toggle Chinese / English mode *(disabled by default so `Shift` never interferes with IDEs such as PyCharm Double-Shift; enable either in Preferences → General)* |
| `Ctrl + \` | Cycle enabled KeyKey input methods |
| `1–9, 0` | Select candidate directly on every keystroke |
| `Space` | Send first / highlighted candidate *(default)* or page to next candidates *(configurable in Preferences → 粵語)* |
| `Ctrl + 2..6` or `Shift + ←/→` + `Enter` | Save an inline custom Cantonese phrase on the fly |
| `Tab` | Split syllables manually (`斷詞`) during Cantonese composition |
| `Ctrl + Alt + .` | Open the 18-category **Symbol & Snippet Picker** |
| `Ctrl + Alt + ,` | Open the 46-key **Screen Punctuation Keypad** |
| `Shift + Space` *(opt-in)* | Toggle Full-Width / Half-Width output *(disabled by default to prevent accidental rollover while typing; enable in Preferences → General, or click `[半]`/`[全]` on the Floating Bar)* |
| `Ctrl + Alt + S` *(opt-in)* | Optional global shortcut to toggle Traditional / Simplified Chinese output (`OpenCC` TC→SC; disabled by default so `Ctrl + Alt + S` is not claimed globally across English and `.cin` modes; Floating Bar `[繁]`/`[簡]` always available) |
| `Ctrl + Alt + G` *(opt-in)* | Optional shortcut to repeat last committed text *(disabled by default)* |
| `Ctrl + 9` | Open inline **Evaluator** calculator |
| `` ` `` *(opt-in)* | Optional **One-Key** menu *(disabled by default so backtick never interferes with coding or Markdown)* |

---

## Why KeyKeyWin Stands Apart

**KeyKeyWin** is a **ground-up clean-room build, not a fork** of 2008 C++98/Objective-C code and never a compromised cross-platform wrapper. Every subsystem is engineered cleanly for **Windows 11 and future versions of Windows** so Traditional Chinese and Cantonese typists have a dependable native IME built to last decades.

| Dimension | Legacy 2009 KeyKey / Wrappers | KeyKeyWin (`v1.1.4`, 2026) |
| :--- | :--- | :--- |
| **Linguistic Core** | C++98 raw pointers, 2009 SQLite `3.6.11`, 2007 Expat `2.0.1` | Pure-Rust `EngineRust/` with **zero external Cargo crates** and static CRT (`/MT`, `+crt-static`, **zero VC++ Redistributable needed**) |
| **Lexicon Memory** | Per-keystroke SQLite lookups or unshared per-process tables | **`KKLM2026` (`KeyKeyLexicon.klm`, `~45.3 MiB`)** zero-copy `MapViewOfFile` shared across all `x64` & `WOW64` processes (`~19.7 MiB` setup) |
| **User Phrase Sync** | Out-of-process `BaseIMEServer.exe` RPC (broken by AppContainer/UIPI) | Windows 11 inbox **`winsqlite3.dll` in WAL mode** with lock-free cross-process `data_version` epoch sync |
| **Cantonese & HK Suite** | Basic `.cin` lookups or Taiwan-only Mandarin focus | **Continuous Cantonese Viterbi** (*NewYale* default, *Yale*, *Sidney Lau*, *EduHK*, *Jyutping* last) + Keith Li's **RelaxHK (`鬆馳耶魯`)** + multi-habit **NewYale (`新耶魯`)** + curated HK **Quick/Cangjie `3代` & `5代`** + Orthodox **Hanyu Pinyin (`漢語拼音`)** + HKSCS Plane-2 |
| **Windows 11 Native UI** | Legacy IMM32 `.ime` & `.NET 2.0` dialogs | Native in-process `x64` + `x86` **TSF (`IMMERSIVESUPPORT`)**, Per-Monitor DPI **Direct2D/DirectWrite**, & fullscreen UILess support |
| **IP & Reproducibility** | Opaque legacy binary seeds or mixed copyleft/NC corpora | **MIT License**; **27 SHA-256-pinned permissive upstream datasets** + inline WHATWG HKSCS-2016 (`CC0-1.0`) + Keith Li's `DataTables/Relaxhk.cin` (`MIT`) & `DataTables/NewYale.cin` (`MIT` / `CC-BY-4.0`) (zero `BSD-3-Clause`, zero `GPL`/`LGPL`/`NC`) |
| **Updates & Lifecycle** | Abandoned 2009 installer; manual uninstall and reinstall | **User-initiated SHA-256-verified in-app updater** + 1-click over-install upgrades preserving 100% of `%APPDATA%\KeyKey` (reboot after install/upgrade) |

<details>
<summary><strong>Why original 2009 KeyKey stopped working on Windows 11</strong></summary>

<br />

1. **Legacy IMM32 `.ime` loader:** Modern Windows 11 surfaces (WinUI 3, UWP, New Notepad, Windows Terminal, Edge/WebView2, Start Menu, Search, Settings) require TSF (`ITfTextInputProcessorEx`) with `IMMERSIVESUPPORT` and `SYSTRAYSUPPORT`.
2. **Broken out-of-process MS-RPC + mixed-mode `.NET 2.0` server (`BaseIMEServer.exe`):** Legacy `ncalrpc` lacked AppContainer / Low-IL ACLs, `.NET 2.0/3.5` is absent by default on Windows 11, and `SendInput` workarounds fail across UIPI boundaries.
3. **20-year-old engine & static dictionaries:** Bundled 2009 SQLite `3.6.11`, 2007 Expat `2.0.1`, legacy C++98 raw-pointer modules, and static 2008–2009 dictionaries could not keep up with Windows 11 security or modern Hong Kong & Traditional Chinese vocabulary.

</details>

---

## Under the Hood: Systems Architecture

<p align="center">
  <img src="docs/assets/architecture-overview.svg" alt="KeyKeyWin Systems Architecture: Build-Time 27-Dataset Permissive Lexicon Pipeline and Windows 11 Zero-Copy In-Process TSF + Rust Runtime" width="100%" />
</p>

### 1. Zero-Crate Pure-Rust Linguistic Core (`EngineRust/`)
Replaces the legacy C++98 linguistic engine, SQLite `3.6.11`, and Expat `2.0.1` with a clean-room, memory-safe Rust core (`keykey_engine.lib`) declaring **zero external dependencies** in [`EngineRust/Cargo.toml`](EngineRust/Cargo.toml). Static MSVC CRT linking (`+crt-static` / `/MT`) eliminates supply-chain bloat and guarantees zero `VC++ Redistributable` dependency on clean Windows 11 installations, bridging cleanly over a narrow C ABI into the native C++17 TSF COM shell.

### 2. Zero-Copy Shared-RAM Binary Lexicon (`KeyKeyLexicon.klm`, `"KKLM2026"` v2)
`KeyKeyLexicon.klm` (`"KKLM2026"` v2, `~45.2 MiB`) is an **original 2026 11-section binary format** (`EngineRust/src/klm.rs`) mapped read-only via Win32 `CreateFileMappingW` / `MapViewOfFile` with bounds-checked little-endian slice reads and FNV-1a integrity verification. Because Windows 11 shares read-only file-mapped physical RAM pages across processes, opening 30 browser tabs, Terminal, Notepad, and 32-bit WOW64 apps shares **one physical lexicon footprint** with sub-millisecond cold starts (while retaining transparent read-only `KeyKey.db` SQLite fallback).

### 3. OS-Serviced SQLite WAL & Cross-Process Epoch Coherency
User phrase learning and dynamic candidate frequency link directly against Windows 11's OS-serviced inbox `winsqlite3.dll` using `PRAGMA journal_mode=WAL` and `user_db_meta.data_version` epoch coordination. Edits made in `KeyKeyPreferences.exe` (`KeyKeyPhraseHelper.dll`) or phrases learned in one app propagate live across concurrent host processes without restarts or database lock errors, stored in SID-resolved Roaming `%APPDATA%\KeyKey` with Low-IL / Medium-IL permission isolation across Desktop and AppContainer hosts.

### 4. Native Windows 11 TSF COM Servers & Side-by-Side Upgrade Architecture
- **Dual-architecture in-process COM (`KeyKeyTSF64.dll` & `KeyKeyTSF32.dll`):** Registers the universal Windows 11 Traditional Chinese `0x0404` profile (`bEnabledByDefault = FALSE`) and enables it additively via `input.dll!InstallLayoutOrTip` (retiring KeyKey's own legacy `0x0C04` profile and setting `TransientLangId = 0x0404` under `zh-Hant-HK` when no other `0C04:` TIP remains, preserving existing values otherwise) so built-in Microsoft Quick/Cangjie and modded XP Quick coexist untouched, implementing `IMMERSIVESUPPORT`, `SYSTRAYSUPPORT`, `UIELEMENTENABLED`, `INPUTMODECOMPARTMENT`, `COMLESS`, and `DISPLAYATTRIBUTEPROVIDER` with owned-`HWND` Z-band inheritance across UWP and Windows Shell flyouts.
- **Direct2D + DirectWrite Per-Monitor DPI UI & Lightweight UWP UI Helper (`KeyKeyUIHost.exe`):** Renders all six popups (`FloatingBarWindow`, `InputBufferWindow`, `CandidateWindow`, `PunctuationKeyboardWindow`, `SymbolWindow`, `NotifyWindow`) through a unified `ID2D1DCRenderTarget` + 32-bpp DIB + `BitBlt` software surface (`zh-HK` glyph shaping with HKSCS Plane-2 fallback) so LPAC shell flyouts like Windows Search stay opaque, and dynamically delegates restricted Band-15 / DWM-cloaked UWP AppContainer apps (such as Microsoft Store) to a lightweight (~408 KiB), strictly offline Medium-IL `KeyKeyUIHost.exe` session UI helper (zero Rust, SQLite, or network imports), while retaining `ITfCandidateListUIElement` for fullscreen UILess apps.
- **Zero-`SetText` Chromium Paging & Side-by-Side Upgrade Staging:** Candidate-only `Space` page flips never mutate `ITfRange::SetText` inside Chromium `TSFTextStore`. Upgrades install into a fresh side-by-side `runtime-<stamp>` folder to avoid file-lock errors, cycle `ITfInputProcessorProfileMgr::ReleaseInputProcessor(..., TF_RIP_FLAG_FREEUNUSEDLIBRARIES)` after a brief GUI wake window, and restart `KeyKeyUIHost.exe` (with `UiHostProtocol` v1/v2 backward compatibility so pre-reboot UWP popups keep working). Newly launched apps load the updated engine immediately, and `KeyKeySetup.exe` lists any already-open apps that still hold the previous in-process TSF DLL until restarted or after rebooting Windows.
- **Offline TSF Firewall & SHA-256-Verified Manual Updater:** Keeps `KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, and `KeyKeyUIHost.exe` strictly offline (`0` network DLL imports); user-initiated update checks run exclusively inside `KeyKeyPreferences.exe` over HTTPS with a strict GitHub redirect-hop allowlist, dual `SHA256SUMS.txt` and GitHub API digest verification in ACL-protected `%LOCALAPPDATA%\KeyKeyWin\Updates` staging, and 1-click `--upgrade` handoff to `KeyKeySetup.exe`.

---

## Privacy and Clean-Room MIT Licensing

### Privacy Guarantee
- **100% Offline IME Engine & UI Helper:** Neither `KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, nor `KeyKeyUIHost.exe` contains any networking code or opens network sockets. Your keystrokes and personal phrases never leave your PC.
- **User-Initiated Update Checks Only:** `KeyKeyPreferences.exe` makes zero startup or background network requests. It connects over HTTPS to GitHub Releases **only** when you explicitly click **Check for Updates**, and cryptographically verifies every downloaded installer against `SHA256SUMS.txt` before launch.
- **Zero Telemetry & Zero System Services:** No analytics, no crash-uploaders, and no elevated Windows service. The only session-scoped helper is `KeyKeyUIHost.exe` (a ~408 KiB offline Win32 UI renderer started at Medium integrity to draw popups for Band-15 UWP AppContainer apps and cleanly removed on uninstall). User preferences live in human-readable atomic XML `.plist` files and local SQLite WAL under `%APPDATA%\KeyKey`.

### Reproducible 27-Artifact Permissive Corpus (`Tools/BuildDatabase.py`)
Every lexicon build fetches and SHA-256-verifies **27 upstream artifacts across 11 strictly permissive upstream sources** (plus inline WHATWG HKSCS-2016 `CC0-1.0` and bundled `Relaxhk.cin` / `NewYale.cin`, with an air-gapped `--from-source-only` offline fallback built directly into `KeyKeyDbCooker.exe`):

| Upstream Source | Files | License | Role in `KeyKeyLexicon.klm` |
| :--- | :---: | :---: | :--- |
| `openvanilla/OpenVanilla` | 6 | `MIT` | Classic Cangjie 3, Quick 3, Bopomofo & punctuation `.cin` tables |
| `rime/rime-cantonese` (CanCLID) | 2 | `CC-BY-4.0` | Modern Hong Kong Cantonese character & multi-syllable phrase dictionaries |
| `yuetyam/jyutping` | 2 | `CC0-1.0` | Cantonese character frequencies & 5-Stroke (`五筆畫`) table |
| `Jackchows/Cangjie5` | 1 | `MIT` | Cangjie 5 Hong Kong glyph table (`Cangjie5_HK.txt`) |
| `openvanilla/McBopomofo` | 4 | `MIT` | 2026 Traditional Chinese Bopomofo phrase, vocabulary & frequency corpus |
| `chiakich/ChiaKey-Lexicon` (OpenFormosa CV25) | 1 | `CC0-1.0` / `CC-BY-4.0` | Traditional Chinese bigram language model data |
| `BYVoid/OpenCC` | 5 | `Apache-2.0` | Traditional-to-Simplified & Hong Kong standard variant conversion dictionaries (incl. `HKVariants.txt` & `HKVariantsPhrases.txt`) |
| `fcbond/hkcancor` | 1 | `CC-BY-4.0` | Hong Kong Cantonese Corpus (spoken frequencies & associated phrases) |
| `CTCPC` (via `pycantonese`) | 1 | `CC0-1.0` | Contemporary Hong Kong spoken Cantonese conversational corpus |
| `CanCLID/expressions` | 3 | `CC0-1.0` | Everyday Hong Kong Cantonese expressions & abbreviations |
| `Unicode 16.0.0 Unihan` | 1 | `Unicode-3.0` | Putonghua Hanyu Pinyin readings (`kTGHZ2013`/`kMandarin`/`kHanyuPinlu`) & HK standard glyphs (`kHKGlyph`) |
| Keith Li (`DataTables/Relaxhk.cin`) | 1 | `MIT` | Bundled RelaxHK Cantonese (`鬆馳耶魯`) personal Yale-derived `.cin` with relaxed `懶音` spelling tolerance |
| Keith Li ([`keithligh/NewYale`](https://github.com/keithligh/NewYale), `DataTables/NewYale.cin`) | 1 | `MIT` / `CC-BY-4.0` | Bundled NewYale (`新耶魯`) multi-habit HK Cantonese `.cin` (Jyutping lowest priority; adapted from YuetYam `CC0-1.0` & Rime Cantonese `CC-BY-4.0`) |

### Clean-Room Guarantee & Verified License Firewall
- **100% Clean-Room MIT Source Code (Not a Fork):** Every source file in `EngineRust/`, `WindowsModern/`, `Packaging/`, `Tools/`, and `Tests/` is written from scratch under the **MIT License** ([`LICENSE.txt`](LICENSE.txt)), with **zero external Cargo crates**, **zero third-party runtime DLLs** (linking strictly to OS-serviced Windows libraries and static MSVC CRT), and **zero legacy `BSD-3-Clause` source files or binary seed blobs** (`KeyKeySource.db`).
- **Audited 27-Artifact Permissive Corpus:** `KeyKeyDbCooker.exe` reads **exclusively** the 27 explicitly named upstream files pinned by Git commit SHA / release version and SHA-256 digest in `Tools/BuildDatabase.py` (no wildcard directory globs, plus an air-gapped `--from-source-only` MIT fallback). All 11 upstream licenses (`MIT`, `CC0-1.0`, `CC-BY-4.0`, `Apache-2.0`, `Unicode-3.0`) have been verified directly against their pinned upstream releases, and complete copyright and license notices ship in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) inside both this repository and the Windows installer/portable packages.
- **Strictly Excluded Non-Permissive Sources:** Copyleft (`GPL` / `LGPL`, including `CanCLID/rime-cantonese-schemes`, `rime/rime-essay`, `rime/rime-stroke`, `rime/rime-cangjie`, and `chewing/libchewing-data`), `ODbL-1.0` (`jyut6ping3.maps.dict.yaml`, `chiaki-tw-homophone-bigram-clean`), Share-Alike (`CC-BY-SA`), Non-Commercial (`words.hk` / `wordshk.txt`, `chiaki-tw-homophone-bigram`, `chiaki-tw-pmi-bigram`), and legacy `BSD-3-Clause` code or binary seeds are **strictly excluded**.

---

## Building and Testing from Source

### Prerequisites
- Windows 11 (or Windows 10) with **Rust** (`x86_64-pc-windows-msvc` + `i686-pc-windows-msvc`), **MSVC 2019+ BuildTools**, **CMake**, **Ninja**, and **Python 3** (`.NET Framework 4.8` is inbox on Windows 11).

### Build, Cook, Test & Package

```powershell
# 0. Install both 64-bit and 32-bit MSVC Rust targets
rustup target add x86_64-pc-windows-msvc i686-pc-windows-msvc

# 1. Run pure-Rust engine unit tests
cargo test --manifest-path EngineRust\Cargo.toml

# 2. Configure & build x64 TSF DLL, Rust KeyKeyDbCooker.exe, Preferences & Uninstaller
Tools\Build-KeyKeyWin.bat x64

# 3. Fetch, SHA-256 verify & cook KeyKey.db + KeyKeyLexicon.klm into build\data
#    (Add --from-source-only for air-gapped offline builds using built-in MIT tables)
python Tools\BuildDatabase.py --cooker build-x64\KeyKeyDbCooker.exe --repo-root . --output build\data\Databases\KeyKey.db

# 4. Run x64 CTest suite (Core, TSF COM/Direct2D, Preferences DPI self-test, Uninstaller self-test)
ctest --test-dir build-x64 --output-on-failure

# 5. Build & test x86 (Win32 WOW64 support)
Tools\Build-KeyKeyWin.bat x86
ctest --test-dir build-x86 --output-on-failure

# 6. Stage single-file GUI installer (dist\KeyKeyWin-Setup-1.1.4.exe), portable ZIP & SHA256SUMS.txt
powershell -ExecutionPolicy Bypass -File Packaging\Windows\Stage-Distribution.ps1
```

<details>
<summary><strong>Repository Structure</strong></summary>

```text
KeyKeyWin/
├── DataTables/        # Bundled Relaxhk.cin (Keith Li's RelaxHK 鬆馳耶魯, MIT) & NewYale.cin (新耶魯, MIT / CC-BY-4.0)
├── EngineRust/        # Pure-Rust IME core (0 external crates) & KeyKeyDbCooker binary
├── WindowsModern/
│   ├── Core/          # C++17 static facade & PhraseBridge helper DLL
│   ├── TSF/           # In-process x64/x86 TSF COM servers & Direct2D/DirectWrite UI
│   ├── Preferences/   # .NET 4.8 Per-Monitor DPI V2 Preferences, Phrase Editor & SHA-256 Updater
│   ├── Installer/     # Single-file 1-click Upgrade / Setup wizard & zero-residue Uninstaller
│   └── Resources/     # HiDPI KeyKey.ico icon & manifests
├── Tools/             # Build-KeyKeyWin.bat, BuildDatabase.py, GenerateKeyKeyIcon.cs
├── Packaging/         # Windows installer staging & PowerShell install/uninstall scripts
├── Tests/             # KeyKeyCoreTests & KeyKeyTsfTests (incl. Direct2D WIC audit)
└── docs/assets/       # Tracked README screenshots, badges & SVG architecture graphic
```

</details>

---

## Support KeyKeyWin

<p align="center">
  <a href="https://github.com/keithligh/KeyKeyWin"><img src="docs/assets/badge-star-en.svg" alt="GitHub: Star This Project" height="24" /></a>&nbsp;
  <a href="https://github.com/keithligh/KeyKeyWin/releases"><img src="docs/assets/badge-watch-en.svg" alt="Updates: Watch Releases" height="24" /></a>&nbsp;
  <a href="#our-story"><img src="docs/assets/badge-community-en.svg" alt="Heritage: Keep 我手寫我口 Alive" height="24" /></a>
</p>

If KeyKeyWin brings back the crisp typing flow you loved in classic KeyKey, or helps you write natural Cantonese on Windows 11, please click **Star** at the top-right of this GitHub repository. A star is the best way to help more Cantonese and Traditional Chinese typists discover this open-source project, and you can also click **Watch → Custom → Releases** to stay notified of new versions, or check anytime via **Check for Updates...** inside KeyKey. Also check out the native macOS edition at [`keithligh/KeyKeyMac`](https://github.com/keithligh/KeyKeyMac), the native Ubuntu Linux edition at [`keithligh/KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux), and explore [`keithligh/NewYale`](https://github.com/keithligh/NewYale), the multi-habit Hong Kong Cantonese romanization scheme purpose-built for `KeyKeyWin`, `KeyKeyMac`, and `KeyKeyLinux`.

---

## Contributing & Security

- **Cross-Platform Upstream Core (SSOT):** `KeyKeyWin` is the single upstream Source of Truth for the shared Rust IME core (`EngineRust/`, `DataTables/`, `Tools/BuildDatabase.py`) synced to [`KeyKeyMac`](https://github.com/keithligh/KeyKeyMac) and [`KeyKeyLinux`](https://github.com/keithligh/KeyKeyLinux). Please read **[`CONTRIBUTING.en.md`](CONTRIBUTING.en.md)** before opening an Issue or Pull Request (contributors using AI coding agents should also read **[`AGENTS.md`](AGENTS.md)**).
- **Security & Community Guidelines:** See **[`SECURITY.md`](SECURITY.md)** (release verification & code signing policy) and **[`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)**.

---

## Author

KeyKeyWin created by **Keith Li**, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com).

KeyKeyWin is shared openly under the MIT License in the hope that it serves users and fellow developers for the next 20+ years. You are warmly welcome to study, build upon, or fork this project. If you do, retaining the creator credit above alongside the MIT notice in [`LICENSE.txt`](LICENSE.txt) is very much appreciated.

---

## License

**MIT License** (see [`LICENSE.txt`](LICENSE.txt)). All KeyKeyWin source code is MIT-licensed, and all cooked lexicon inputs use strictly permissive datasets (`MIT`, `CC0-1.0`, `CC-BY-4.0`, `Apache-2.0`, `Unicode-3.0`; zero `BSD-3-Clause`); see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for complete upstream attributions and SHA-256 commit pins.

<sub>KeyKeyWin is an independent clean-room community open-source project and is not affiliated with, endorsed by, or sponsored by the Education Bureau (EDB) of the Hong Kong SAR Government or Yahoo.</sub>
