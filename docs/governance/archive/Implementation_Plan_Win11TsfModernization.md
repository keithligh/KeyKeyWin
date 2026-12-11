# Implementation Plan — Port & Modernize Yahoo! KeyKey for Windows 11

## 1. Verbatim Request & Scope Check

> The windows version of Yahoo Key Key no longer works with latest win11. 
> 
> I want to port the project and modernaize it to work with latest Win11:
> 
> https://github.com/YahooArchive/KeyKey

- **Scope Size:** Full Windows 11 modernization port (`KeyKeyCore` C++17 static library, reproducible `KeyKey.db` cooker, dual-architecture `x64` + `x86` native Windows 11 TSF Text Input Processor DLLs with Direct2D/DirectWrite UI, modernized `.NET Framework 4.8` Per-Monitor DPI V2 Preferences & User Phrase Editor, Windows 11 install/uninstall/staging scripts, and automated CTest verification suites).
- **Scope Check:** Every deliverable directly addresses porting and modernizing the Windows version of `YahooArchive/KeyKey` to work reliably on Windows 11 (`10.0.26300`), while retiring dead IMM32/RPC/CEROD/VS2005 legacy pieces cleanly without modifying macOS targets.

## 2. Objective & Forensic Link

- **Objective:** Deliver a production-grade, self-contained, buildable and testable Windows 11 (`x64` + `x86`) port of Yahoo! KeyKey preserving its core OpenVanilla / Formosa / Manjusri input methods (Smart Mandarin 好打注音, Traditional Mandarin 傳統注音, Cangjie 倉頡, Simplex 簡易/速成, custom `.cin` tables, Bopomofo Correction, Associated Phrases, Reverse Lookup, Evaluator, Full-Width, Simplified Chinese output) under a native Text Services Framework (TSF) architecture with Windows 11 UI polish and full user preferences/phrase management.
- **Forensic RCA:** [Reasoning_Artifact_Win11TsfModernization.md](Reasoning_Artifact_Win11TsfModernization.md)

## 3. SSOT Map

| Slot | Canonical Authority |
| :--- | :--- |
| **Product Truth** | Verbatim Human Architect request above + upstream `YahooArchive/KeyKey` (`1.1.2528`, BSD-3-Clause) behavior and `%APPDATA%\Yahoo! KeyKey\com.yahoo.KeyKey*.plist` settings schema |
| **Plan** | `docs/governance/Implementation_Plan_Win11TsfModernization.md` + `docs/governance/System_Impact_Win11TsfModernization.md` |
| **Owners** | `CMakeLists.txt` (build graph); `WindowsModern/Core/KeyKeyEngine.{h,cpp}` (thread-safe engine runtime/session & key translation); `WindowsModern/Core/PhraseBridge.{h,cpp}` (user phrase C-ABI); `Tools/KeyKeyDbCooker.cpp` & `Tools/BuildDatabase.py` (lexicon DB cooking); `WindowsModern/TSF/*` (Win11 TSF COM TIP, display attributes, LangBar, UIElement, D2D/DWrite popup windows); `WindowsModern/Preferences/*` (`.NET 4.8` Per-Monitor DPI V2 preferences & phrase editor); `Packaging/Windows/*` (staging & Win11 installer) |
| **Mirrors** | `README.md` (modernized build/install/architecture guide); `dist/KeyKeyWin/` (staged distributable bundle) |
| **Retirement** | Superseded for Windows 11 runtime: `Loaders/Windows-IMM/*` (legacy IMM32/MS-RPC/C++/CLI `.ime` & `BaseIMEServer.exe`), VS 2005 `Takao.sln` / `*.vcproj`, `ExternalLibraries/openssl-win32-x86`, commercial `sqlite-cerod-see`, and dead Yahoo `YKAFOneKey` URL launcher (upstream source tree retained untouched as historical reference outside the active CMake build) |

## 4. Planned Changes per File

### Modified Upstream Canonical Owners
- **Modify** `YahooKeyKey-Source-1.1.2528/Frameworks/OpenVanilla/Headers/OVFileHelper.h` — upgrade Windows `OVPathHelper::TimestampForPath` from 1-second `_wstat` to 100-nanosecond NTFS `GetFileAttributesExW` (`m_timestamp`, `m_subtimestamp`) so same-second plist reloads work deterministically across processes.
- **Modify** `YahooKeyKey-Source-1.1.2528/Frameworks/PlainVanilla/Source/PVPropertyListExpat.cpp` — eliminate thread-unsafe static `stringBuffer`; make `WritePlist` atomic via unique temp file + `MoveFileExW`.
- **Modify** `YahooKeyKey-Source-1.1.2528/ModulePackages/OVIMMandarin/OVIMSmartMandarin.cpp` — guard `ObtenirUserDonneCle`, `sqlite3_key`, and `sqlite3_rekey` behind `#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO`; set `sqlite3_busy_timeout(..., 200)` on user phrase DB.
- **Modify** `YahooKeyKey-Source-1.1.2528/ModulePackages/OVIMGeneric/OVIMGeneric.cpp` — guard empty `MatchOneChar`/`MatchZeroOrMoreChar` strings and set `sqlite3_busy_timeout(..., 200)` on dynamic-frequency user DB.
- **Modify** `YahooKeyKey-Source-1.1.2528/Loaders/CrossPlatform/OVLoaderUserPersistence.cpp` — guard `ObtenirUserDonneCle` / `sqlite3_key` behind `#ifdef OVLOADER_USE_SQLITE_CRYPTO` and free leaked `find` statement.
- **Modify** `YahooKeyKey-Source-1.1.2528/Frameworks/Manjusri/Source/BPMFUserPhraseHelper.cpp` — guard `Minotaur.h` and SQLite SEE `KEY %Q` behind `#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO` with standard C++ hex decoding and unencrypted `ATTACH DATABASE` support.
- **Modify** `YahooKeyKey-Source-1.1.2528/ModulePackages/StaticPack/StaticPack.h` & `StaticPack.cpp` — fix MSVC C++17 extra qualification; include `OVAFReverseLookupPackage`; gate obsolete `YKAFOneKeyPackage` under `#ifdef KEYKEY_ENABLE_LEGACY_ONEKEY`.
- **Modify** Upstream `OpenVanilla`/`PlainVanilla`/`Formosa`/`Manjusri`/`ModulePackages` headers/sources strictly as needed for MSVC 14.29 C++17 / `x64` / `UNICODE` clean compilation.

### Created Modernized Windows 11 Files
- **Create** `.gitignore` — ignore `.antigravity/`, `build*/`, `dist/`, temporary build outputs.
- **Create** `CMakeLists.txt` — unified `x64` + `x86` CMake/Ninja build graph for `KeyKeyCore`, `KeyKeyDbCooker`, `KeyKeyPhraseHelper`, `KeyKeyTSF` (`KeyKeyTSF64.dll` / `KeyKeyTSF32.dll`), `KeyKeyPreferences`, and CTest targets.
- **Create** `WindowsModern/Core/KeyKeyBuildConfig.h`, `WindowsModern/Core/KeyKeyEngine.h`, `WindowsModern/Core/KeyKeyEngine.cpp` — canonical Takao preprocessor definitions, thread-safe `KeyKeyEngineRuntime` & `KeyKeyEngineSession`, AppContainer ACL & fallback, plist hot-reload, shifted ASCII key translation, 46-key punctuation keyboard map.
- **Create** `WindowsModern/Core/PhraseBridge.h`, `WindowsModern/Core/PhraseBridge.cpp`, `WindowsModern/Core/KeyKeyPhraseHelper.def` — C-ABI user phrase management library backed by `Manjusri::LMDBHelper` + `Formosa::Mandarin::BPMFUserPhraseHelper`.
- **Create** `Tools/KeyKeyDbCooker.cpp`, `Tools/BuildDatabase.py`, `Tools/Build-KeyKeyWin.bat` — reproducible open-source `KeyKey.db` cooking pipeline (supports verified BSD-3-Clause `KeyKeySource.db` seed + offline pure-source mode) and non-interactive MSVC `vcvarsall.bat` build driver.
- **Create** `WindowsModern/TSF/Guids.h`, `ComServer.cpp`, `Registrar.cpp`, `KeyKeyTSF.def`, `KeyKeyTSF.rc`, `Resource.h` — COM server and Windows 11 TSF profile/category registration.
- **Create** `WindowsModern/TSF/TextService.h`, `TextService.cpp`, `EditSession.h`, `EditSession.cpp`, `DisplayAttribute.h`, `DisplayAttribute.cpp` — `ITfTextInputProcessorEx`, `ITfThreadMgrEventSink`, `ITfKeyEventSink`, `ITfCompositionSink`, `ITfDisplayAttributeProvider`, `ITfFnConfigure`, inline dual underlines, caret tracking.
- **Create** `WindowsModern/TSF/LangBarButton.h`, `LangBarButton.cpp` — Windows 11 taskbar `GUID_LBI_INPUTMODE` button, dark/light theme icon rendering, context menu.
- **Create** `WindowsModern/TSF/CandidateWindow.h`, `CandidateWindow.cpp`, `NotifyWindow.h`, `NotifyWindow.cpp`, `SymbolWindow.h`, `SymbolWindow.cpp`, `UIElement.h`, `UIElement.cpp` — Per-Monitor DPI-aware Win11 rounded-corner Direct2D/DirectWrite popup UI & UILess `ITfCandidateListUIElement`.
- **Create** `WindowsModern/Preferences/Program.cs`, `PlistStore.cs`, `PhraseNative.cs`, `PreferencesForm.cs`, `app.manifest` — `.NET Framework 4.8` Per-Monitor DPI V2 Preferences & User Phrase Editor with `--self-test`, `/phrases`, `/install-cin`, and live reload signaling.
- **Create** `Tests/KeyKeyCoreTests.cpp`, `Tests/KeyKeyTsfTests.cpp` — comprehensive `x64` and `x86` automated verification suites.
- **Create** `Packaging/Windows/Stage-Distribution.ps1`, `Install-KeyKeyWin.ps1`, `Uninstall-KeyKeyWin.ps1` — Windows 11 staging, ACL configuration, dual-arch `regsvr32` registration, Start Menu & Uninstall integration.
- **Create** `README.md` — accurate architecture, build, test, and Windows 11 installation documentation.

## 5. Anti-Overengineering Justification & Risks / Rollback

- **Justification:** Placing `KeyKeyCore` in-process inside the TSF DLL eliminates out-of-process RPC latency, AppContainer `ncalrpc` failures, UIPI `SendInput` breakage, and `.NET 2.0` / C++/CLI runtime dependencies while enabling native inline TSF composition. Using `.NET Framework 4.8` (inbox on all Windows 11 PCs) compiled via installed Roslyn `csc.exe` avoids requiring any extra SDK downloads for Preferences.
- **Risks & Mitigations:**
  - *Locked DLLs on upgrade:* `Install-KeyKeyWin.ps1` handles locked in-use DLLs cleanly via versioned runtime subfolder or delayed replacement.
  - *SQLite concurrency on UI thread:* 200ms `busy_timeout` + `std::recursive_mutex` + atomic plist writes prevent deadlocks and corruption.
  - *AppContainer sandboxes:* Explicit `ALL APPLICATION PACKAGES` ACL + temp-dir fallback guarantees UWP/Start Menu/Edge/WinUI3 never fail.
- **Rollback:** Upstream `YahooArchive/KeyKey` commit sits cleanly at the base of `main`; all new Windows 11 modernization modules live under `WindowsModern/`, `Tools/`, `Tests/`, `Packaging/`, and `CMakeLists.txt`, allowing clean git revert at any point.

## 6. Verification Plan

1. Cook `KeyKey.db` via `Tools/BuildDatabase.py` and verify non-empty row counts for `unigrams`, `bigrams`, `associated_phrases`, `Mandarin-bpmf-cin`, `Generic-cj-cin`, `Generic-simplex-cin`, `Punctuations-*`, `BopomofoCorrection-*`, `prepopulated_service_data`, and `cooked_information`.
2. Build **x64** Release via `Tools/Build-KeyKeyWin.bat x64` (MSVC `vcvarsall.bat amd64` + CMake/Ninja) and run `ctest --test-dir build-x64 --output-on-failure` (covering `KeyKeyCoreTests`, `KeyKeyTsfTests`, and `KeyKeyPreferencesSelfTest`).
3. Build **x86 (Win32)** Release via `Tools/Build-KeyKeyWin.bat x86` (MSVC `vcvarsall.bat x86` + CMake/Ninja) and run `ctest --test-dir build-x86 --output-on-failure` (covering `KeyKeyCoreTests` and `KeyKeyTsfTests`).
4. Run `Packaging/Windows/Stage-Distribution.ps1` and verify all staged binaries (`KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPreferences.exe`, `KeyKeyPhraseHelper.dll`, `Databases\KeyKey.db`, `DataTables\*.cin`, install/uninstall scripts) plus COM DLL exports via `dumpbin /exports`.
5. Check `.antigravity/asga-enforcement.log` for zero unresolved errors/blocks.
6. **Review by `the-poet` (`asga-poet` independent subagent) for Dignity and Harmony.**
