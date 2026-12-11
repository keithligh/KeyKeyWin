# System Knowledge — KeyKeyWin (Windows 11 TSF Port)

Verified platform invariants and engine contracts discovered during the modernization of Yahoo! KeyKey for Windows 11.

## 1. Shifted ASCII `keyCode` Contract in `KeyKeyCore`
- **Truth:** `OVIMSmartMandarin` and `Formosa::Mandarin::BopomofoReadingBuffer` dispatch Bopomofo vs punctuation from `OVKey::keyCode()` itself, not only from `OVKeyMask::Shift`. Sending `keyCode = ','` with `Shift` still maps to `ㄝ`; `Shift + ,` must supply `keyCode = '<'` with `OVKeyMask::Shift` to produce full-width `，`.
- **Reader:** `Tests/KeyKeyCoreTests.cpp`

## 2. Explicit `WIN32` Preprocessor Macro Required on MSVC
- **Truth:** Upstream `OpenVanilla` and `PlainVanilla` headers guard Windows paths with `#ifdef WIN32` / `#ifndef WIN32`, whereas MSVC only predefines `_WIN32`. Every CMake target linking `KeyKeyCore` must explicitly define `WIN32` (in addition to `UNICODE`, `_UNICODE`, `NOMINMAX`, `OV_USE_SQLITE`, `XML_STATIC`).
- **Reader:** `CMakeLists.txt`, `Tests/KeyKeyCoreTests.cpp`

## 3. SQLite 3.6.11 Read-Write Main Connection & UI-Thread `busy_timeout`
- **Truth:** `OVIMSmartMandarin` attaches or writes to `SmartMandarinUserData.db` alongside the system lexicon DB; opening the main connection read-only causes bundled SQLite 3.6.11 to reject writes on attached databases or `BEGIN IMMEDIATE`. Validate `KeyKey.db` read-only first, then open read-write (or separate user DB connection cleanly) and cap `sqlite3_busy_timeout` at `200` ms on the TSF UI thread so focus switches never freeze host applications.
- **Reader:** `Tests/KeyKeyCoreTests.cpp`

## 4. TSF `Deactivate` Persistence, Dual `x64`/`x86` DLLs, and Scoped AppContainer ACLs
- **Truth:** Learned user bigrams and candidate overrides flush when `PVLoaderContext` / `KeyKeyEngineSession` tears down during TSF `Deactivate`. On 64-bit Windows 11, both `KeyKeyTSF64.dll` (native 64-bit apps) and `KeyKeyTSF32.dll` (WOW64 32-bit apps) must be built and registered, and `%APPDATA%\KeyKey` must grant `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) read/execute on the root and `DataTables` subtree while restricting Modify + Low-IL write access strictly to root-level files (`*.plist`, `UserData.db`) and `OVIMMandarinPackage` (preventing sandboxed apps from injecting `.cin` tables into `DataTables\Generic`, and falling back cleanly to `GetTempPathW()` inside uninitialized AppContainers).
- **Reader:** `WindowsModern/Core/KeyKeyEngine.cpp`, `Packaging/Windows/Install-KeyKeyWin.ps1`, `Tests/KeyKeyCoreTests.cpp`, `Tests/KeyKeyTsfTests.cpp`

## 5. MSVC `/utf-8` Required Across All Native Targets Despite UTF-8 Host Code Page
- **Truth:** Windows 11 hosts with Beta UTF-8 system locale (`CodePage=65001`) mask missing `/utf-8` on BOM-less UTF-8 C++ files containing CJK wide literals (such as `L"。"` in `WindowsModern/Core/KeyKeyEngine.cpp`); on standard `CP1252` or `CP950` Windows build hosts, MSVC misdecodes BOM-less UTF-8 literals unless `/utf-8` is set `PUBLIC` on `KeyKeyCore`.
- **Reader:** `CMakeLists.txt`, `Tests/KeyKeyCoreTests.cpp`
