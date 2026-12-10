# System Impact — Yahoo! KeyKey Windows 11 TSF Modernization

## 1. Surfaces Touched

- **Core C++ Engine (`YahooKeyKey-Source-1.1.2528/Frameworks/*`, `ModulePackages/*`, `WindowsModern/Core/*`):**
  - Thread-safe atomic XML plist parser/writer (`PVPropertyListExpat.cpp`).
  - Unencrypted standard SQLite3 user phrase DB support & bounded busy timeout (`OVIMSmartMandarin.cpp`).
  - Static module package registry with reverse lookup (`StaticPack.{h,cpp}`).
  - Unified thread-safe runtime & session facade (`KeyKeyEngine.{h,cpp}`) and C-ABI user phrase library (`PhraseBridge.{h,cpp}`).
- **Lexicon Database Pipeline (`Tools/KeyKeyDbCooker.cpp`, `Tools/BuildDatabase.py`):**
  - Reproducible SQLite database (`KeyKey.db`) replacing commercial `sqlite-cerod-see` + missing `SinicaCorpus` pipeline.
- **Windows 11 Input Method Frontend (`WindowsModern/TSF/*`):**
  - Dual-architecture (`x64` & `x86`) in-process TSF COM server (`KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`) replacing legacy IMM32 `.ime` + MS-RPC `BaseIMEServer.exe`.
  - Native Direct2D/DirectWrite DPI-aware `CandidateWindow`, `NotifyWindow`, `SymbolWindow`, `UIElement`, and `LangBarButton` (`GUID_LBI_INPUTMODE`).
- **Preferences & User Phrase Editor (`WindowsModern/Preferences/*`):**
  - `.NET Framework 4.8` Per-Monitor DPI V2 `KeyKeyPreferences.exe` with integrated User Phrase Editor (`KeyKeyPhraseHelper.dll`) and `.cin` importer.
- **Build, Tests & Packaging (`CMakeLists.txt`, `Tests/*`, `Packaging/Windows/*`, `README.md`):**
  - Modern CMake + Ninja build replacing VS2005 `.sln`/`.vcproj` and WiX v2; automated `x64`/`x86` CTest suites; PowerShell Windows 11 installer/uninstaller.

## 2. Consumers Traced

- **64-bit Modern Windows 11 Hosts** (Notepad, Edge, Windows Terminal, Explorer, Start Menu, UWP/WinUI3, VS Code): Load `KeyKeyTSF64.dll` in-process via COM/TSF with `IMMERSIVESUPPORT`, `SYSTRAYSUPPORT`, `UIELEMENTENABLED`, and `ALL APPLICATION PACKAGES` ACL on `%APPDATA%\Yahoo! KeyKey`.
- **32-bit WOW64 Hosts** (32-bit Win32 apps/games): Load `KeyKeyTSF32.dll` sharing the exact same `Databases\KeyKey.db` and `%APPDATA%\Yahoo! KeyKey\*.plist` + `SmartMandarinUserData.db`.
- **Fullscreen Games (UILess Mode):** Consume `ITfCandidateListUIElement` via `ITfUIElementMgr` when host requests `bShow == FALSE`.
- **Windows 11 Settings / Language Options:** Invokes `ITfFnConfigure::Show` -> launches `KeyKeyPreferences.exe`.
- **Preferences & Phrase Editor:** Reads/writes `%APPDATA%\Yahoo! KeyKey\com.yahoo.KeyKey*.plist` and `OVIMMandarinPackage\SmartMandarinUserData.db`, signaling `Local\KeyKeyWinConfigReloadEvent` consumed by active `KeyKeyEngineRuntime` instances.

## 3. Cascade Risks

- **Multi-threaded COM/TSF calls:** Mitigated by `std::recursive_mutex` in `KeyKeyEngineRuntime`, removing global `static string* stringBuffer` in `PVPropertyListExpat.cpp`, and `SQLITE_THREADSAFE=1`.
- **Concurrent SQLite access across processes (x64 host + x86 host + Phrase Editor):** Mitigated by `sqlite3_busy_timeout(200)` in TSF UI thread, atomic temp-file writes for `.plist`, and separate user DB connection.
- **AppContainer permission denials:** Mitigated by applying `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) ACL + Low-IL label on `%APPDATA%\Yahoo! KeyKey` and automatic fallback to `GetTempPathW()` when running inside uninitialized sandboxes.
- **DLL file locking during upgrades:** Mitigated in `Install-KeyKeyWin.ps1` by staging versioned runtime paths or scheduling safe replacement on reboot.

## 4. Verification Evidence

- **Database Cooking (`Tools/BuildDatabase.py` + `KeyKeyDbCooker.exe`):**
  - Default seeded mode (immutable pinned commit `53ffead237c292ae75ad3e62efb13351e0ee980a` and hardcoded `PINNED_SEED_SHA256 = 81eeff64aa378707633229bfefb994984e1b64cd1c36d6798ba5978c173f94d2` + upstream `DataTables/*.cin` + `CannedMessages.plist`): `build/data/Databases/KeyKey.db` (`11,280,384` bytes, `PRAGMA quick_check == ok`, `version=2.0.0-win11`, `unigrams=22,570`, `bigrams=44`, `associated_phrases=2,133`, `Mandarin-bpmf-cin=98,336`, `Generic-cj-cin=82,939`, `Generic-simplex-cin=63,300`, `Punctuations-cj-halfwidth-cin=36`, `Punctuations-cj-mixedwidth-cin=38`, `BopomofoCorrection-bopomofo-correction-cin=137`, `prepopulated_service_data=2`, `cooked_information=1`).
  - SHA-256 tamper rejection verified (`SeedIntegrityError` exits `2` loudly and is never swallowed by network offline fallback).
  - Offline `--from-source-only` mode verified: `11,190,272` bytes, `PRAGMA quick_check == ok`, `unigrams=22,057`, `bigrams=44`, `associated_phrases=2,098`, all 11 required tables populated.
- **x64 Release Build & CTest (`build-x64`, static `/MT` CRT):** `100% tests passed, 0 tests failed out of 3` (`KeyKeyCoreTests` 47/47 assertions including custom `DataTables\Generic\customtest.cin` loading, same-second unforced loader + module plist hot-reload via 100ns NTFS `OVPathHelper::TimestampForPath`, and `FILE_ATTRIBUTE_READONLY` `KeyKey.db`; `KeyKeyTsfTests` 47/47 assertions against `KeyKeyTSF64.dll` including real TSF `OnTestKeyDown->OnTestKeyUp->OnKeyUp` Shift-tap, `Shift+Right` cancellation, `OnPreservedKey(Shift+Space)` Shift-tap isolation, Direct2D 96-DPI lock on all 3 popup windows, and mock COM `ITfRange` `ApplyDisplayAttributesToRange` zero-overshoot & `TF_HALTCOND` clamping; `KeyKeyPreferencesSelfTest` 3 locales + canonical `OVIMGeneric` plist keys + `InstallCinFile` `DataTables\Generic\` + custom `.cin` `PrimaryInputMethod` preservation + `KeyKeyPhraseHelper.dll` CRUD/import/export/lookup).
- **x86 (Win32 WOW64) Release Build & CTest (`build-x86`, static `/MT` CRT):** `100% tests passed, 0 tests failed out of 2` (`KeyKeyCoreTests` 47/47 assertions, `KeyKeyTsfTests` 47/47 assertions against `KeyKeyTSF32.dll`).
- **Distribution Staging, Binary Exports & Self-Contained Dependents (`Packaging/Windows/Stage-Distribution.ps1` + `dumpbin /exports /dependents`):**
  - Staged all 17 files in `dist/KeyKeyWin/` (`KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, `KeyKeyPreferences.exe`, `Databases/KeyKey.db`, 9 `DataTables/*.cin`, `Install-KeyKeyWin.ps1`, `Uninstall-KeyKeyWin.ps1`, `LICENSE.txt`).
  - Verified exact undecorated COM exports (`DllCanUnloadNow`, `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer`) on both `KeyKeyTSF64.dll` and `KeyKeyTSF32.dll`, and all 7 `KeyKeyPhrase_*` C-ABI exports on `KeyKeyPhraseHelper.dll`.
  - Verified `/dependents`: ONLY inbox Windows 11 system DLLs (`ole32.dll`, `OLEAUT32.dll`, `ADVAPI32.dll`, `USER32.dll`, `GDI32.dll`, `SHELL32.dll`, `d2d1.dll`, `DWrite.dll`, `dwmapi.dll`, `KERNEL32.dll` for TSF DLLs; `SHELL32.dll`, `KERNEL32.dll` for `KeyKeyPhraseHelper.dll`) — zero external `VCRUNTIME140.dll` / `MSVCP140.dll` runtime dependencies.
- **Deferred Live Machine Action:** Elevated UAC `regsvr32` installation & live Windows 11 desktop typing check tracked in `docs/governance/DEFERRED.md` (`DEF-001`, targeting `Packaging/Windows/Install-KeyKeyWin.ps1`).
