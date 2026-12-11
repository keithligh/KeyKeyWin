# Reasoning Artifact — CodeRabbit PR #1 Findings (Win11 Port `81e05f0..26d1d16`)

**Date:** 2026-12-11
**Repeat-Key:** problem=CodeRabbit PR #1 review defects in the Win11 TSF port (unchecked Win32/TSF/SQLite results, wrong TSF category GUIDs, over-broad AppContainer ACL, non-atomic phrase/cache/plist writes, non-recoverable install/uninstall) · method=fix each verified defect at its canonical owner with checked results, transactions, and rollback, then rebuild x64/x86 and rerun CTest
**Own-part:** My own Win11 port commits `95b2be3` (TSF/Core/Preferences/Packaging) and `41f0bdb` (de-branding) introduced every flagged surface · confirmed as the cause for all accepted findings below (CodeRabbit run `f7e9eeb8-6eee-4a62-9e67-08a643443b56` on head `26d1d16`).

## Human Request (verbatim)

> FIX FIRST

Context: answer to *"Shall I proceed with an implementation plan to fix and verify the valid Major & quick-win Minor runtime findings in `KeyKeyWin`?"* after presenting the completed 68-file CodeRabbit review on https://github.com/keithligh/KeyKeyWin/pull/1. Prior binding directive from the de-branding mission: *"only inside the code and functions that uses Yahoo, not the comments or documents."*

## 1. The Symptom

CodeRabbit review `pullrequestreview-6296029144` plus overflow comment `issuecomment-7615727324` on PR #1 report 22 Major and 33 Minor findings (0 Critical). Representative observable failures:
- Hosts that activate TIPs with `TF_TMAE_UIELEMENTENABLEDONLY` exclude KeyKey because `Guids.h` registers `49D2F9CE-…` (secure-mode) instead of `49D2F9CF-…` (UIElement-enabled).
- After one `Deactivate()`/`Activate()` cycle in the same process, candidate/notify popups can stay unavailable (`GetClassInfoExW` called with `cbSize == 0`).
- `ActivateEx` returns `S_OK` when `KeyKey.db` fails validation, so KeyKey is selectable but passes every key through.
- Phrase replace, cache import, and plist replace can lose user data on partial failure while reporting success.
- Any AppContainer package can write `.cin` tables under `%APPDATA%\KeyKey\DataTables`, injecting candidates into every host.

## 2. The Root Cause

One root mechanism, repeated across owners: **success is reported before the side effect is verified.** The port called Win32/TSF/SQLite APIs and ignored their result codes (`RegSetValueExW`, `GetModuleFileNameW` truncation, `SetText`, `StartComposition` null output, `RequestEditSession` denial, `ShellExecuteW`, SQLite `DELETE`/`INSERT` outside a transaction, `MoveFileExW` sharing violations, `regsvr32 /u` exit codes). Secondary causes: two hand-typed TSF category GUIDs off by one digit, and an ACL grant scoped to the whole user directory instead of the paths sandboxed hosts must write.

## 3. The Evidence

Each accepted finding was re-checked against the current tree before editing (owner files below). Build-host evidence for the encoding finding: this machine's system code page is `65001`, which masked the BOM-less-UTF-8 wide-literal hazard; a strict UTF-8 decode of all 254 compiled C/C++/C#/RC sources found 0 invalid files (the only invalid file, `Frameworks/OpenVanilla/Tests/TestOVUTF8Helper.cpp`, is not compiled).

## 4. The Resolution — Triage & Owners

| # | Finding (CodeRabbit severity) | Owner file(s) | Decision |
|---|---|---|---|
| B1 | `/utf-8` for native targets (Major) | `CMakeLists.txt` | Fix — `KeyKeyCore` PUBLIC option propagates to cooker, helper, TSF, tests |
| B2 | `vswhere` must require VC tools; reject empty result (Major) | `Tools/Build-KeyKeyWin.bat` | Fix — also optional build-dir/target args |
| B3 | SQLite verify URI breaks on `#` in path (Minor) | `Tools/BuildDatabase.py` | Fix — `Path.resolve().as_uri()` |
| T1 | UIElement & input-mode category GUIDs wrong (Major+Minor) | `WindowsModern/TSF/Guids.h` | Fix — use SDK values |
| T2 | `cbSize` before `GetClassInfoExW` (Major) | `CandidateWindow.cpp`, `NotifyWindow.cpp` | Fix |
| T3 | Lang-bar menu style (Major) | `LangBarButton.cpp` | Fix |
| T4 | `ITfUIElement::Show(FALSE)` ignored (Major) | `UIElement.cpp`, `TextService.cpp` | Fix |
| T5 | Symbol categories beyond 5 tabs unreachable (Major) | `SymbolWindow.cpp` | Fix — tab paging |
| T6 | `ActivateEx` succeeds without engine (Major) | `TextService.cpp` | Fix |
| T7 | `SetText`/`StartComposition`/edit-request results ignored; preedit cleared on non-clearing results (Major ×4) | `TextService.cpp` | Fix |
| T8 | Registrar: unchecked writes, swallowed unregister errors, destructive upgrade cleanup, truncated module path (Major ×3 + Minor) | `Registrar.cpp`, `ComServer.cpp` | Fix |
| T9 | `bad_alloc` escaping edit session; DisplayAttribute `SetAttributeInfo`/`Skip`; symbol shortcut when picker unavailable; Preferences launch status; stale deferred page edit; horizontal popup overflow (Minor) | `EditSession.cpp`, `DisplayAttribute.cpp`, `TextService.cpp`, `CandidateWindow.cpp` | Fix |
| C1 | AppContainer ACL grants write on whole user dir incl. `DataTables` (Major, CWE-732) | `KeyKeyEngine.cpp`, `Install-KeyKeyWin.ps1` | Fix — read/execute on root & `DataTables`, modify only on host-written paths |
| C2 | Uninstall leaves package ACL; ignores unregister result; locked files; custom `InstallDir` (Major arch + Minor ×2) | `Uninstall-KeyKeyWin.ps1`, `Install-KeyKeyWin.ps1` | Fix |
| C3 | Installer partial switch has no rollback (Minor arch) | `Install-KeyKeyWin.ps1` | Fix — register both, then switch; roll back on failure |
| C4 | Phrase delete by offset; non-atomic replace; export failures; `GetCount` error; schema-init failure; reading/char count (Major ×3 + Minor ×3) | `PhraseBridge.cpp/.h`, `KeyKeyPhraseHelper.def`, `BPMFUserPhraseHelper.cpp`, `PhraseNative.cs`, `PreferencesForm.cs` | Fix |
| C5 | Cache import non-atomic, failure reported as success (Minor + arch Minor ×2) | `BPMFUserPhraseHelper.cpp` | Fix — transaction + propagated status |
| C6 | Newly installed `.cin` invisible to running engines; Preferences offers it (Major + Minor) | `KeyKeyEngine.cpp`, `PreferencesForm.cs` | Fix — rescan tables on reload |
| C7 | Plist atomic replace drops change on sharing violation (Minor) | `PVPropertyListExpat.cpp`, `PVPropertyList.h` | Fix — bounded retry + status gates mirror/timestamp |
| C8 | Reload test accepts unchanged radical (Minor) | `Tests/KeyKeyCoreTests.cpp` | Fix |
| D1 | README / SYSTEM_KNOWLEDGE legacy data dir & plist prefix (Minor) | `README.md`, `docs/SYSTEM_KNOWLEDGE.md` | Fix — doc accuracy, not branding |
| D2 | CLI workflow: `--include-untracked`; distinguish stale stored findings (Minor) | live owner `~/.gemini/config/plugins/windows-coderabbit-bridge/rules/AGENTS.md` (the flagged RCA is now an archived approved record) | Fix at live owner |
| D3 | Archived walkthrough/system-impact link paths (Minor) | `docs/governance/archive/*RemoveYahooCodeReferences.md` | Fix links only |
| S1 | Migrate `%APPDATA%\Yahoo! KeyKey` settings (Major, archived plan) | — | **Declined** — would reintroduce the string `Yahoo` into runtime code/binaries, contradicting the user's de-branding directive; legacy phrases remain importable via Phrase Editor |
| S2 | Archived plan/system-impact content rewrites (Minor ×3) | — | **Declined** — archived approved mission records are historical evidence |
| S3 | Multi-engine write-ownership coordination of learned cache (Minor arch, *inferred*) | — | **Deferred** to `DEFERRED.md` — cross-process ownership redesign, not a local fix |

## 5. Knowledge Preservation

Hidden Truth to bank in `docs/SYSTEM_KNOWLEDGE.md`: this build host runs system code page `65001`, so MSVC builds here silently tolerated missing `/utf-8`; CI or contributor hosts on 1252/950 would not. Reader: `CMakeLists.txt` `KeyKeyCore` compile options.
