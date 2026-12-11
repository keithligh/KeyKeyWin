# Implementation Plan — Windows CodeRabbit Proxy RCA Correction & Bridge Plugin

## 1. Verbatim Request & Scope Check

> why we never fix the coderabbit cli problem? do a rca
>
> see CoGravity;s answer: ... Safe to approve in `KeyKeyWin` (with one naming correction): Both workarounds in `Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` (using `coderabbit_coderabbit` MCP for GitHub PR reviews, and running `coderabbit review` in an external Windows PowerShell window while reading saved results in-chat via offline `coderabbit.exe review findings`) are sound, and creating `windows-coderabbit-bridge` in `C:\Users\keith\.gemini\config\plugins\` will protect all your CoGravity Spaces at once. Just instruct the `KeyKeyWin` agent to attribute the WebSocket `403` to **Google Antigravity 2.0's native Windows `run_command` proxy** rather than `.cogravity`.

- **Scope Check:** Scoped strictly to (1) correcting the proxy attribution in `docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` to **Google Antigravity 2.0's native Windows `run_command` MITM proxy** with CoGravity's Primary Antigravity 2.0 control check, (2) creating and verifying the global `windows-coderabbit-bridge` Antigravity plugin (matching `windows-github-bridge`'s layout and `plugin/SKILL.md` rules), and (3) closing the `KeyKeyWin` governance trail cleanly with `asga-poet` verification. Zero changes to `KeyKeyWin` C++/C#/PowerShell application code or CoGravity.

## 2. Objective & Forensic Link

- **Objective:** Permanently prevent false Terminal Sandbox or CoGravity misdiagnoses when `coderabbit.exe review` hits Google Antigravity 2.0's native Windows `run_command` WebSocket `403` proxy across Primary Antigravity and all CoGravity Spaces, routing reviews cleanly through Streamable-HTTP MCP (`coderabbit_coderabbit`) for GitHub PRs and shared `%LOCALAPPDATA%\coderabbit` (`review findings` / `--show-prompts`) for local reviews.
- **Forensic Link:** `docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md`.

## 3. SSOT Map

| Slot | Authoritative Surface |
| :--- | :--- |
| **Product Truth** | Verbatim Human Architect RCA request + CoGravity control-check approval above |
| **Plan** | `docs/governance/Implementation_Plan_CodeRabbitCliWebSocketProxy.md` (this file; `<=3` repo files touched — only `docs/governance/` artifacts inside `KeyKeyWin`, plus the global `windows-coderabbit-bridge` plugin) |
| **Owners** | Global plugin `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\{plugin.json,README.md,assets\logo.svg,rules\AGENTS.md}` (accessed via junction `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\`) and project RCA `docs/governance/Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` |
| **Mirrors** | Shared NTFS junction `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins` -> `C:\Users\keith\.gemini\config\plugins` automatically reflects the single canonical plugin directory across Primary Antigravity and all CoGravity Spaces (zero duplicate copies) |
| **Retirement** | Retires the misattribution of the `127.0.0.1:<port>` proxy to Terminal Sandbox or `.cogravity` inside `Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` |

## 4. Planned Changes per File

- **Modify** `d:\Projects\KeyKeyWin\docs\governance\Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` — attribute the Layer-7 WebSocket `403` proxy accurately to Google Antigravity 2.0's native Windows `run_command` MITM proxy and record CoGravity's Primary Antigravity 2.0 control check.
- **Create** `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\plugin.json` — valid Antigravity plugin manifest (`name`, `displayName`, `version`, `description`, `logo`, `author`, 3 `suggestedPrompts`).
- **Create** `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\assets\logo.svg` — 128x128 SVG icon matching `windows-github-bridge` aesthetic.
- **Create** `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\README.md` — user-facing plugin overview.
- **Create** `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\windows-coderabbit-bridge\rules\AGENTS.md` — plain markdown always-on rule (no YAML frontmatter) encoding the Windows Antigravity 2.0 proxy quirk and sanctioned MCP / `%LOCALAPPDATA%\coderabbit` workflows.

## 5. Anti-Overengineering Justification & Risks / Rollback

- **Justification:** Mirrors the already-proven `windows-github-bridge` plugin layout (4 lightweight declarative files, zero hooks, zero external runtime dependencies, zero proxy-bypass hacks).
- **Risks:** Plugin name collision or invalid `plugin.json` field would cause silent drop; mitigated by checking `GetAllPlugins` before and after creation (`windows-coderabbit-bridge` does not collide with any installed plugin) and using only fields documented in `plugin/SKILL.md`.
- **Rollback:** Deleting `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\` (or toggling it off via `[windows-coderabbit-bridge](customization://windows-coderabbit-bridge)`) cleanly removes the rule live; `KeyKeyWin` governance edits revert cleanly via git.

## 6. Verification Plan

1. Verify `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\{plugin.json,README.md,assets\logo.svg,rules\AGENTS.md}` exist on the canonical junction target and `plugin.json` parses cleanly as JSON.
2. Re-run Antigravity Language Server `GetAllPlugins` RPC (filtered, zero secret output) to confirm `windows-coderabbit-bridge` is discovered live with `dir=windows-coderabbit-bridge`, `disabled=False`, `global=True`, and `rules` containing `AGENTS.md`.
3. Verify `Reasoning_Artifact_CodeRabbitCliWebSocketProxy.md` contains zero inaccurate `.cogravity` proxy attribution lines.
4. Review by `the-poet` (`asga-poet` independent subagent) for Dignity and Harmony, then write `docs/governance/Walkthrough_Artifact_CodeRabbitCliWebSocketProxy.md` ending `VERDICT: APPROVE` and commit `docs/governance` locally on `main`.
