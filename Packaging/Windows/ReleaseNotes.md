## KeyKey for Windows 11 v1.0.24

本版本以繁體中文與英文雙語發佈版本說明。
KeyKey for Windows 11 publishes bilingual Traditional Chinese and English release notes.

### 繁體中文

- **跨版本詞庫同步、升級遷移狀態與浮動列位置儲存強化：**
  - **混合版本個人詞庫同步保護（`SmartMandarinUserData.db`）：** 在 `KKEPOCH1` 版本副檔快速略過機制之上加入無控制代碼的資料庫與 `-wal` 檔案中繼資料校驗戳記（`DbStorageStamp`），並僅在唯讀開啟前後戳記一致時才記錄驗證結果；即使就地升級後仍有未重開的舊版（`v1.0.22` 或更早）應用程式直接寫入 SQLite 而未更新 `.epoch`，新版程式仍會立即偵測並同步個人詞庫與選字習慣，平時閒置則繼續維持零 SQLite 開啟。
  - **升級後初次熱遷移保留全形／英數狀態：** 修復舊版 DLL 在 `OnActivated(FALSE)` 執行一次性升級卸載時，尚未保存英數與全形狀態即先清除 `m_session` 導致切回 `OnActivated(TRUE)` 後全形／英數模式被重置的邊界問題。
  - **浮動語言列座標儲存直接比對磁碟設定檔：** `persistFloatingBarPosition` 改為直接讀取磁碟上最新 `com.keykeywin.KeyKey.plist` 內的 `FloatingBarPosX`／`FloatingBarPosY` 進行比對，避免其他視窗剛搬動過浮動列後，再拖回原本快取座標時被誤判為無變動而漏存。
- **升級方式：** 已安裝舊版本的用戶可透過浮動語言列齒輪圖示的 **「檢查更新...」**（或 **「偏好設定 -> 關於 -> 檢查更新」**）或直接執行下方 `KeyKeyWin-Setup-1.0.24.exe` 升級（完整保留 `%APPDATA%\KeyKey` 內的個人詞庫、自訂 `.cin` 碼表與偏好設定）。

### English

- **Mixed-Version User-DB Sync, Post-Upgrade Mode Preservation & Floating Bar Position Hardening:**
  - **Mixed-Version & Non-Sidecar User-DB Sync Guard (`SmartMandarinUserData.db`):** Combined the `KKEPOCH1` epoch sidecar fast-skip with a handle-free, bracket-stamped `DbStorageStamp` (`std::fs::metadata` on `.db` and `-wal`) recorded only across verified readonly loads and cleared after own-process commits. Retained pre-upgrade (`<= v1.0.22`) or external SQLite writers that commit without updating `.epoch` now trigger immediate reload while unchanged steady-state polls continue skipping `winsqlite3` opens.
  - **Preserve Alphanumeric & Full-Width Modes Across Post-Upgrade Migration:** Saved `isAlphanumericMode()` and `isFullWidthMode()` before tearing down `m_session` during `OnActivated(FALSE)` eviction migration and restored them once replacement succeeds in `OnActivated(TRUE)` (retaining saved flags if replacement fails and resetting on `Deactivate()`).
  - **Direct On-Disk `.plist` Comparison for Floating Bar Position Saves:** Updated `persistFloatingBarPosition` to compare requested `(x, y)` coordinates directly against freshly read persisted `FloatingBarPosX`/`FloatingBarPosY` in `com.keykeywin.KeyKey.plist` instead of stale cached in-memory appearance settings, preventing skipped saves after another process moves the bar.
- **Upgrade Path:** Upgrade via **Floating Bar gear -> Check for Updates...** (or **Preferences -> About -> Check for Updates**) or run `KeyKeyWin-Setup-1.0.24.exe` directly while preserving `%APPDATA%\KeyKey` user data.

### 下載與校驗 / Downloads & Checksums

- **安裝及一鍵升級程式 / Recommended Installer & Upgrader:** `KeyKeyWin-Setup-1.0.24.exe` (Windows 11 x64 + WOW64)
- **免安裝便攜版 / Portable Archive:** `KeyKeyWin-Portable-1.0.24-win11.zip`
- **SHA-256 校驗碼 / Checksums:** `SHA256SUMS.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.

**Full Changelog**: https://github.com/keithligh/KeyKeyWin/compare/v1.0.23...v1.0.24
