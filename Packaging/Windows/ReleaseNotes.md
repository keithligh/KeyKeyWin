## KeyKey for Windows 11 v1.0.18

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **通用 `.cin` 碼表空閒 `Ctrl` 快捷鍵透傳（還原原版 Yahoo! KeyKey `OVIMGeneric` 行為）：**
  - 修正倉頡（三代／五代香港）、速成、新耶魯、鬆馳粵拼、五筆畫及所有自訂 `.cin` 碼表在未組字時誤攔截 `Ctrl + Shift + /`（`Ctrl + ?`）、`Ctrl + ,`、`Ctrl + .`、`Ctrl + [`、`Ctrl + ]`、`Ctrl + ;` 及 `Ctrl + '` 的問題，使其直接透傳至 VS Code、瀏覽器及各類編輯器快捷鍵；組字中或開啟候選字窗時按下可列印 `Ctrl + 標點` 組合鍵則發出提示音並保留原組字狀態（`Ctrl + Backspace` 與 `Ctrl + Enter` 等特殊鍵維持原有行為）。
  - 智慧注音、傳統注音及智慧粵語維持原有 `Ctrl + 標點` 快速全形標點行為。
- **Microsoft Excel 直接儲存格輸入首字組字修正：**
  - 修正於 Microsoft Excel 選取儲存格（網格模式）直接開始打字時，Excel 切換至儲存格內編輯模式導致第一個注音或字根（如 `ㄋ`）脫離組字底線並殘留為純文字的問題。
  - 於 Windows TSF 實作有界（`250 ms`、僅限首鍵且無滑鼠按鍵介入）之組字承接與尾端預編區範圍收編機制，確保首字無縫銜接後續組字與選字，不重複輸出亦不影響跨視窗切焦與密碼欄位保護。
- **智慧粵語補齊日常香港口語詞條：**
  - 內建香港粵語詞庫補齊獨立雙字詞「係咁」（`hai6 gam3`／`hai6 gam2`，輸入 `haig` 或 `haigam` 即可首頁顯示「係咁」，開啟實驗性首字母簡拼時 `hg` 亦涵蓋「係咁」）及 10 組日常港式口語（`係囉`、`係喎`、`係㗎`、`唔駛`、`冇辦法`、`睇吓`、`執嘢`、`靚湯`、`咁大`、`咁好`）。
- **重要提示（必須重新啟動 Windows）：** 安裝或升級至 `v1.0.18` 後，**請務必重新啟動 Windows**（或關閉並重開已開啟之應用程式），讓所有系統宿主與應用程式載入新版 KeyKeyWin 引擎與詞庫。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.18.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定），**完成後請重新啟動 Windows**。

### English

- **Generic `.cin` Idle `Ctrl` Shortcut Passthrough (Authentic Yahoo! KeyKey `OVIMGeneric` Parity):**
  - Fixed Cangjie (Gen 3 / Gen 5 HK), Quick, NewYale, RelaxHK, 5-Stroke, and custom `.cin` tables intercepting idle `Ctrl + Shift + /` (`Ctrl + ?`), `Ctrl + ,`, `Ctrl + .`, `Ctrl + [`, `Ctrl + ]`, `Ctrl + ;`, and `Ctrl + '` instead of passing them through to editors and IDEs such as VS Code; pressing printable `Ctrl + punctuation` chords while composing or with an open candidate panel beeps without discarding state (keeping special keys such as `Ctrl + Backspace` and `Ctrl + Enter` unchanged).
  - Smart Phonetic, Traditional Phonetic, and Smart Cantonese retain their `Ctrl + punctuation` full-width punctuation shortcuts unchanged.
- **Microsoft Excel Direct Cell Typing First-Keystroke Composition Fix:**
  - Fixed an issue where typing directly into a selected Microsoft Excel cell (Grid Ready mode transitioning to In-Cell Edit mode) detached the first phonetic symbol or radical (e.g. `ㄋ`) from the inline TSF composition and left it stranded as plain committed text.
  - Added bounded (`250 ms`, first composing keystroke only, mouse-button-free, non-password target) TSF composition promotion and trailing-preedit range adoption so the first keystroke seamlessly joins the live in-cell composition without character duplication.
- **Smart Cantonese Everyday Hong Kong Colloquialisms:**
  - Added standalone `係咁` (`hai6 gam3` / `hai6 gam2`, surfacing `係咁` on Page 1 for `haig` and `haigam`, and under `hg` when experimental initial abbreviations are enabled) plus 10 peer Hong Kong Cantonese everyday phrases (`係囉`, `係喎`, `係㗎`, `唔駛`, `冇辦法`, `睇吓`, `執嘢`, `靚湯`, `咁大`, `咁好`) to the cooked lexicon.
- **Important Reboot Notice:** After installing or upgrading to `v1.0.18`, **please reboot Windows** (or close and reopen already-open apps) so every desktop, browser, and system host loads the updated KeyKeyWin engine and lexicon cleanly.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.18.exe` directly while preserving `%APPDATA%\KeyKey` user data, then **reboot Windows**.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.18.exe` (~16.2 MiB, Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.18-win11.zip` (~15.7 MiB)
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.17...v1.0.18
