# Reasoning Artifact — CodeRabbit CLI WebSocket 403 Under Windows Antigravity Proxy

**Date:** 2026-12-11
**Repeat-Key:** problem=coderabbit-cli-review-websocket-403-under-windows-antigravity-proxy · method=streamable-http-mcp-github-app-and-shared-localappdata-bridge
**Own-part:** Misattributed Google Antigravity 2.0's native Windows `run_command` MITM proxy (`127.0.0.1:<port>`) first to Windows AppContainer Terminal Sandbox ("turn off Terminal Sandbox in Settings") without verifying process token (`HasAppContainerSid=False`), then loosely to `.cogravity` before Primary Antigravity 2.0 control verification proved CoGravity has zero proxy code, and stopped at `con_err` instead of bridging via Streamable-HTTP MCP (`coderabbit_coderabbit`) and shared `%LOCALAPPDATA%\coderabbit` · confirmed as the cause of why the workflow remained unresolved

## 1. The Symptom

Inside Antigravity 2.0 on Windows (`d:\Projects\KeyKeyWin`), the installed CodeRabbit CLI (`v0.9.9` at `C:\Users\keith\AppData\Local\Programs\coderabbit\coderabbit.exe`) passes authentication and configuration commands cleanly:
- `coderabbit.exe auth status --agent` exits `0` (`authenticated: true`, `keithligh`, `region: us`).
- `coderabbit.exe config validate` / `config apply` exits `0`.
- `coderabbit.exe doctor` exits `0`.

Yet every invocation of `coderabbit.exe review --agent` inside `run_command` fails after ~13 seconds with exit code `1`:
```json
{"type":"error","errorType":"review","message":"Review failed: con_err: webSocket connection failed","recoverable":false,"details":{}}
```

## 2. The Root Cause

### 2.1 Own-Part Misdiagnosis (Why Earlier Guidance Failed)
Earlier turns saw `HTTPS_PROXY=http://127.0.0.1:<port>` (`CN=antigravity CA`) returning `HTTP/1.1 403 Forbidden: WebSocket upgrades are not allowed` and falsely assumed that proxy was active only because **Antigravity's Windows Terminal Sandbox (AppContainer)** was turned on—repeatedly advising the user to disable Terminal Sandbox in Settings.

Direct Windows process-token inspection falsified that assumption: `HasAppContainerSid=False` (`User=MSI\keith`, and `run_command` exposes no `BypassSandbox` parameter). Terminal Sandbox AppContainer isolation is **already inactive**. Furthermore, a control check on **Primary Antigravity 2.0** (`USERPROFILE=C:\Users\keith`, `COGRAVITY_SPACE` empty, zero CoGravity involvement) proved that **Google Antigravity 2.0's native Windows `run_command` host** unconditionally injects its local Layer-7 MITM HTTP/HTTPS proxy (`127.0.0.1:<port>`, `SSL_CERT_FILE=...\proxy_cert_*.pem`, `CN=antigravity CA`) into every `run_command` subprocess to broker plugin OAuth credentials (`list_plugin_accounts`) and enforce URL policies—identically across Primary Antigravity and CoGravity Spaces. Turning off Terminal Sandbox could never remove that proxy, and CoGravity has zero proxy or network interception code.

### 2.2 Google Antigravity 2.0 Native Windows `run_command` MITM Proxy Blocks WebSockets at Layer 7
Unlike a pass-through TCP `CONNECT` tunnel that blindly forwards encrypted TLS bytes, Antigravity's local proxy terminates TLS using `CN=antigravity CA` to inspect HTTP/1.1 traffic at Layer 7.
- Plain HTTPS `GET`/`POST` transactions (`app.coderabbit.ai`, `www.coderabbit.ai`, `cli.coderabbit.ai`) succeed (`200 OK`), which is why `auth status`, `config`, and `doctor` all succeed.
- Any HTTP `Connection: Upgrade` / `Upgrade: websocket` request is explicitly rejected by the proxy handler with `HTTP/1.1 403 Forbidden: WebSocket upgrades are not allowed`.

### 2.3 CodeRabbit CLI `v0.9.9` WebSocket-Only Transport & Contrast with `windows-github-bridge`
- Per CodeRabbit's `cli/network-requirements.md`, starting in `v0.9.1+`, `coderabbit review` honors `HTTPS_PROXY`/`https_proxy` for `wss://` connections and **requires** a live WebSocket stream to `wss://cli.coderabbit.ai/ws` (falling back after 4 failed attempts to `wss://ide.coderabbit.ai/ws`) with **no HTTP/SSE fallback transport**.
- **Why `windows-github-bridge` solved `gh.exe` inside `run_command` but cannot solve `coderabbit review` in the same way:** `gh.exe` (Go on Windows) failed solely because Go ignores `SSL_CERT_FILE` (`x509: unknown authority`) while GitHub's REST/GraphQL API uses plain HTTPS `GET`/`POST` that Antigravity's proxy **allows**—so PowerShell `Invoke-RestMethod` succeeds through the proxy. By contrast, `coderabbit.exe` (Bun `1.4.5`) **already trusts `SSL_CERT_FILE`**; its `review` command fails on a hard Layer-7 `Upgrade: websocket` policy `403` that rejects *every* client runtime (Bun, Node, Python, `.NET` `ClientWebSocket`) equally.
- Furthermore, per `coderabbit/docs/antigravity-release.md` (lines 27–28, 189–200), the Antigravity CodeRabbit plugin (`1.3.4-agy.ee8575e8`) delegates local reviews solely to the standalone CLI (even MCP `start_code_review` only creates an `awaiting_launch` reservation requiring local CLI upload) and was QA-tested on macOS (`antigravity-sandbox.md` line 30) rather than behind Google Antigravity 2.0's native Windows `run_command` MITM proxy.

### 2.4 Why the Agent Cannot Bypass `HTTPS_PROXY` Inside `run_command`
Although `HasAppContainerSid=False` means direct outbound TCP 443 works outside Antigravity's proxy, Antigravity's mandatory safety rules (`<guidelines>`) and CodeRabbit's `auth-recovery.md` strictly prohibit unsetting `HTTPS_PROXY` or setting `NO_PROXY=cli.coderabbit.ai,ide.coderabbit.ai` inside `run_command` to defeat or route around a host proxy boundary.

## 3. The Evidence

- **Process token & proxy environment inside `run_command` (Space `hkwbbs` & Primary Antigravity 2.0 control check):**
  - `[Security.Principal.WindowsIdentity]::GetCurrent()` -> `User=MSI\keith`, `HasAppContainerSid=False`.
  - Space `hkwbbs`: `HTTP_PROXY = http://127.0.0.1:63755`, `HTTPS_PROXY = http://127.0.0.1:63755`, `SSL_CERT_FILE = C:\Users\keith\AppData\Local\Temp\proxy_cert_4044513123.pem`, `USERPROFILE = C:\Users\keith\.cogravity\spaces\hkwbbs\home`, `LOCALAPPDATA = C:\Users\keith\AppData\Local`.
  - **Primary Antigravity 2.0 control check (zero CoGravity involvement):** `USERPROFILE = C:\Users\keith` (`COGRAVITY_SPACE` empty), `HTTPS_PROXY = http://127.0.0.1:58116` signed by the exact same `CN=antigravity CA`, and `coderabbit.exe review --agent` (`v0.9.9`) fails identically with `Review failed: con_err: webSocket connection failed`. CoGravity (`CoGravity.exe`) contains zero proxy/socket interception code and preserves both shared `%LOCALAPPDATA%` and the NTFS junction `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins` -> `C:\Users\keith\.gemini\config\plugins`.
- **Empirical proxy rejection:** Raw TLS+HTTP socket probe through `127.0.0.1` proxy to `wss://cli.coderabbit.ai/ws` and `wss://ide.coderabbit.ai/ws` returned verbatim `HTTP/1.1 403 Forbidden: WebSocket upgrades are not allowed`.
- **CLI behavior inside `run_command`:**
  - `coderabbit.exe auth status --agent` -> `exit 0`, `authenticated: true` (`keithligh`, `region: us`).
  - `coderabbit.exe review --agent` -> `exit 1`, `Review failed: con_err: webSocket connection failed` (`recoverable: false`).
  - `coderabbit.exe review findings` -> `exit 0` offline against shared `C:\Users\keith\AppData\Local\coderabbit` (`Exists=True`), zero WebSocket connection attempted.
- **Official CodeRabbit docs & plugin files verified on disk:**
  - `https://docs.coderabbit.ai/cli/network-requirements.md` (§ *CodeRabbit-hosted domains*, § *Route reviews through a proxy*, § *Troubleshooting*): documents `v0.9.1+` routing `wss://cli.coderabbit.ai/ws` through `HTTPS_PROXY` and emitting `con_err: webSocket connection failed` whenever the proxy rejects WebSocket upgrades; confirms `coderabbit doctor` only smoke-tests basic connectivity.
  - `C:\Users\keith\.cogravity\spaces\hkwbbs\home\.gemini\config\plugins\coderabbit\docs\antigravity-release.md` (lines 27–28, 160, 189–200) & `skills/code-review/references/antigravity-sandbox.md` (line 30).
  - `coderabbit_coderabbit` MCP (`https://mcp.coderabbit.ai/`, Streamable HTTP over HTTPS) authenticated as `keithligh`; `list_repositories(full_name="keithligh/KeyKeyWin")` currently returns `[]` because the CodeRabbit GitHub App is not yet installed on `keithligh/KeyKeyWin`.

## 4. The Resolution

Because no workspace edit inside `d:\Projects\KeyKeyWin` can alter Google Antigravity 2.0's native Windows `run_command` proxy or CodeRabbit's compiled Bun CLI, the sanctioned fixes operate at the workflow, plugin-rule, and upstream layers:

1. **100% Native In-Chat Reviews via GitHub App + Connected Streamable-HTTP MCP (`coderabbit_coderabbit`):**
   - Grant the CodeRabbit GitHub App (`https://github.com/apps/coderabbitai`) access to `keithligh/KeyKeyWin`.
   - Use `git` + `windows-github-bridge` (`Invoke-RestMethod` to `api.github.com`) to push a review branch and open/update a PR, then use `coderabbit_coderabbit` MCP (`request_pull_request_review`, `get_pull_request_review_status`, `get_pull_request_review_summary`, `list_pull_request_review_findings`) and `/autofix` completely over Streamable HTTP (HTTPS) with zero WebSockets.
2. **Offline Shared-State Bridge (`%LOCALAPPDATA%\coderabbit`) for Pre-PR Local Diffs:**
   - Run `coderabbit review` in an external Windows PowerShell window (where Antigravity's `127.0.0.1` proxy is not injected), which saves findings and AI fix prompts into `C:\Users\keith\AppData\Local\coderabbit`.
   - Inside Antigravity, read them offline via `coderabbit.exe review findings` and `coderabbit.exe review --show-prompts` (`exit 0`, zero WebSockets) to triage and fix findings in-chat.
3. **Permanent Guardrail Plugin (`windows-coderabbit-bridge`) + Upstream Fixes:**
   - Package a global `windows-coderabbit-bridge` plugin at `C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge` (parallel to `windows-github-bridge`, shared automatically across Primary Antigravity and all CoGravity Spaces via NTFS junction) encoding Google Antigravity 2.0's native Windows `run_command` WebSocket `403` quirk so future sessions never falsely prescribe disabling Terminal Sandbox or blame CoGravity, and automatically route via `coderabbit_coderabbit` MCP (PRs) or `%LOCALAPPDATA%\coderabbit` (`review findings`).
   - **Upstream fixes required outside local scope:** (a) Google Antigravity 2.0's native Windows `run_command` proxy supporting `Upgrade: websocket` tunneling for non-credential-injected domains (`cli.coderabbit.ai`, `ide.coderabbit.ai`), or (b) CodeRabbit CLI adding a Streamable HTTP / SSE fallback when an `HTTPS_PROXY` returns `403` on WebSocket upgrade.

## 5. Knowledge Preservation

- This root cause is a Google Antigravity 2.0 native Windows `run_command` host-environment invariant (shared identically across Primary Antigravity and CoGravity Spaces) rather than a `KeyKeyWin` C++/TSF engine invariant, so it is intentionally **not** added to `KeyKeyWin`'s engine-scoped `docs/SYSTEM_KNOWLEDGE.md` (which tracks MSVC/OpenVanilla/TSF invariants with CTest `Reader:` gates).
- Instead, the durable executable owner for this invariant across all Windows workspaces is the global `windows-coderabbit-bridge` plugin rule (`C:\Users\keith\.gemini\config\plugins\windows-coderabbit-bridge\rules\AGENTS.md`), matching the existing `windows-github-bridge` plugin pattern.
