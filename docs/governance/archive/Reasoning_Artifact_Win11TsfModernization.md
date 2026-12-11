# Reasoning Artifact — Yahoo! KeyKey Windows 11 Incompatibility & Modernization

**Date:** 2026-12-11
**Repeat-Key:** problem=yahoo-keykey-win11-incompatibility · method=in-process-tsf-tip-with-modernized-keykeycore-and-open-sqlite-db
**Own-part:** Fresh upstream import of YahooArchive/KeyKey (1.1.2528); no prior local edits · ruled out — verified upstream Windows-IMM loader, VS2005 build files, and stripped CEROD/corpus dependencies directly in repository

## 1. The Symptom

The original Windows build of Yahoo! KeyKey (`YahooArchive/KeyKey`, `1.1.2528`) fails to build with modern Visual Studio toolchains and fails to function on Windows 11 (`10.0.26300`):
- Modern Windows 11 apps (WinUI 3, UWP, New Notepad, Windows Terminal, Edge/WebView2, Start Menu/Search, Settings) cannot activate or interact with legacy IMM32 `.ime` binaries.
- Out-of-process `ncalrpc` calls from AppContainer hosts fail with access denied, and `.NET Framework 2.0/3.5` + C++/CLI `/clr` mixed-mode binaries are absent/unsupported by default.
- Upstream source lacks commercial `sqlite-cerod-see` and `SinicaCorpus` inputs and relies on Visual Studio 2005 `.vcproj` v8.00 and WiX v2 projects.

## 2. The Root Cause

1. **Legacy IMM32 Architecture (`YahooKeyKey-Source-1.1.2528/Loaders/Windows-IMM/BaseIME`):**
   Implements legacy IMM32 (`ImeInquire`, `ImeProcessKey`, `ImmInstallIME` `.ime`), which Windows 11 CoreText/WinUI3/UWP hosts do not support. Modern Windows 11 requires an in-process COM Text Services Framework (TSF) TIP (`ITfTextInputProcessorEx`) registered with `GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT`, `GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT`, `GUID_TFCAT_TIPCAP_UIELEMENTENABLED`, `GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT`, `GUID_TFCAT_TIPCAP_COMLESS`, and `GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER` for both `x64` and `x86` (WOW64) hosts.
2. **Broken Cross-Process MS-RPC + Mixed-Mode C++/CLI Server (`BaseIMEServer.exe` / `RPCHelper.cpp`):**
   - `RPCHelper.cpp` calls `RpcServerUseProtseqEp(L"ncalrpc", ..., NULL)` with no Low-Integrity or `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) security descriptor, blocking sandboxed Windows 11 AppContainer hosts.
   - `BaseIMEServer` mixes C++/CLI `/clr` with `.NET 2.0` WinForms (`BaseIMEUI`) and uses `SendInput` (`BICRequestSendFakeKey` / `BICRequestSendPasteKey`), which is blocked across UIPI boundaries.
   - TSF inline composition (`ITfContext`, `ITfEditSession`, `ITfComposition`, `GUID_PROP_ATTRIBUTE`) is strictly in-process COM and must execute inside the TSF DLL.
3. **Unbuildable VS2005 Projects, Thread-Safety Defects & Stripped Commercial Assets:**
   - `Takao.sln` / `*.vcproj` are VS 2005 format v8.00; `openssl-win32-x86/lib/libeay32.lib` is 32-bit only.
   - `sqlite-cerod-see` and `SinicaCorpus` were omitted from the open-source archive; `OVIMSmartMandarin.cpp` invokes `ObtenirUserDonneCle`/`sqlite3_key`/`sqlite3_rekey` unless cleanly guarded by `#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO`.
   - `PVPropertyListExpat.cpp` stores `XML` character data in a thread-unsafe class-level `static string* stringBuffer`, risking memory corruption in multi-threaded TSF hosts.
4. **Pre-HiDPI / Pre-Win11 UI:**
   - Legacy WinForms candidate, status, and preference windows lack Per-Monitor DPI V2 awareness, Windows 11 rounded corners/theme awareness, and non-activating D2D/DWrite popup rendering.

## 3. The Evidence

- `YahooKeyKey-Source-1.1.2528/Loaders/Windows-IMM/BaseIME/BaseIME.cpp`: Exports IMM32 `ImeInquire`, `ImeProcessKey`, `ImeSelect`, `NotifyIME` and uses `SendInput` in `BICRequestSendFakeKey` / `BICRequestSendPasteKey`.
- `YahooKeyKey-Source-1.1.2528/Loaders/Windows-IMM/LFPlatform/Source/RPCHelper.cpp`: `RpcServerUseProtseqEp((RPC_WSTR)L"ncalrpc", maxCalls, (RPC_WSTR)realEndpointName.c_str(), NULL)` with null security descriptor.
- `YahooKeyKey-Source-1.1.2528/Loaders/Windows-IMM/BaseIMEServer/Main.cpp`: Mixed-mode C++/CLI (`#include <vcclr.h>`, `array<System::String^>^ args`, `BaseIMEUI` WinForms).
- `YahooKeyKey-Source-1.1.2528/Frameworks/PlainVanilla/Source/PVPropertyListExpat.cpp`: `static string* stringBuffer;` shared across parser invocations.
- `YahooKeyKey-Source-1.1.2528/ModulePackages/OVIMMandarin/OVIMSmartMandarin.cpp`: Calls `ObtenirUserDonneCle`, `sqlite3_key`, and `sqlite3_rekey` during user DB open.
- `YahooKeyKey-Source-1.1.2528/ExternalLibraries/sqlite-cerod-see/README.txt` and `DataSource-1.1.2528/*/README.txt`: Document omitted commercial CEROD extension and Sinica Corpus inputs.
- `YahooKeyKey-Source-1.1.2528/Takao.sln`: `Format Version 9.00` / `# Visual Studio 2005`.

## 4. The Resolution

Replace the legacy IMM32 + MS-RPC + C++/CLI frontend with a clean, native, in-process Windows 11 TSF architecture built with CMake + Ninja + MSVC 2019 (`x64` and `x86`):
- Cure `PVPropertyListExpat.cpp` thread-safety and atomic plist writes at the canonical owner; guard SEE crypto calls in `OVIMSmartMandarin.cpp`; expose static packages cleanly in `StaticPack.cpp` (adding `OVAFReverseLookupPackage`, gating obsolete `YKAFOneKeyPackage`).
- Wrap `KeyKeyCore` (`OpenVanilla`, `PlainVanilla`, `Formosa`, `Manjusri`, `ModulePackages`, standard `sqlite3`, `expat`) in a thread-safe `KeyKeyEngineRuntime` + `KeyKeyEngineSession` facade with AppContainer-safe `%APPDATA%\Yahoo! KeyKey` handling.
- Provide a reproducible open-source `KeyKey.db` cooker (`Tools/KeyKeyDbCooker.cpp` + `Tools/BuildDatabase.py`) supporting the BSD-3-Clause KeyKey Boneyard bootstrap seed and full offline cooking from upstream `DataTables/*.cin` and `Distributions/Takao/DataSource/{Addendum,Overrides}/*.txt`.
- Build native `KeyKeyTSF64.dll` and `KeyKeyTSF32.dll` implementing `ITfTextInputProcessorEx`, inline dual display attributes (`TF_LS_DOT` + `TF_LS_SOLID`), Windows 11 tray `ITfLangBarItemButton` (`GUID_LBI_INPUTMODE`), `ITfCandidateListUIElement` UILess support, and DPI-aware Windows 11 Direct2D/DirectWrite `CandidateWindow`, `NotifyWindow`, and `SymbolWindow`.
- Modernize `KeyKeyPreferences.exe` (`.NET Framework 4.8`, Per-Monitor DPI V2, integrated User Phrase Editor via `KeyKeyPhraseHelper.dll`, `.cin` table importer, atomic plist persistence + live reload signal).

## 5. Knowledge Preservation

Banked four proven invariants into `docs/SYSTEM_KNOWLEDGE.md` with explicit `Reader:` controls pointing to `CMakeLists.txt`, `Tests/KeyKeyCoreTests.cpp`, and `Tests/KeyKeyTsfTests.cpp`.
