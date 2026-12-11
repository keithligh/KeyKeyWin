# System Impact — Remove Yahoo Code References

## 1. Surfaces Touched

- **Core C++ Engine (`WindowsModern/Core/KeyKeyBuildConfig.h`, `WindowsModern/Core/KeyKeyEngine.cpp`):**
  - Loader identifier (`"com.keykeywin.KeyKey"`), loader name (`"KeyKey"`), default roaming user directory (`%APPDATA%\KeyKey`), AppContainer temp fallback (`KeyKeyAppContainer`), fallback localized IM name, and mode-switch toast titles (`L"KeyKey"`).
- **Windows 11 TSF COM Server (`WindowsModern/TSF/{KeyKeyTSF.rc,Registrar.cpp,TextService.cpp,LangBarButton.cpp,SymbolWindow.cpp,UIElement.cpp}`):**
  - Embedded icon (`WindowsModern/Resources/KeyKey.ico`), Win32 `VS_VERSION_INFO` metadata, TSF profile description (`L"KeyKey"`), COM CLSID display name, `ITfFnConfigure::GetDisplayName`, taskbar `GUID_LBI_INPUTMODE` description & tooltip, symbol window caption, and UILess `ITfCandidateListUIElement` description.
- **Preferences & User Phrase Editor (`WindowsModern/Preferences/{PlistStore.cs,PreferencesForm.cs,Program.cs}`, `CMakeLists.txt`):**
  - Plist filename prefix (`PlistStore.VendorId = "com.keykeywin.KeyKey"`), `%APPDATA%\KeyKey` user config path, WinForms executable icon (`WindowsModern/Resources/KeyKey.ico`), window/theme/about UI labels, and `--self-test` verification.
- **Packaging & Installer Scripts (`Packaging/Windows/{Install-KeyKeyWin.ps1,Uninstall-KeyKeyWin.ps1}`):**
  - `%APPDATA%\KeyKey` AppContainer ACL target, Start Menu folder (`KeyKey`) & shortcut (`KeyKey Preferences.lnk`), HKLM Uninstall `DisplayName` / `Publisher`, and console messages.
- **Icon Asset & Automated Tests (`Tools/GenerateIcon.py`, `WindowsModern/Resources/KeyKey.ico`, `Tests/{KeyKeyCoreTests.cpp,KeyKeyTsfTests.cpp}`):**
  - Deterministic Yahoo-free Win32 `.ico` generation and regression assertions locking down the Yahoo-free runtime contracts.

## 2. Consumers Traced

- **Plist Settings Contract (`com.keykeywin.KeyKey*.plist` under `%APPDATA%\KeyKey`):**
  - Producer/Reader 1: `KeyKeyEngineRuntime` (`KeyKeyLoaderPolicy::loaderIdentifier`, `KeyKeyLoaderPolicy::propertyListPathForLoader`, `KeyKeyLoaderPolicy::propertyListPathFromIdentifier`, `ResolveDefaultUserDirectory`).
  - Producer/Reader 2: `KeyKeyPreferences.exe` (`PlistStore.VendorId`, `PlistStore.ResolveUserConfigDir`, `PlistStore.PathForModule`).
  - ACL & Directory Provisioner: `Packaging/Windows/Install-KeyKeyWin.ps1` (`$userDataDir`).
  - Test Verification: `Tests/KeyKeyCoreTests.cpp` (same-second hot-reload test) and `WindowsModern/Preferences/Program.cs` (`--self-test`).
  - All four consumers stay locked to `"com.keykeywin.KeyKey"` and `%APPDATA%\KeyKey`.
- **Start Menu Install/Uninstall Symmetry:**
  - `Install-KeyKeyWin.ps1` creates `ProgramData\Microsoft\Windows\Start Menu\Programs\KeyKey\KeyKey Preferences.lnk`; `Uninstall-KeyKeyWin.ps1` removes `ProgramData\Microsoft\Windows\Start Menu\Programs\KeyKey`.
- **Icon Resource Consumers:**
  - `WindowsModern/TSF/KeyKeyTSF.rc` (`IDI_KEYKEY_MAIN` registered into Windows TSF profile by `Registrar.cpp`) and `CMakeLists.txt` (`/win32icon:` on `KeyKeyPreferences.exe`) both consume `WindowsModern/Resources/KeyKey.ico`.
- **Upstream Build Path Contract (`YahooKeyKey-Source-1.1.2528`):**
  - Left intact at its existing path on disk so `CMakeLists.txt:25`, `Tools/BuildDatabase.py:119`, `Packaging/Windows/Stage-Distribution.ps1:51`, and untouched `README.md:35` continue working without disruption.

## 3. Cascade Risks & Mitigations

- **Plist filename or AppData mismatch between C++ engine and C# Preferences:** Would silently break Preferences writes and hot-reload. Mitigated by synchronized updates across `KeyKeyBuildConfig.h`, `KeyKeyEngine.cpp`, `PlistStore.cs`, `Install-KeyKeyWin.ps1`, `Program.cs`, and `KeyKeyCoreTests.cpp`, verified via end-to-end CTest runs on both `x64` and `x86`.
- **Resource compiler (`rc.exe`) or Roslyn (`csc.exe`) icon incompatibility:** PNG-compressed small `.ico` frames can fail in `rc.exe`. Mitigated by generating standard uncompressed 32-bit BGRA `BITMAPINFOHEADER` DIB entries (`16x16`, `32x32`, `48x48`) with valid 1bpp AND masks.
- **Accidental comment or documentation edits violating user scope:** Mitigated by reviewing full `git diff` after implementation to confirm zero comment lines or documentation files changed.
- **Open Deferral Check (`docs/governance/DEFERRED.md`):** `DEF-001` targets `Packaging/Windows/Install-KeyKeyWin.ps1` (elevated UAC `regsvr32` machine registration and interactive live-app typing check) and remains explicitly re-justified because machine-global COM/TSF installation requires explicit Human Architect UAC approval.

## 4. Verification Evidence

- Recorded after build, CTest (`x64` 3/3, `x86` 2/2), `Stage-Distribution.ps1`, binary ASCII/UTF-16LE scan, non-comment code scan, and independent `asga-poet` audit in `docs/governance/archive/Walkthrough_Artifact_RemoveYahooCodeReferences.md`.
