# KeyKeyWin — Yahoo! KeyKey Modernized for Windows 11

Modernized Windows 11 (`x64` & `x86`) port of open-source [YahooArchive/KeyKey](https://github.com/YahooArchive/KeyKey) (`1.1.2528`, BSD-3-Clause), bringing Yahoo! KeyKey (奇摩輸入法) back to modern Windows 11 apps with a native **Text Services Framework (TSF)** architecture.

## Why Original Yahoo! KeyKey Stopped Working on Windows 11

1. **Legacy IMM32 `.ime` Loader (`Loaders/Windows-IMM`):** Modern Windows 11 apps (WinUI 3, UWP, New Notepad, Windows Terminal, Edge/WebView2, Start Menu, Search, Settings) require TSF (`ITfTextInputProcessorEx`) with `IMMERSIVESUPPORT` and `SYSTRAYSUPPORT`.
2. **Broken Out-of-Process MS-RPC + Mixed-Mode C++/CLI `.NET 2.0` Server (`BaseIMEServer.exe`):** `ncalrpc` lacked AppContainer / Low-IL ACLs, `.NET 2.0/3.5` is absent by default on Windows 11, and `SendInput` hacks fail across UIPI boundaries.
3. **Unbuildable VS 2005 Toolchain & Omitted Commercial Dependencies:** Upstream `.vcproj` v8.00 projects, commercial `sqlite-cerod-see`, 32-bit-only `openssl-win32-x86`, and `SinicaCorpus` inputs prevented clean modern builds.

## What's Modernized in KeyKeyWin (`2.0.0-win11`)

- **Native In-Process Windows 11 TSF COM Servers (`KeyKeyTSF64.dll` & `KeyKeyTSF32.dll`):**
  - Registers `GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT`, `SYSTRAYSUPPORT`, `UIELEMENTENABLED`, `INPUTMODECOMPARTMENT`, `COMLESS`, and `DISPLAYATTRIBUTEPROVIDER` for both 64-bit and WOW64 32-bit hosts.
  - Inline composition with dual display attributes (`TF_LS_DOT` composing buffer + `TF_LS_SOLID` active target clause).
  - Windows 11 taskbar system tray indicator (`GUID_LBI_INPUTMODE`) adapting automatically to Dark & Light taskbars, with left-click Chinese/English toggle and full right-click input-method menu.
  - Native Direct2D + DirectWrite Per-Monitor DPI-aware `CandidateWindow` (Vertical classic & Horizontal Win11 layouts, Windows 11 rounded corners, Auto/Dark/Light/Classic KeyKey themes), `NotifyWindow` toasts, `SymbolWindow` (punctuations & canned messages), and `ITfCandidateListUIElement` for fullscreen UILess games.
- **Modernized `KeyKeyCore` Engine:**
  - Compiles upstream `OpenVanilla`, `PlainVanilla`, `Formosa`, `Manjusri`, `OVIMMandarin` (Smart Mandarin 好打注音 + Traditional Mandarin 傳統注音 + Associated Phrases), `OVIMGeneric` (Cangjie 倉頡, Simplex 簡易/速成, custom `.cin`), `OVAFBopomofoCorrection`, `OVAFReverseLookup`, `OVAFEval`, `OVOFFullWidthCharacter`, and `OVOFHanConvert` (繁轉簡) with MSVC C++17 and unencrypted thread-safe SQLite 3.
  - Fixes upstream thread-safety defect in `PVPropertyListExpat.cpp`, adds atomic plist saves, and supports AppContainer sandboxes (`ALL APPLICATION PACKAGES` ACL + temp-directory fallback).
- **Reproducible Open-Source Database Pipeline (`Tools/BuildDatabase.py` + `KeyKeyDbCooker`):**
  - Builds `KeyKey.db` using the SHA-256 verified BSD-3-Clause KeyKey bootstrap lexicon layered with all upstream `DataTables/*.cin`, Bopomofo punctuations, associated phrases, and `CannedMessages.plist` (plus `--from-source-only` offline mode).
- **Per-Monitor DPI V2 Preferences & User Phrase Editor (`KeyKeyPreferences.exe`):**
  - `.NET Framework 4.8` (inbox on every Windows 11 PC) reading/writing `%APPDATA%\Yahoo! KeyKey\com.yahoo.KeyKey*.plist` atomically with live reload signaling, integrated User Phrase Editor (`KeyKeyPhraseHelper.dll`) with polyphone lookup/import/export, and `.cin` table installer.

## Building & Testing from Source (MSVC 2019+ BuildTools, CMake, Ninja, Python 3)

```powershell
# 1. Configure & build x64 + KeyKeyDbCooker + KeyKeyPreferences.exe
Tools\Build-KeyKeyWin.bat x64

# 2. Cook KeyKey.db and stage upstream .cin tables into build\data
python Tools\BuildDatabase.py --cooker build-x64\KeyKeyDbCooker.exe --repo-root . --output build\data\Databases\KeyKey.db
New-Item -ItemType Directory -Path build\data\DataTables -Force | Out-Null
Copy-Item YahooKeyKey-Source-1.1.2528\DataTables\*.cin -Destination build\data\DataTables -Force

# 3. Run x64 CTest suite (KeyKeyCoreTests, KeyKeyTsfTests, KeyKeyPreferencesSelfTest)
ctest --test-dir build-x64 --output-on-failure

# 4. Configure, build & test x86 (Win32 WOW64 support)
Tools\Build-KeyKeyWin.bat x86
ctest --test-dir build-x86 --output-on-failure

# 5. Stage distributable Windows 11 bundle
powershell -ExecutionPolicy Bypass -File Packaging\Windows\Stage-Distribution.ps1
```

## Installing on Windows 11

Run from an elevated PowerShell prompt (or let the script prompt for UAC):

```powershell
powershell -ExecutionPolicy Bypass -File dist\KeyKeyWin\Install-KeyKeyWin.ps1
```

Press `Win + Space` to switch to **Yahoo! KeyKey (奇摩輸入法)**.

To uninstall cleanly (preserving your `%APPDATA%\Yahoo! KeyKey` preferences and user phrases):

```powershell
powershell -ExecutionPolicy Bypass -File "$env:ProgramFiles\KeyKeyWin\Uninstall-KeyKeyWin.ps1"
```

## License

Derived from `YahooArchive/KeyKey` under the New BSD (3-Clause) License. See [LICENSE.txt](LICENSE.txt) and [README.txt](README.txt).
