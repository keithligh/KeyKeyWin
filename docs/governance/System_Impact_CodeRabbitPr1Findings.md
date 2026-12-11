# System Impact — Fix CodeRabbit PR #1 Findings (`81e05f0..26d1d16`)

## 1. Surfaces Touched

1. **Build & Database Pipeline (3 files):** `CMakeLists.txt`, `Tools/Build-KeyKeyWin.bat`, `Tools/BuildDatabase.py`.
2. **TSF Text Service, Registration & UI (16 files):** `WindowsModern/TSF/{Guids.h,Registrar.cpp,ComServer.h,CandidateWindow.h,CandidateWindow.cpp,NotifyWindow.cpp,LangBarButton.cpp,UIElement.h,UIElement.cpp,SymbolWindow.h,SymbolWindow.cpp,TextService.h,TextService.cpp,EditSession.cpp,DisplayAttribute.h,DisplayAttribute.cpp}`.
3. **Engine Core, Upstream Persistence/Phrase Helpers & Preferences UI (12 files):** `WindowsModern/Core/{KeyKeyEngine.h,KeyKeyEngine.cpp,PhraseBridge.h,PhraseBridge.cpp,KeyKeyPhraseHelper.def}`, `YahooKeyKey-Source-1.1.2528/Frameworks/Manjusri/Source/BPMFUserPhraseHelper.cpp`, `YahooKeyKey-Source-1.1.2528/Frameworks/PlainVanilla/{Headers/PVPropertyList.h,Source/PVPropertyListExpat.cpp}`, `WindowsModern/Preferences/{PhraseNative.cs,PlistStore.cs,PreferencesForm.cs,Program.cs}`.
4. **Windows Packaging Scripts (2 files):** `Packaging/Windows/{Install-KeyKeyWin.ps1,Uninstall-KeyKeyWin.ps1}`.
5. **Automated Test Suites & Docs/Governance Mirrors (7 files):** `Tests/{KeyKeyCoreTests.cpp,KeyKeyTsfTests.cpp}`, `README.md`, `docs/SYSTEM_KNOWLEDGE.md`, `docs/governance/DEFERRED.md`, `docs/governance/archive/{Walkthrough,System_Impact}_RemoveYahooCodeReferences.md` (plus global plugin rule `~/.gemini/config/plugins/windows-coderabbit-bridge/rules/AGENTS.md`).

## 2. Consumers Traced

- **`KeyKeyCore` PUBLIC `/utf-8` compile option (`CMakeLists.txt`):** Consumed transitively by `KeyKeyCore`, `KeyKeyDbCooker`, `KeyKeyPhraseHelper`, `KeyKeyTSF` (`64` & `32`), `KeyKeyCoreTests`, and `KeyKeyTsfTests`. Strict UTF-8 scan across all 254 compiled `.c`/`.cpp`/`.h`/`.cs`/`.rc` files verified `0` invalid UTF-8 compiled files.
- **`PVPropertyList::write()` & `WritePlist` return change (`void` -> `bool`):** Grep across `YahooKeyKey-Source-1.1.2528` and `WindowsModern` confirms all existing callers ignore the `void` return (expression statements), so returning `bool` is 100% source-compatible while allowing `KeyKeyEngineRuntime::setPrimaryInputMethod` and `OVLoaderUserPersistence` callers to inspect write success.
- **`PhraseBridge` C ABI (`KeyKeyPhraseHelper.dll`):** Consumed by `WindowsModern/Preferences/PhraseNative.cs` (`KeyKeyPreferences.exe`) and `Tests/KeyKeyCoreTests.cpp`. Existing C exports remain binary-compatible; additive `KeyKeyPhrase_DeletePhrase` is added simultaneously to `PhraseBridge.h`, `PhraseBridge.cpp`, `KeyKeyPhraseHelper.def`, and `PhraseNative.cs`.
- **`KeyKeyStepResult` (`WindowsModern/Core/KeyKeyEngine.h`):** Consumed by `WindowsModern/TSF/TextService.cpp`, `Tests/KeyKeyCoreTests.cpp`, and `Tests/KeyKeyTsfTests.cpp`. Any field added or read to distinguish composition-preserving actions from composition-clearing actions stays default-initialized and additive.
- **`%APPDATA%\KeyKey` ACL contract:** Shared across `KeyKeyEngine.cpp` (desktop first-run setup), `Install-KeyKeyWin.ps1` (installer setup), and `Uninstall-KeyKeyWin.ps1` (uninstall revocation). All three use identical `S-1-15-2-1` (`ALL APPLICATION PACKAGES`) scoping so `DataTables` never receives AppContainer write permissions.

## 3. Cascade Risks

- **TSF Composition State Desynchronization:** Changing `TextService.cpp` edit-session handling could strand an active composition or drop committed characters if `SetText` succeeds while selection positioning fails. Mitigated by separating write confirmation from cursor movement and adding deterministic TSF mock-context tests in `Tests/KeyKeyTsfTests.cpp`.
- **Installer/Uninstaller PowerShell Regressions:** PowerShell syntax or variable-scoping mistakes in non-executed UAC branches could break installation. Mitigated by running `[System.Management.Automation.Language.Parser]::ParseFile` verification on all `Packaging/Windows/*.ps1` scripts and re-staging `dist/KeyKeyWin`.
- **Re-introducing Prohibited Branding Bytes:** Editing engine, TSF, Preferences, or installer files could accidentally re-introduce `"Yahoo"` or `"奇摩"`. Mitigated by running the ASCII + UTF-16LE binary scan across all staged binaries and non-comment source scan before invoking `asga-poet`.

## 4. Verification Evidence

- **`x64` Build & CTest (`Tools\Build-KeyKeyWin.bat x64` + `ctest --test-dir build-x64 --output-on-failure -V`):** `3/3` passed (`100%`, `7.88s` — `KeyKeyCoreTests` `101/101` assertions passed, `KeyKeyTsfTests` `123/123` assertions passed, `KeyKeyPreferencesSelfTest` passed across 3 locales + PhraseBridge CRUD/key-delete/import/export).
- **`x86` Build & CTest (`Tools\Build-KeyKeyWin.bat x86` + `ctest --test-dir build-x86 --output-on-failure -V`):** `2/2` passed (`100%`, `3.35s` — `KeyKeyCoreTests` `101/101` assertions passed, `KeyKeyTsfTests` `123/123` assertions passed).
- **`BuildDatabase.py` `#`-Path SQLite URI Check:** `BuildDatabase.verify_cooked_db` passed (`HASH_DIR_VERIFY_OK`, `version=2.0.0-win11`) on `%TEMP%\kkw_verify_data#1\KeyKey.db`.
- **PowerShell AST Validation (`[System.Management.Automation.Language.Parser]::ParseFile`):** `0` parse errors across `Install-KeyKeyWin.ps1`, `Uninstall-KeyKeyWin.ps1`, and `Stage-Distribution.ps1`.
- **Distribution Staging & Binary Byte Scan (`Packaging\Windows\Stage-Distribution.ps1`):** Staged 17 files in `dist\KeyKeyWin`; ASCII + UTF-8 + UTF-16LE scan verified `0` `"yahoo"` or `"奇摩"` hits across all 6 compiled `.dll`/`.exe` binaries (`KeyKeyTSF64.dll`, `KeyKeyTSF32.dll`, `KeyKeyPhraseHelper.dll`, `KeyKeyPreferences.exe`, x64/x86 `KeyKeyDbCooker.exe`) and `0` non-comment source branding hits or `TODO` stubs.
- **Independent Poet Audit:** Recorded in `docs/governance/Walkthrough_Artifact_CodeRabbitPr1Findings.md`.
