# Walkthrough Artifact — Yahoo! KeyKey Windows 11 TSF Modernization

- **Plan & RCAs:** [Implementation_Plan_Win11TsfModernization.md](Implementation_Plan_Win11TsfModernization.md), [Reasoning_Artifact_Win11TsfModernization.md](Reasoning_Artifact_Win11TsfModernization.md), [System_Impact_Win11TsfModernization.md](System_Impact_Win11TsfModernization.md)
- **System Knowledge:** [SYSTEM_KNOWLEDGE.md](../../SYSTEM_KNOWLEDGE.md)
- **Deferral Ledger:** [DEFERRED.md](../DEFERRED.md) (`DEF-001` — elevated UAC `regsvr32` desktop installation & live Windows 11 app verification)
- **Poet Audit Conversation:** `cd0c2b24-8bb0-40a8-9ff1-e6f0b7fa59df`

## 1. Objective & Architecture Delivered

Ported and modernized open-source `YahooArchive/KeyKey` (`1.1.2528`, BSD-3-Clause) to run natively on Windows 11 (`x64` & `x86` WOW64) by replacing the obsolete IMM32 `.ime` + MS-RPC + C++/CLI `.NET 2.0` `BaseIMEServer.exe` + VS 2005 / commercial `sqlite-cerod-see` stack with:

1. **Modernized `KeyKeyCore` (`WindowsModern/Core/*` + canonical upstream fixes):**
   - Compiles upstream `OpenVanilla`, `PlainVanilla`, `Formosa`, `Manjusri`, `OVIMMandarin` (Smart Mandarin 好打注音, Traditional Mandarin 傳統注音, Associated Phrases), `OVIMGeneric` (Cangjie 倉頡, Simplex 簡易/速成, custom `.cin` tables), `OVAFBopomofoCorrection`, `OVAFEval`, `OVAFReverseLookup`, `OVOFFullWidthCharacter`, and `OVOFHanConvert` (TC2SC) with MSVC C++17 and unencrypted thread-safe SQLite 3 (`SQLITE_THREADSAFE=1`) + static `/MT` CRT.
   - Canonical upstream fixes:
     - `PVPropertyListExpat.cpp`: replaced thread-unsafe `static string* stringBuffer` with per-instance `m_stringBuffer` and made `WritePlist` atomic via unique per-thread temp file + `MoveFileExW`.
     - `OVFileHelper.h`: upgraded `OVPathHelper::TimestampForPath` on `WIN32` from 1-second `_wstat` to 100ns NTFS `GetFileAttributesExW` (`m_timestamp`, `m_subtimestamp`) so rapid same-second plist updates hot-reload deterministically across processes and AppContainers.
     - `OVIMSmartMandarin.cpp`, `OVIMGeneric.cpp`, `OVLoaderUserPersistence.cpp`, `BPMFUserPhraseHelper.cpp`: guarded commercial SQLite SEE / `Minotaur.h` calls behind `#ifdef`, added 200ms `sqlite3_busy_timeout`, fixed leaked statements/buffers, guarded empty wildcard strings, and allowed unknown `Ctrl+*` shortcuts to pass through when idle.
     - `StaticPack.{h,cpp}`: fixed MSVC C++17 extra qualification, registered `OVAFReverseLookupPackage`, and gated obsolete `YKAFOneKeyPackage` under `#ifdef KEYKEY_ENABLE_LEGACY_ONEKEY`.
   - `WindowsModern/Core/KeyKeyEngine.{h,cpp}` & `PhraseBridge.{h,cpp}`: thread-safe runtime & per-context session facade, shifted ASCII translation (`Shift + ,` -> `'<'` -> `，`), AppContainer `ALL APPLICATION PACKAGES` ACL + temp-dir fallback, same-second multi-process config reload, `CannedMessages.plist` symbol/canned-phrase loader, and 7-function C-ABI user phrase bridge (`KeyKeyPhraseHelper.dll`).
2. **Reproducible Open-Source Lexicon Database Pipeline (`Tools/KeyKeyDbCooker.cpp`, `Tools/BuildDatabase.py`):**
   - Builds 11-table `KeyKey.db` using immutable pinned commit `53ffead237c292ae75ad3e62efb13351e0ee980a` and hardcoded `PINNED_SEED_SHA256` (`81eeff64aa378707633229bfefb994984e1b64cd1c36d6798ba5978c173f94d2`) layered with upstream `DataTables/*.cin`, Bopomofo punctuations, associated phrases, and `CannedMessages.plist`.
   - Fails loudly (`SeedIntegrityError`, exit code `2`) on SHA-256 mismatch while supporting offline `--from-source-only` cooking from upstream source tables.
3. **Native Windows 11 TSF COM Servers (`WindowsModern/TSF/*` -> `KeyKeyTSF64.dll` & `KeyKeyTSF32.dll`):**
   - Registers all 7 Windows 11 TSF categories (`TIP_KEYBOARD`, `IMMERSIVESUPPORT`, `SYSTRAYSUPPORT`, `UIELEMENTENABLED`, `INPUTMODECOMPARTMENT`, `COMLESS`, `DISPLAYATTRIBUTEPROVIDER`) with `hklSubstitute = nullptr`.
   - Inline composition with dual display attributes (`TF_LS_DOT` input + `TF_LS_SOLID` target clause bounded with `TF_HALTCOND`), TSF `OnTestKeyDown`/`OnTestKeyUp` Shift-tap gating with `OnPreservedKey` (`Shift+Space`) isolation, Windows 11 taskbar `GUID_LBI_INPUTMODE` button adapting to Dark/Light taskbars, fullscreen UILess `ITfCandidateListUIElement`, and Per-Monitor DPI-aware Direct2D/DirectWrite `CandidateWindow`, `NotifyWindow`, and `SymbolWindow` (96-DPI render target lock preventing HiDPI double-scaling, destination-monitor DPI sizing, rounded corners, work-area clamping).
4. **Modernized `.NET Framework 4.8` Preferences & User Phrase Editor (`WindowsModern/Preferences/*` -> `KeyKeyPreferences.exe`):**
   - Per-Monitor DPI V2 (`app.manifest`), 3 UI locales (`zh-TW`, `zh-CN`, `en`), canonical `OVIMGeneric` plist keys (`ComposeWhileTyping`, `MatchOneChar`, `MatchZeroOrMoreChar`), integrated User Phrase Editor (`KeyKeyPhraseHelper.dll`) with polyphone lookup/import/export and visible error banner, and custom `.cin` installation into `%APPDATA%\Yahoo! KeyKey\DataTables\Generic\` with `PrimaryInputMethod` preservation.
5. **Build, Verification & Packaging (`CMakeLists.txt`, `Tools/Build-KeyKeyWin.bat`, `Tests/*`, `Packaging/Windows/*`, `README.md`):**
   - Unified `x64` & `x86` CMake/Ninja build linking static `/MT` CRT so staged DLLs depend strictly on inbox Windows 11 system DLLs.
   - Staging (`Stage-Distribution.ps1`) and Windows 11 elevation-propagating install/uninstall scripts (`Install-KeyKeyWin.ps1`, `Uninstall-KeyKeyWin.ps1`).

## 2. Observed Verification Proof

- **Lexicon Database (`Tools/BuildDatabase.py` + `KeyKeyDbCooker.exe`):**
  - Pinned seed mode: `build/data/Databases/KeyKey.db` (`11,280,384` bytes, `PRAGMA quick_check == ok`, `version=2.0.0-win11`, `unigrams=22,570`, `bigrams=44`, `associated_phrases=2,133`, `Mandarin-bpmf-cin=98,336`, `Generic-cj-cin=82,939`, `Generic-simplex-cin=63,300`, `Punctuations-cj-halfwidth-cin=36`, `Punctuations-cj-mixedwidth-cin=38`, `BopomofoCorrection-bopomofo-correction-cin=137`, `prepopulated_service_data=2`, `cooked_information=1`).
  - Offline `--from-source-only` mode: `11,190,272` bytes, `PRAGMA quick_check == ok`, `unigrams=22,057`, `bigrams=44`, `associated_phrases=2,098`, all 11 tables non-empty.
  - Tamper rejection test: monkeypatched tampered download raised `SeedIntegrityError` and returned exit code `2` with `ERROR: Pinned SHA-256 mismatch...` (zero silent fallback).
- **`x64` Release CTest (`build-x64`, static `/MT` CRT):** `100% tests passed, 0 tests failed out of 3` (3.68s)
  - `KeyKeyCoreTests`: 47/47 assertions passed (Formosa Bopomofo, shifted `<` -> `，`, unshifted `,` -> `ㄝ`, SmartMandarin `su3cl3` -> `你好`, TC2SC, TraditionalMandarin, Cangjie, Simplex, PhraseBridge CRUD/lookup/export/import, `CannedMessages.plist`, custom `DataTables\Generic\customtest.cin` discovery & typing `測試成功`, same-second unforced loader + module plist hot-reload, `FILE_ATTRIBUTE_READONLY` `KeyKey.db`).
  - `KeyKeyTsfTests` (`KeyKeyTSF64.dll`): 47/47 assertions passed (COM exports/class factory/7 TSF interfaces, dual display attributes, `DllCanUnloadNow == S_OK`, idle passthrough, `Shift+Space` Full-Width `U+3000`, real `OnTestKeyDown->OnTestKeyUp->OnKeyUp` Shift-tap toggle, `Shift+Right` and `OnPreservedKey(Shift+Space)` pending-tap cancellation, multi-context isolation, `Ctrl+\`, Direct2D 96-DPI lock on `CandidateWindow`/`NotifyWindow`/`SymbolWindow`, dark/light `LangBarButton` `HICON`s, work-area clamping, mock COM `ITfRange` `ApplyDisplayAttributesToRange` zero-overshoot & `TF_HALTCOND` clamping).
  - `KeyKeyPreferencesSelfTest`: passed (3 locales, plist atomic round-trip, canonical `OVIMGeneric` keys, `InstallCinFile` -> `DataTables\Generic\`, custom `.cin` `PrimaryInputMethod` preservation, native `KeyKeyPhraseHelper.dll` CRUD/export/import/`好` lookup).
- **`x86` (Win32 WOW64) Release CTest (`build-x86`, static `/MT` CRT):** `100% tests passed, 0 tests failed out of 2` (3.26s)
  - `KeyKeyCoreTests`: 47/47 assertions passed.
  - `KeyKeyTsfTests` (`KeyKeyTSF32.dll`): 47/47 assertions passed.
- **Staged Bundle & Binary Inspection (`Packaging/Windows/Stage-Distribution.ps1` + `dumpbin /exports /dependents`):**
  - All 17 files staged cleanly in `dist/KeyKeyWin/` (`KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, `KeyKeyPreferences.exe`, `Databases/KeyKey.db`, 9 `DataTables/*.cin`, `Install-KeyKeyWin.ps1`, `Uninstall-KeyKeyWin.ps1`, `LICENSE.txt`).
  - Undecorated COM exports verified on `KeyKeyTSF64.dll` and `KeyKeyTSF32.dll`; all 7 undecorated `KeyKeyPhrase_*` exports verified on `KeyKeyPhraseHelper.dll`.
  - Runtime `/dependents` confirmed strictly inbox Windows 11 system DLLs (zero `VCRUNTIME140.dll` or `MSVCP140.dll`).

## 3. Verification Boundary & Independent Audit

- Automated Direct2D/DirectWrite rendering, COM interfaces, and WinForms UI construction were exercised inside CTest on Windows 11, while machine-global elevated UAC `regsvr32` installation and interactive typing/visual checks across live desktop apps (New Notepad, Edge, Windows Terminal, Start Menu) are gated on Human Architect approval and tracked as `DEF-001` in [DEFERRED.md](../DEFERRED.md).
- Independent read-only `asga-poet` audit (`cd0c2b24-8bb0-40a8-9ff1-e6f0b7fa59df`) audited all derived outcomes, fixes, tests, binaries, and ledgers and returned `VERDICT: APPROVE`.

VERDICT: APPROVE
