# Governance Learnings — KeyKeyWin

## 1. Scoped AppContainer User-Directory ACLs Must Exclude Executable/Table Subdirectories
- **Applies when:** Granting `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) access to a user `%APPDATA%` directory shared between desktop hosts and sandboxed Windows 11 AppContainer TSF hosts.
- **Wrong approach:** Applying `SUB_CONTAINERS_AND_OBJECTS_INHERIT` / `(OI)(CI)M` Modify permissions on the `%APPDATA%\KeyKey` root directory, which lets any sandboxed packaged app inject `.cin` tables into `DataTables\Generic` that desktop hosts load.
- **Evidence:** CodeRabbit PR #1 review finding (`CWE-732`, `WindowsModern/Core/KeyKeyEngine.cpp` & `Packaging/Windows/Install-KeyKeyWin.ps1`), verified and regression-tested in `Tests/KeyKeyCoreTests.cpp`.
- **Proven correction:** Grant `S-1-15-2-1` `(OI)(CI)RX` traversal, root non-inheritable `(RX,WD,DC)` + file-only `(OI)(NP)(IO)M` for atomic root `*.plist` temp-file replacements and `UserData.db`, `(OI)(CI)M` + Low-IL exclusively on `OVIMMandarinPackage`, and read/execute-only + Medium-IL on `DataTables` (revoking `S-1-15-2-1` on uninstall).
- **Reusable rule:** Never grant `ALL APPLICATION PACKAGES` container-inheritable write access above subdirectories containing plugin tables, scripts, or executable assets; scope file-only `(OI)(NP)(IO)` write grants to root config files and explicit `(OI)(CI)` write grants only to dedicated mutable data subfolders.
- **Encoded owner:** `WindowsModern/Core/KeyKeyEngine.cpp`, `Packaging/Windows/Install-KeyKeyWin.ps1`, `Tests/KeyKeyCoreTests.cpp`

## 2. Win32 `GetClassInfoExW` Requires `WNDCLASSEXW.cbSize` Before Class Reuse Lookups
- **Applies when:** Registering Win32 popup window classes inside an in-process COM/TSF DLL that can be activated and deactivated multiple times within the same host process.
- **Wrong approach:** Leaving `wc.cbSize = 0` until after `GetClassInfoExW(hInst, className, &wc)` returns false, causing `GetClassInfoExW` to fail on an already-registered class and subsequent `RegisterClassExW` to fail with `ERROR_CLASS_ALREADY_EXISTS`.
- **Evidence:** CodeRabbit PR #1 review finding on `CandidateWindow.cpp` and `NotifyWindow.cpp`, verified across multi-cycle `Deactivate()`/`Activate()` tests in `Tests/KeyKeyTsfTests.cpp`.
- **Proven correction:** Initialize `wc.cbSize = sizeof(wc)` and normalize `hInst` (`hInst ? hInst : GetModuleHandleW(nullptr)`) before calling `GetClassInfoExW`.
- **Reusable rule:** Always set `WNDCLASSEXW::cbSize = sizeof(WNDCLASSEXW)` prior to `GetClassInfoExW` whenever probing whether a Win32 window class is already registered in-process.
- **Encoded owner:** `WindowsModern/TSF/CandidateWindow.cpp`, `WindowsModern/TSF/NotifyWindow.cpp`, `WindowsModern/TSF/SymbolWindow.cpp`, `Tests/KeyKeyTsfTests.cpp`
