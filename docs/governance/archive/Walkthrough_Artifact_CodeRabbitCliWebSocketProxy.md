# Walkthrough Artifact — Windows CodeRabbit Proxy RCA & Bridge Plugin

**RCA:** `docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md`
**Plan:** `docs/governance/Implementation_Plan_CodeRabbitCliWebSocketProxy.md`
**Independent Auditor:** `asga-poet` (`07bdd3fd-6f2d-4bcf-a185-a60cd8e9b32b`)

## 1. Mission & Scope

- **Verbatim Human Architect Requests:**
  > why we never fix the coderabbit cli problem? do a rca
  >
  > see CoGravity;s answer: ... Safe to approve in `KeyKeyWin` (with one naming correction): Both workarounds in `Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` (using `coderabbit_coderabbit` MCP for GitHub PR reviews, and running `coderabbit review` in an external Windows PowerShell window while reading saved results in-chat via offline `coderabbit.exe review findings`) are sound, and creating `windows-coderabbit-bridge` in `C:\Users\keith\.gemini\config\plugins\` will protect all your CoGravity Spaces at once. Just instruct the `KeyKeyWin` agent to attribute the WebSocket `403` to **Google Antigravity 2.0's native Windows `run_command` proxy** rather than `.cogravity`. Zero changes are needed in CoGravity (`HEAD` remains clean at `b9c3b0a`).
- **In-Scope Deliverables:**
  - Correct the proxy attribution in `docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` to **Google Antigravity 2.0's native Windows `run_command` MITM proxy** and record CoGravity's Primary Antigravity 2.0 control check.
  - Create and verify the global `windows-coderabbit-bridge` plugin in `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\` (shared across Primary Antigravity 2.0 and all CoGravity Spaces via NTFS junction).
- **Explicit Exclusions:** Zero edits to `KeyKeyWin` application code (`WindowsModern/`, `Tests/`, `Packaging/`, `CMakeLists.txt`), zero edits to CoGravity, and zero proxy-bypass hacks.

## 2. What Changed

- **`docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` (Modified):** Replaced `.cogravity` proxy attribution with **Google Antigravity 2.0's native Windows `run_command` MITM proxy**, recorded the Primary Antigravity 2.0 control check (`USERPROFILE=C:\Users\keith`, `HTTPS_PROXY=http://127.0.0.1:58116`, `CN=antigravity CA`, zero CoGravity involvement), and documented `windows-coderabbit-bridge\rules\AGENTS.md` as the durable cross-space executable owner.
- **`docs/governance/Implementation_Plan_CodeRabbitCliWebSocketProxy.md` (Created):** Captured the verbatim requests, 5-entry SSOT Map, file plan, risks/rollback, and verification plan.
- **`C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\{plugin.json,README.md,assets\logo.svg,rules\AGENTS.md}` (Created via shared junction):**
  - `plugin.json`: Valid Antigravity plugin manifest (`windows-coderabbit-bridge`, `v1.0.0`, 3 `suggestedPrompts`).
  - `assets/logo.svg`: 128x128 SVG icon paralleling `windows-github-bridge`.
  - `README.md`: User-facing explanation of Google Antigravity 2.0's native Windows `run_command` WebSocket `403` proxy quirk and shared `%LOCALAPPDATA%\coderabbit` / MCP workflow.
  - `rules/AGENTS.md`: Always-on plain-markdown rule (no YAML frontmatter) forbidding Terminal Sandbox / CoGravity misdiagnoses and proxy bypasses, and routing reviews cleanly through `coderabbit_coderabbit` Streamable-HTTP MCP (GitHub PRs) and shared `%LOCALAPPDATA%\coderabbit` offline `review findings` / `--show-prompts` (local diffs).

## 3. Why This Is the Most Elegant Path

- Audited independently by `asga-poet` (`07bdd3fd-6f2d-4bcf-a185-a60cd8e9b32b`), confirming zero blockers, accurate attribution, strict non-bypass compliance, and exact parity with sibling `windows-github-bridge` and `plugin/SKILL.md`.
- Placing the single canonical plugin directory behind the shared `C:\Users\keith\.gemini\config\plugins` NTFS junction enforces SSOT across Primary Antigravity 2.0, `hkwbbs`, and all future CoGravity Spaces without duplicating rule files into individual workspaces.
- Minor non-blocking craft notes recorded by `asga-poet`: if `windows-coderabbit-bridge` is ever published externally, the illustrative prose path `C:\Users\keith\AppData\Local\coderabbit` can be generalized to `%LOCALAPPDATA%\coderabbit` (the executable commands already use `$env:LOCALAPPDATA`).

## 4. Verification Performed

- **Canonical junction target & JSON check:** Verified all 4 files on `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\` and confirmed `plugin.json` parses cleanly (`name=windows-coderabbit-bridge`, `version=1.0.0`, `prompts=3`).
- **Live Antigravity Language Server discovery (`GetAllPlugins` RPC):**
  `FOUND: name=windows-coderabbit-bridge dir=windows-coderabbit-bridge disabled=False global=True rules=[C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\rules\AGENTS.md] skills=0 agents=0 mcp=0`.
- **Live rule injection proof:** Independent `asga-poet` subagent (`07bdd3fd-6f2d-4bcf-a185-a60cd8e9b32b`) observed `windows-coderabbit-bridge\rules\AGENTS.md` already loaded live in its own runtime `<user_rules>` with zero restart.
- **Visual verification disclosure:** `assets/logo.svg` is valid 128x128 SVG markup, but its live rendering in Antigravity's plugin gallery UI was not captured visually — I cannot verify visually. Please check.
- **Enforcement log (`.antigravity/asga-enforcement.log` since commit `41f0bdb`):** Lines 15–17 show only `write-guard poet-verified` (`RemoveYahooCodeReferences`), `write-guard verified` (`Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md`, `0` active failed implementations), and `post-turn auto-archive` (`3` closed `RemoveYahooCodeReferences` files -> `docs/governance/archive/`). Zero `ERROR` or `BLOCKED` entries.

## 5. Deferred Items

- None added by this mission (`DEF-001` in `docs/governance/DEFERRED.md` targets `Packaging/Windows/Install-KeyKeyWin.ps1`, which was out of scope and untouched).

## 6. Verdict

VERDICT: APPROVE
