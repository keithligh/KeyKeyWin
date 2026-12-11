# Walkthrough Artifact — Remove Yahoo Code References

**Plan:** `docs/governance/archive/Implementation_Plan_RemoveYahooCodeReferences.md`
**System Impact:** `docs/governance/archive/System_Impact_RemoveYahooCodeReferences.md`
**Independent Auditor:** `asga-poet` (`b5d0fd2c-e892-48e6-84e9-c6bd504c2db5`)

## 1. Mission & Scope

- **Verbatim Human Architect Requests:**
  > remove all the "Yahoo" reference in the code. make sure not to break anything
  >
  > only inside the code and functions that uses Yahoo, not the comments or documents.
- **In-Scope Deliverables:**
  - Replace all runtime `"Yahoo"` and `"奇摩"` branding strings, vendor/loader identifiers (`com.yahoo.KeyKey`), AppData/AppContainer/Start Menu folder names, Win32 version resources, and embedded `Yahoo.ico` asset references across active modernized Windows 11 executable code, build/resource scripts, installer/uninstaller scripts, and unit tests.
  - Provide a deterministic pure-stdlib Win32 `.ico` generator (`Tools/GenerateIcon.py`) and clean multi-resolution icon (`WindowsModern/Resources/KeyKey.ico`).
  - Rebuild both `x64` and `x86`, pass all CTest suites, re-stage `dist/KeyKeyWin`, and verify `0` `"yahoo"`/`"奇摩"` hits in code and compiled binaries.
- **Explicit Exclusions (Per Human Architect Directive):**
  - All comments (`//`, `/* */`, `#`, `<# #>`, docstrings) and documentation/license files (`README.md`, `README.txt`, `LICENSE.txt`, `docs/SYSTEM_KNOWLEDGE.md`) were intentionally left untouched.
  - The upstream vendor archive directory path `YahooKeyKey-Source-1.1.2528` (referenced on disk by `CMakeLists.txt:25`, `Tools/BuildDatabase.py:119`, `Packaging/Windows/Stage-Distribution.ps1:51`, and untouched `README.md:35`) was preserved so existing build/docs commands remain unbroken and zero bytes from that path enter compiled binaries.

## 2. What Changed

- **`Tools/GenerateIcon.py` & `WindowsModern/Resources/KeyKey.ico` (Created):** Deterministic pure-stdlib generator producing an uncompressed 32-bit BGRA multi-resolution (`16x16`, `32x32`, `48x48`, 15,086 bytes) Windows 11 Fluent blue rounded-square `"K"` icon replacing `Yahoo.ico`.
- **`WindowsModern/Core/KeyKeyBuildConfig.h` & `WindowsModern/Core/KeyKeyEngine.cpp`:** Updated `PVLOADERPOLICY_LOADER_IDENTIFIER` / `kLoaderIdentifier` to `"com.keykeywin.KeyKey"`, `PVLOADERPOLICY_LOADER_NAME` / `kLoaderName` to `"KeyKey"`, roaming AppData path to `%APPDATA%\KeyKey`, AppContainer temp fallback to `KeyKeyAppContainer`, fallback localized IM name to `L"KeyKey"`, and mode-switch toast titles to `L"KeyKey"`.
- **`WindowsModern/Preferences/{PlistStore.cs,PreferencesForm.cs,Program.cs}`:** Synchronized `VendorId = "com.keykeywin.KeyKey"` and `%APPDATA%\KeyKey`, removed `"Yahoo!"`, `"YahooArchive/KeyKey"`, and `"奇摩"` from UI window title, candidate layout/theme labels, and About text literals, and asserted `com.keykeywin.KeyKey.plist` filename creation in `--self-test`.
- **`WindowsModern/TSF/{KeyKeyTSF.rc,Registrar.cpp,TextService.cpp,LangBarButton.cpp,SymbolWindow.cpp,UIElement.cpp}` & `CMakeLists.txt`:** Replaced `Yahoo.ico` with `WindowsModern/Resources/KeyKey.ico` (including `KeyKeyPreferences` `DEPENDS` tracking in `CMakeLists.txt`), updated `VS_VERSION_INFO` metadata (`CompanyName`, `FileDescription`, `LegalCopyright`, `ProductName`), and updated TSF registration, `ITfFnConfigure`, taskbar `GUID_LBI_INPUTMODE`, `SymbolWindow`, and `ITfCandidateListUIElement` strings to `KeyKey`.
- **`Packaging/Windows/{Install-KeyKeyWin.ps1,Uninstall-KeyKeyWin.ps1}`:** Synchronized `%APPDATA%\KeyKey` AppContainer ACL target, Start Menu folder (`KeyKey`) and shortcut (`KeyKey Preferences.lnk`), HKLM Uninstall `DisplayName`/`Publisher`, and console output strings while keeping all comments untouched.
- **`Tests/{KeyKeyCoreTests.cpp,KeyKeyTsfTests.cpp}`:** Updated hot-reload plist filenames to `com.keykeywin.KeyKey*.plist`, updated toast test title to `L"KeyKey"`, and added regression assertions for `PVLOADERPOLICY_LOADER_IDENTIFIER`, `PVLOADERPOLICY_LOADER_NAME`, mode-toggle toast title, `ITfFnConfigure::GetDisplayName`, `KeyKeyLangBarButton::GetInfo`/`GetTooltipString`, and `KeyKeyCandidateUIElement::GetDescription`.

## 3. Why This Is the Most Elegant Path

- Audited independently by `asga-poet` (`b5d0fd2c-e892-48e6-84e9-c6bd504c2db5`), confirming zero blockers, full SSOT synchronization of the plist and AppData contract across C++, C#, PowerShell, and CTest, strict adherence to the Human Architect's no-comments/no-documents scope boundary, and clean deterministic `.ico` generation with zero external tool dependencies.
- Non-blocking craft notes recorded by `asga-poet` for optional future cleanup: `kLoaderIdentifier`/`kLoaderName` in `KeyKeyEngine.cpp` can later reference `PVLOADERPOLICY_LOADER_IDENTIFIER`/`PVLOADERPOLICY_LOADER_NAME` directly, and comments/docs (`README.md`, `docs/SYSTEM_KNOWLEDGE.md`, comment lines in `Install-KeyKeyWin.ps1` and `KeyKeyCoreTests.cpp`) intentionally still reference legacy paths under the user's explicit no-comments/no-docs exclusion until a separate docs sync is requested.

## 4. Verification Performed

- **Icon generation & load check:** `python Tools\GenerateIcon.py --output WindowsModern\Resources\KeyKey.ico` produced `15,086` bytes (`16x16`, `32x32`, `48x48`, 32bpp BGRA); verified cleanly via `.NET` `System.Drawing.Icon` at all 3 sizes and compiled with zero warnings by `rc.exe` and Roslyn `csc.exe`.
- **`x64` build & CTest:** `cmd /c Tools\Build-KeyKeyWin.bat x64` + `ctest --test-dir build-x64 --output-on-failure --verbose` -> `3/3` passed (`KeyKeyCoreTests` 50/50 pass, `KeyKeyTsfTests` 51/51 pass, `KeyKeyPreferencesSelfTest` pass).
- **`x86` build & CTest:** `cmd /c Tools\Build-KeyKeyWin.bat x86` + `ctest --test-dir build-x86 --output-on-failure --verbose` -> `2/2` passed (`KeyKeyCoreTests` 50/50 pass, `KeyKeyTsfTests` 51/51 pass).
- **Distribution staging:** `powershell -NoProfile -ExecutionPolicy Bypass -File Packaging\Windows\Stage-Distribution.ps1` -> exit `0`, 17 files staged in `dist\KeyKeyWin`.
- **Binary byte scan (ASCII + UTF-16LE):** `dist\KeyKeyWin\KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, `KeyKeyPreferences.exe`, and `build-x64\KeyKeyDbCooker.exe` all reported `ASCII_yahoo=0, UTF16_yahoo=0, UTF16_kimo=0`.
- **Non-comment source scan:** `WindowsModern/**`, `Tests/**`, and `Packaging/Windows/{Install,Uninstall}-KeyKeyWin.ps1` reported `0` non-comment hits for `yahoo|奇摩|雅虎|5947`; `git diff` confirmed zero comment lines or documentation files were altered.
- **Visual verification disclosure:** `KeyKey.ico`, WinForms `KeyKeyPreferences.exe`, and Direct2D TSF popups (`CandidateWindow`, `NotifyWindow`, `SymbolWindow`) are native Windows desktop UI surfaces verified programmatically rather than via interactive desktop screenshot capture. I cannot verify visually. Please check.
- **Enforcement log (`.antigravity/asga-enforcement.log` since commit `33c98b7`):**
  - `2026-12-11 15:19:43 +0800` `shell-guard BLOCKED python -c`: occurred during read-only planning while inspecting `build/data/Databases/KeyKey.db` (`file:...?mode=ro`, zero file writes); re-run read-only with `# ASGA-ALLOW-SHELL-WRITE` (lines 11–13).
  - `2026-12-11 15:28:04 +0800` `post-turn auto-archive`: moved 4 closed prior `Win11TsfModernization` governance artifacts to `docs/governance/archive/`.
  - Zero unresolved `ERROR` or `BLOCKED` failures remain.

## 5. Deferred Items

- **`DEF-001` (`docs/governance/DEFERRED.md`, target `Packaging/Windows/Install-KeyKeyWin.ps1`) — Open, Re-Justified:** Elevated UAC `regsvr32` machine registration and interactive live-app typing/UI verification across Windows 11 desktop apps remain deferred because system-wide COM/TSF registration mutates machine-global `HKCR`/`HKLM`/`Program Files` state and requires explicit Human Architect UAC approval.
- No new deferrals introduced by this mission.

## 6. Verdict

VERDICT: APPROVE
