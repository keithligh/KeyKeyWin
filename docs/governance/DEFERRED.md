# Deferred Work Ledger — KeyKeyWin

| ID | Target File | Priority | Status | Summary & Reason |
| :--- | :--- | :--- | :--- | :--- |
| DEF-001 | `Packaging/Windows/Install-KeyKeyWin.ps1` | High | open | Execute elevated UAC `regsvr32` installation (`dist/KeyKeyWin/Install-KeyKeyWin.ps1`) and perform interactive end-to-end typing, taskbar indicator (`GUID_LBI_INPUTMODE`), HiDPI candidate bar, and Preferences reload verification across live Windows 11 apps (New Notepad, Edge, Windows Terminal, Start Menu, and a 32-bit WOW64 app). Deferred because system-wide COM/TSF registration mutates machine-global `HKCR`/`HKLM`/`Program Files` state and requires explicit Human Architect UAC approval. |
