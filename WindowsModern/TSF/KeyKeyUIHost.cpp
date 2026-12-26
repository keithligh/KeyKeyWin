//
// KeyKeyUIHost.cpp
// Medium-IL UI broker implementation compiled into KeyKeyTSF64.dll (x64) and exported via
// KeyKeyRunUiHostW, invoked by the thin .NET Framework 4.8 KeyKeyUIHost.exe launcher.
// Hosts the 6 popup window classes + PopupMenuBuilder.h SSOT for Windows 11 UWP AppContainer
// hosts whose in-process WS_POPUP windows are confined to Band 15 (ZBID_IMMERSIVE_RESTRICTED)
// and cloaked by DWM (DWMWA_CLOAKED = DWM_CLOAKED_SHELL), without duplicating popup code
// into a standalone native executable, and exits in <20 ms on hot-swap/uninstall eviction.
// KeyKeyWin created by Keith Li. MIT License.
//

#include "CandidateWindow.h"
#include "FloatingBarWindow.h"
#include "InputBufferWindow.h"
#include "NotifyWindow.h"
#include "PopupMenuBuilder.h"
#include "PunctuationKeyboardWindow.h"
#include "SymbolWindow.h"
#include "ThemeHelper.h"
#include "UiHostProtocol.h"

#include <sddl.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace KeyKeyWin {

namespace {

constexpr UINT_PTR kTimerClientWatchdog = 1;
constexpr UINT kWatchdogIntervalMs = 150;
constexpr int kForegroundGraceTicks = 2;

std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
    if (len == 0 || len >= ARRAYSIZE(buf)) {
        return L"";
    }
    std::wstring path(buf, len);
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

bool HasEvictedMarkerFile(const std::wstring& exeDir) {
    if (exeDir.empty()) {
        return false;
    }
    std::wstring marker = exeDir + L"\\.keykey_evicted";
    return GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
}

HANDLE OpenOrCreateCrossSessionEvictEvent(const std::wstring& eventName) {
    HANDLE hEvt = OpenEventW(SYNCHRONIZE, FALSE, eventName.c_str());
    if (hEvt) {
        return hEvt;
    }
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    PSECURITY_DESCRIPTOR sd = nullptr;
    // Allow Administrators, SYSTEM, and Authenticated Users full control so desktop
    // installers (CreateEventW EVENT_ALL_ACCESS) and elevated OTS UAC installers can
    // always open/signal eviction, while AppContainers retain Synchronize (0x00100000).
    const wchar_t* sddl = L"D:(A;;GA;;;BA)(A;;GA;;;SY)(A;;GA;;;AU)(A;;0x00100000;;;AC)";
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
        sa.lpSecurityDescriptor = sd;
        hEvt = CreateEventW(&sa, TRUE, FALSE, eventName.c_str());
        LocalFree(sd);
    } else {
        hEvt = CreateEventW(nullptr, TRUE, FALSE, eventName.c_str());
    }
    if (!hEvt) {
        hEvt = OpenEventW(SYNCHRONIZE, FALSE, eventName.c_str());
    }
    return hEvt;
}

bool MapMenuIdToPrefTarget(UINT cmd, UiHostPrefTarget& outTarget) {
    switch (cmd) {
        case kKeyKeyMenuIdOpenPreferences:  outTarget = UiHostPrefTarget::General; return true;
        case kKeyKeyMenuIdOpenPhraseEditor: outTarget = UiHostPrefTarget::Phrases; return true;
        case kKeyKeyMenuIdOpenGeneric:      outTarget = UiHostPrefTarget::Generic; return true;
        case kKeyKeyMenuIdCheckUpdates:     outTarget = UiHostPrefTarget::Update;  return true;
        default:                            return false;
    }
}

const wchar_t* WhitelistedPrefArgs(UiHostPrefTarget target, bool& outValid) {
    outValid = true;
    switch (target) {
        case UiHostPrefTarget::General:  return L"";
        case UiHostPrefTarget::Phrases:  return L"/phrases";
        case UiHostPrefTarget::Generic:  return L"/generic";
        case UiHostPrefTarget::Snippets: return L"/snippets";
        case UiHostPrefTarget::Update:   return L"/update";
        default:
            outValid = false;
            return L"";
    }
}

struct ChildPidMatch {
    DWORD targetPid = 0;
    bool found = false;
};

BOOL CALLBACK MatchDirectChildPidProc(HWND child, LPARAM lp) {
    auto* st = reinterpret_cast<ChildPidMatch*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(child, &pid);
    if (pid == st->targetPid) {
        st->found = true;
        return FALSE;
    }
    return TRUE;
}

bool IsClientForegroundOrHosted(DWORD clientPid) {
    if (clientPid == 0) {
        return false;
    }
    const DWORD selfPid = GetCurrentProcessId();
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid == clientPid || fgPid == selfPid) {
            return true;
        }
        // Universal UWP ApplicationFrameWindow check: only ApplicationFrameWindow hosts a child
        // UWP CoreWindow owned by clientPid (skip EnumChildWindows for Win32/Chromium/Electron hosts).
        wchar_t fgClass[32] = {};
        if (GetClassNameW(fg, fgClass, ARRAYSIZE(fgClass)) > 0 &&
            _wcsicmp(fgClass, L"ApplicationFrameWindow") == 0) {
            ChildPidMatch match = {clientPid, false};
            EnumChildWindows(fg, &MatchDirectChildPidProc, reinterpret_cast<LPARAM>(&match));
            if (match.found) {
                return true;
            }
        }
    }
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(0, &gti)) {
        const HWND probe[] = {gti.hwndFocus, gti.hwndActive, gti.hwndCaret, gti.hwndCapture};
        for (HWND h : probe) {
            if (h) {
                DWORD pid = 0;
                GetWindowThreadProcessId(h, &pid);
                if (pid == clientPid || pid == selfPid) {
                    return true;
                }
            }
        }
    }
    return false;
}

class KeyKeyUiHostApp {
public:
    KeyKeyUiHostApp(HINSTANCE hInst,
                    std::wstring ipcClassName,
                    std::wstring exeDir,
                    bool disableForegroundWatchdog)
        : m_hInst(hInst)
        , m_ipcClassName(std::move(ipcClassName))
        , m_exeDir(std::move(exeDir))
        , m_disableForegroundWatchdog(disableForegroundWatchdog) {}

    ~KeyKeyUiHostApp() {
        destroyAll();
    }

    bool createIpcWindow() {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &KeyKeyUiHostApp::WndProc;
        wc.hInstance = m_hInst;
        wc.lpszClassName = m_ipcClassName.c_str();
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        m_ipcHwnd = CreateWindowExW(
            0,
            m_ipcClassName.c_str(),
            L"",
            0,
            0, 0, 0, 0,
            HWND_MESSAGE,
            nullptr,
            m_hInst,
            this);
        if (!m_ipcHwnd) {
            return false;
        }
        ChangeWindowMessageFilterEx(m_ipcHwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
        SetTimer(m_ipcHwnd, kTimerClientWatchdog, kWatchdogIntervalMs, nullptr);
        return true;
    }

    void destroyAll() {
        if (m_ipcHwnd) {
            KillTimer(m_ipcHwnd, kTimerClientWatchdog);
            HWND h = m_ipcHwnd;
            m_ipcHwnd = nullptr;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            DestroyWindow(h);
        }
        m_candidateWindow.destroy();
        m_floatingBarWindow.destroy();
        m_inputBufferWindow.destroy();
        m_notifyWindow.destroy();
        m_toolTipWindow.destroy();
        m_punctuationKeyboardWindow.destroy();
        m_symbolWindow.destroy();
        EvictSharedDirect2DFactories();
    }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        KeyKeyUiHostApp* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<KeyKeyUiHostApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_ipcHwnd = hwnd;
        } else {
            self = reinterpret_cast<KeyKeyUiHostApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) {
            return self->handleMessage(msg, wp, lp);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void postCallback(UiHostCallbackType type, LPARAM lParam = 0) {
        if (m_activeClientHwnd && IsWindow(m_activeClientHwnd)) {
            PostMessageW(m_activeClientHwnd, kMsgUiHostCallback,
                         static_cast<WPARAM>(static_cast<uint32_t>(type)), lParam);
        }
    }

    void hideAllPopups() {
        m_candidateWindow.hide();
        m_floatingBarWindow.hide();
        m_inputBufferWindow.hide();
        m_notifyWindow.hide();
        m_toolTipWindow.hide();
        m_punctuationKeyboardWindow.hide();
        m_symbolWindow.hide();
    }

    bool anyPopupVisible() const {
        return m_candidateWindow.isVisible() ||
               m_floatingBarWindow.isVisible() ||
               m_inputBufferWindow.isVisible() ||
               m_notifyWindow.isVisible() ||
               m_toolTipWindow.isVisible() ||
               m_punctuationKeyboardWindow.isVisible() ||
               m_symbolWindow.isVisible();
    }

    bool ensureCandidateCreated() {
        if (m_candidateWindow.hwnd() && IsWindow(m_candidateWindow.hwnd())) {
            return true;
        }
        if (!m_candidateWindow.ensureCreated(m_hInst, nullptr)) {
            return false;
        }
        m_candidateWindow.setCallbacks(
            [this](size_t pageLocalIndex) {
                postCallback(UiHostCallbackType::CandidateClick, static_cast<LPARAM>(pageLocalIndex));
            },
            [this](bool nextPage) {
                postCallback(UiHostCallbackType::CandidatePage, nextPage ? 1 : 0);
            });
        return true;
    }

    bool ensureFloatingBarCreated() {
        if (m_floatingBarWindow.hwnd() && IsWindow(m_floatingBarWindow.hwnd())) {
            return true;
        }
        if (!m_floatingBarWindow.ensureCreated(m_hInst, nullptr)) {
            return false;
        }
        m_floatingBarWindow.setManagedByUiHost(true);
        FloatingBarCallbacks cb;
        cb.onInputMethodClick = [this](POINT anchor, bool openAbove) {
            HMENU hMenu = BuildKeyKeyInputMethodPopupMenu(m_menuSnapshot);
            showMenuFromFloatingBar(hMenu, anchor, openAbove);
        };
        cb.onChiEngClick = [this]() {
            postCallback(UiHostCallbackType::FloatingBarChiEng);
        };
        cb.onWidthClick = [this]() {
            postCallback(UiHostCallbackType::FloatingBarWidth);
        };
        cb.onTradSimpClick = [this]() {
            postCallback(UiHostCallbackType::FloatingBarTradSimp);
        };
        cb.onSymbolsClick = [this](RECT /*barRect*/) {
            postCallback(UiHostCallbackType::FloatingBarSymbols);
        };
        cb.onPunctKeyboardClick = [this]() {
            postCallback(UiHostCallbackType::FloatingBarPunctKeyboard);
        };
        cb.onSettingsClick = [this](POINT anchor, bool openAbove) {
            HMENU hMenu = BuildKeyKeyWin32PopupMenu(m_menuSnapshot, true, false);
            showMenuFromFloatingBar(hMenu, anchor, openAbove);
        };
        cb.onRightClick = [this](POINT anchor, bool openAbove) {
            HMENU hMenu = BuildKeyKeyWin32PopupMenu(m_menuSnapshot, true, false);
            showMenuFromFloatingBar(hMenu, anchor, openAbove);
        };
        cb.onToggleMiniMode = [this]() {
            postCallback(UiHostCallbackType::FloatingBarToggleMini);
        };
        cb.onDraggingDelta = [this](int dx, int dy) {
            if (m_symbolWindow.isVisible() && m_symbolWindow.isDockedToBar()) {
                m_symbolWindow.moveByDelta(dx, dy);
            }
        };
        cb.onPositionChanged = [this](int x, int y) {
            int16_t cx = static_cast<int16_t>((std::clamp)(x, -32768, 32767));
            int16_t cy = static_cast<int16_t>((std::clamp)(y, -32768, 32767));
            postCallback(UiHostCallbackType::FloatingBarPosChanged,
                         MAKELPARAM(static_cast<uint16_t>(cx), static_cast<uint16_t>(cy)));
        };
        m_floatingBarWindow.setCallbacks(std::move(cb));
        return true;
    }

    bool ensurePunctKeyboardCreated() {
        if (m_punctuationKeyboardWindow.hwnd() && IsWindow(m_punctuationKeyboardWindow.hwnd())) {
            return true;
        }
        if (!m_punctuationKeyboardWindow.ensureCreated(m_hInst, nullptr)) {
            return false;
        }
        m_punctuationKeyboardWindow.setOnSymbolSelected([this](const std::wstring& sym) {
            if (!sym.empty()) {
                postCallback(UiHostCallbackType::PunctSymbolSelected,
                             static_cast<LPARAM>(static_cast<uint16_t>(sym[0])));
            }
        });
        m_punctuationKeyboardWindow.setOnCloseRequested([this]() {
            postCallback(UiHostCallbackType::PunctClosed);
        });
        return true;
    }

    bool ensureSymbolWindowCreated() {
        if (m_symbolWindow.hwnd() && IsWindow(m_symbolWindow.hwnd())) {
            return true;
        }
        if (!m_symbolWindow.ensureCreated(m_hInst, nullptr)) {
            return false;
        }
        m_symbolWindow.setOnSymbolSelected([this](const std::wstring& sym) {
            emitSymbolSelection(sym);
        });
        m_symbolWindow.setOnCategoryChanged([this](size_t catIdx) {
            postCallback(UiHostCallbackType::SymbolCategoryChanged, static_cast<LPARAM>(catIdx));
        });
        m_symbolWindow.setOnEditSnippets([this]() {
            if (!launchWhitelistedPreferences(UiHostPrefTarget::Snippets)) {
                postCallback(UiHostCallbackType::SymbolEditSnippets);
            }
        });
        m_symbolWindow.setOnCloseRequested([this]() {
            postCallback(UiHostCallbackType::SymbolClosed);
        });
        m_symbolWindow.setDropdownMenuRunner([this](HMENU hMenu, POINT anchor) -> UINT {
            return showMenuFromSymbolWindow(hMenu, anchor);
        });
        return true;
    }

    void emitSymbolSelection(const std::wstring& sym) {
        size_t catIdx = m_symbolWindow.selectedCategory();
        if (catIdx >= m_symbolCategories.size()) {
            return;
        }
        const auto& items = m_symbolCategories[catIdx].items;
        size_t foundIdx = items.size();
        const int slot = m_symbolWindow.selectedSlot();
        const auto& vis = m_symbolWindow.visibleItemIndices();
        if (slot >= 0 && static_cast<size_t>(slot) < vis.size()) {
            size_t candidateIdx = vis[static_cast<size_t>(slot)];
            if (candidateIdx < items.size() && items[candidateIdx] == sym) {
                foundIdx = candidateIdx;
            }
        }
        if (foundIdx >= items.size()) {
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i] == sym) {
                    foundIdx = i;
                    break;
                }
            }
        }
        if (foundIdx < items.size() && foundIdx <= 0xFFFFu && catIdx <= 0xFFFFu) {
            postCallback(UiHostCallbackType::SymbolItemSelected,
                         MAKELPARAM(static_cast<uint16_t>(foundIdx), static_cast<uint16_t>(catIdx)));
        }
    }

    void postCallbackToHwnd(HWND targetHwnd, UiHostCallbackType type, LPARAM lParam = 0) {
        if (targetHwnd && IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, kMsgUiHostCallback,
                         static_cast<WPARAM>(static_cast<uint32_t>(type)), lParam);
        }
    }

    void finishDeferredMenuHide(HWND savedClientHwnd,
                                DWORD savedClientPid,
                                uint64_t savedGeneration,
                                bool launchedPreferences) {
        if (!m_deferredHideAfterMenu) {
            return;
        }
        m_deferredHideAfterMenu = false;
        // Never hide another client's active popups if ownership shifted or rebound during the menu.
        if (m_activeClientHwnd != savedClientHwnd || m_clientBindGeneration != savedGeneration) {
            return;
        }
        if (launchedPreferences || !IsClientForegroundOrHosted(savedClientPid)) {
            hideAllPopups();
            postCallbackToHwnd(savedClientHwnd, UiHostCallbackType::HostHidPopups);
            m_activeClientHwnd = nullptr;
            m_activeClientPid = 0;
            m_nonForegroundTicks = 0;
        }
    }

    void showMenuFromFloatingBar(HMENU hMenu, POINT anchor, bool openAbove) {
        if (!hMenu) {
            return;
        }
        HWND savedClientHwnd = m_activeClientHwnd;
        DWORD savedClientPid = m_activeClientPid;
        const uint64_t savedGen = m_clientBindGeneration;
        m_inPopupMenu = true;
        m_deferredHideAfterMenu = false;
        m_floatingBarWindow.setInPopupMenu(true);

        UINT flags = (openAbove ? TPM_BOTTOMALIGN : TPM_TOPALIGN) |
                     TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY;
        UINT cmd = RunKeyKeyModalPopupMenu(
            m_hInst, hMenu, flags, anchor, true, &IsKeyKeyPreferencesLaunchMenuId);

        m_floatingBarWindow.setInPopupMenu(false);
        m_inPopupMenu = false;

        bool launchedPref = false;
        if (cmd != 0) {
            UiHostPrefTarget prefTarget = UiHostPrefTarget::General;
            if (MapMenuIdToPrefTarget(cmd, prefTarget)) {
                launchedPref = true;
                if (!launchWhitelistedPreferences(prefTarget)) {
                    postCallbackToHwnd(savedClientHwnd, UiHostCallbackType::MenuCommand, static_cast<LPARAM>(cmd));
                }
            } else {
                postCallbackToHwnd(savedClientHwnd, UiHostCallbackType::MenuCommand, static_cast<LPARAM>(cmd));
            }
        }
        finishDeferredMenuHide(savedClientHwnd, savedClientPid, savedGen, launchedPref);
    }

    UINT showMenuFromSymbolWindow(HMENU hMenu, POINT anchor) {
        if (!hMenu) {
            return 0;
        }
        HWND savedClientHwnd = m_activeClientHwnd;
        DWORD savedClientPid = m_activeClientPid;
        const uint64_t savedGen = m_clientBindGeneration;
        m_inPopupMenu = true;
        m_deferredHideAfterMenu = false;
        m_symbolWindow.setInDropdownMenu(true);
        m_floatingBarWindow.setInPopupMenu(true);

        UINT cmd = RunKeyKeyModalPopupMenu(
            m_hInst,
            hMenu,
            TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTBUTTON,
            anchor,
            true,
            nullptr);

        m_symbolWindow.setInDropdownMenu(false);
        m_floatingBarWindow.setInPopupMenu(false);
        m_inPopupMenu = false;
        finishDeferredMenuHide(savedClientHwnd, savedClientPid, savedGen, false);
        if (m_activeClientHwnd != savedClientHwnd ||
            m_clientBindGeneration != savedGen ||
            !m_symbolWindow.isVisible()) {
            return 0;
        }
        return cmd;
    }

    bool launchWhitelistedPreferences(UiHostPrefTarget target) {
        // Never allow launching Preferences from High-IL or above (prevents UIPI escalation via WM_COPYDATA).
        if (IsCurrentProcessHighOrAboveIntegrity()) {
            return false;
        }
        bool valid = false;
        const wchar_t* args = WhitelistedPrefArgs(target, valid);
        if (!valid) {
            return false;
        }
        std::wstring prefPath;
        if (!m_exeDir.empty() && !HasEvictedMarkerFile(m_exeDir)) {
            std::wstring direct = m_exeDir + L"\\KeyKeyPreferences.exe";
            if (GetFileAttributesW(direct.c_str()) != INVALID_FILE_ATTRIBUTES) {
                prefPath = direct;
            }
        }
        if (prefPath.empty()) {
            prefPath = ResolveActiveRuntimeSubPath(nullptr, L"KeyKeyPreferences.exe");
        }
        if (prefPath.empty() || GetFileAttributesW(prefPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return false;
        }
        std::wstring workDir = m_exeDir;
        size_t slash = prefPath.find_last_of(L"\\/");
        if (slash != std::wstring::npos && slash > 0) {
            workDir = prefPath.substr(0, slash);
        }
        std::wstring argStr = (args && *args) ? std::wstring(args) : std::wstring();
        return LaunchOrActivateKeyKeyPreferences(prefPath, argStr, workDir);
    }

    void bindActiveClient(HWND senderHwnd, DWORD senderPid) {
        if (m_activeClientHwnd != senderHwnd) {
            if (m_activeClientHwnd != nullptr) {
                postCallback(UiHostCallbackType::HostHidPopups);
                hideAllPopups();
            }
            m_activeClientHwnd = senderHwnd;
            m_activeClientPid = senderPid;
            ++m_clientBindGeneration;
            m_deferredHideAfterMenu = false;
        } else if (m_deferredHideAfterMenu) {
            // Same client sent a fresh active presentation update after an earlier mid-menu HideAll.
            ++m_clientBindGeneration;
            m_deferredHideAfterMenu = false;
        }
        m_nonForegroundTicks = 0;
    }

    LRESULT handleCopyData(HWND senderHwnd, const COPYDATASTRUCT* cds) {
        if (HasEvictedMarkerFile(m_exeDir)) {
            PostQuitMessage(0);
            return 0;
        }
        if (!senderHwnd || !IsWindow(senderHwnd) || !cds || !cds->lpData ||
            cds->dwData != static_cast<ULONG_PTR>(kUiHostProtocolMagic) ||
            cds->cbData == 0 || cds->cbData > kUiHostMaxPayloadBytes) {
            return 0;
        }

        DWORD senderPid = 0;
        GetWindowThreadProcessId(senderHwnd, &senderPid);
        DWORD senderSession = 0;
        DWORD selfSession = 0;
        if (senderPid == 0 ||
            !ProcessIdToSessionId(senderPid, &senderSession) ||
            !ProcessIdToSessionId(GetCurrentProcessId(), &selfSession) ||
            senderSession != selfSession) {
            return 0;
        }

        UiHostWireReader r(static_cast<const uint8_t*>(cds->lpData), cds->cbData);
        UiHostCommand cmd = UiHostCommand::HideAll;
        if (!r.readHeader(cmd)) {
            return 0;
        }

        switch (cmd) {
            case UiHostCommand::UpdateCandidate: {
                CandidateWindowData data;
                RECT caretRect = {};
                bool useInputBufAnchor = false;
                if (!r.readCandidateData(data) || !r.readRect(caretRect) || !r.readBool(useInputBufAnchor) ||
                    !r.readCandidateAnnotationsTail(data)) {
                    return 0;
                }
                bindActiveClient(senderHwnd, senderPid);
                if (!ensureCandidateCreated()) {
                    return 0;
                }
                RECT effectiveAnchor = (useInputBufAnchor && m_inputBufferWindow.isVisible())
                    ? m_inputBufferWindow.cursorAnchorRect()
                    : caretRect;
                m_candidateWindow.updateAndShow(data, effectiveAnchor);
                return 1;
            }
            case UiHostCommand::HideCandidate: {
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    m_candidateWindow.hide();
                }
                return 1;
            }
            case UiHostCommand::ShowFloatingBar: {
                FloatingBarState st;
                int32_t savedX = -1, savedY = -1;
                bool updateOnly = false;
                KeyKeyPopupMenuSnapshot menuSnap;
                if (!r.readFloatingBarState(st) || !r.readI32(savedX) || !r.readI32(savedY) ||
                    !r.readBool(updateOnly) || !r.readMenuSnapshot(menuSnap) ||
                    !r.readFloatingBarPunctTail(
                        st, menuSnap.punctuationKeyboardAvailable, m_punctuationKeyboardWindow.isVisible())) {
                    return 0;
                }
                // In multi-UI-thread processes (e.g. WinUI 3 / Electron), a non-composing sibling
                // thread sending ShowFloatingBar must never steal active ownership and hide the
                // composing thread's live CandidateWindow / InputBufferWindow.
                if (m_activeClientHwnd != nullptr &&
                    m_activeClientHwnd != senderHwnd &&
                    m_activeClientPid == senderPid &&
                    IsWindow(m_activeClientHwnd) &&
                    (m_candidateWindow.isVisible() || m_inputBufferWindow.isVisible())) {
                    return 1;
                }
                bindActiveClient(senderHwnd, senderPid);
                m_menuSnapshot = std::move(menuSnap);
                if (!ensureFloatingBarCreated()) {
                    return 0;
                }
                if (updateOnly && m_floatingBarWindow.isVisible()) {
                    m_floatingBarWindow.updateState(st, savedX, savedY);
                } else {
                    m_floatingBarWindow.show(st, savedX, savedY);
                }
                return 1;
            }
            case UiHostCommand::HideFloatingBar: {
                LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    if (m_inPopupMenu && m_activeClientHwnd == senderHwnd) {
                        m_deferredHideAfterMenu = true;
                        if (m_floatingBarWindow.isVisible()) {
                            ack |= static_cast<LRESULT>(kUiHostAckFloatingBarDeferred);
                        }
                    } else {
                        m_floatingBarWindow.hide();
                    }
                }
                return ack;
            }
            case UiHostCommand::UpdateInputBuffer: {
                InputBufferWindowData data;
                RECT anchorRect = {};
                if (!r.readInputBufferData(data) || !r.readRect(anchorRect)) {
                    return 0;
                }
                bindActiveClient(senderHwnd, senderPid);
                if (!m_inputBufferWindow.ensureCreated(m_hInst, nullptr)) {
                    return 0;
                }
                m_inputBufferWindow.updateAndShow(data, anchorRect);
                return 1;
            }
            case UiHostCommand::HideInputBuffer: {
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    m_inputBufferWindow.hide();
                }
                return 1;
            }
            case UiHostCommand::ShowNotify: {
                bool isToolTip = false;
                std::wstring title, message;
                RECT anchorRect = {};
                bool nearCaret = false;
                std::string themeMode;
                if (!r.readBool(isToolTip) || !r.readWString(title) || !r.readWString(message) ||
                    !r.readRect(anchorRect) || !r.readBool(nearCaret) || !r.readString(themeMode)) {
                    return 0;
                }
                bindActiveClient(senderHwnd, senderPid);
                NotifyWindow& targetWin = isToolTip ? m_toolTipWindow : m_notifyWindow;
                if (!targetWin.ensureCreated(m_hInst, nullptr)) {
                    return 0;
                }
                RECT effAnchor = (isToolTip && nearCaret && m_inputBufferWindow.isVisible())
                    ? m_inputBufferWindow.cursorAnchorRect()
                    : anchorRect;
                if (isToolTip) {
                    targetWin.showToolTip(message, effAnchor, themeMode);
                } else {
                    targetWin.showToast(title, message, effAnchor, nearCaret, themeMode);
                }
                return 1;
            }
            case UiHostCommand::HideNotify: {
                bool isToolTip = false;
                if (!r.readBool(isToolTip)) {
                    return 0;
                }
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    (isToolTip ? m_toolTipWindow : m_notifyWindow).hide();
                }
                return 1;
            }
            case UiHostCommand::ShowPunctKeyboard: {
                RECT anchorRect = {};
                bool followCursor = true;
                std::string themeMode, uiLang;
                if (!r.readRect(anchorRect) || !r.readBool(followCursor) ||
                    !r.readString(themeMode) || !r.readString(uiLang)) {
                    return 0;
                }
                bindActiveClient(senderHwnd, senderPid);
                if (!ensurePunctKeyboardCreated()) {
                    return 0;
                }
                m_punctuationKeyboardWindow.show(anchorRect, followCursor, themeMode, uiLang);
                return 1;
            }
            case UiHostCommand::HidePunctKeyboard: {
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    m_punctuationKeyboardWindow.hide();
                }
                return 1;
            }
            case UiHostCommand::ShowSymbolWindow: {
                std::vector<KeyKeySymbolCategory> cats;
                RECT anchorRect = {};
                bool anchorToBar = false;
                std::string themeMode, uiLang;
                uint32_t initCat = 0;
                if (!r.readSymbolCategories(cats) || !r.readRect(anchorRect) || !r.readBool(anchorToBar) ||
                    !r.readString(themeMode) || !r.readString(uiLang) || !r.readU32(initCat)) {
                    return 0;
                }
                bindActiveClient(senderHwnd, senderPid);
                if (!ensureSymbolWindowCreated()) {
                    return 0;
                }
                m_symbolCategories = std::move(cats);
                RECT effAnchor = anchorRect;
                if (anchorToBar && m_floatingBarWindow.hwnd() && m_floatingBarWindow.isVisible()) {
                    RECT barRc = {};
                    if (GetWindowRect(m_floatingBarWindow.hwnd(), &barRc)) {
                        effAnchor = barRc;
                    }
                }
                m_symbolWindow.show(m_symbolCategories, effAnchor, themeMode, uiLang, initCat);
                return 1;
            }
            case UiHostCommand::HideSymbolWindow: {
                LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    if (m_inPopupMenu && m_activeClientHwnd == senderHwnd) {
                        m_deferredHideAfterMenu = true;
                        if (m_symbolWindow.isVisible()) {
                            ack |= static_cast<LRESULT>(kUiHostAckSymbolWindowDeferred);
                        }
                    } else {
                        m_symbolWindow.hide();
                    }
                }
                return ack;
            }
            case UiHostCommand::SymbolNavKey: {
                uint32_t vk = 0;
                bool shiftDown = false, altDown = false;
                if (!r.readU32(vk) || !r.readBool(shiftDown) || !r.readBool(altDown)) {
                    return 0;
                }
                if (m_activeClientHwnd == senderHwnd && m_symbolWindow.isVisible()) {
                    std::wstring chosenSym;
                    m_symbolWindow.handleNavigationKey(static_cast<UINT>(vk), shiftDown, chosenSym, altDown);
                    if (!chosenSym.empty()) {
                        emitSymbolSelection(chosenSym);
                    }
                }
                return 1;
            }
            case UiHostCommand::HideAll: {
                LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                if (m_activeClientHwnd == nullptr || m_activeClientHwnd == senderHwnd) {
                    if (m_inPopupMenu && m_activeClientHwnd == senderHwnd) {
                        m_candidateWindow.hide();
                        m_inputBufferWindow.hide();
                        m_notifyWindow.hide();
                        m_toolTipWindow.hide();
                        m_punctuationKeyboardWindow.hide();
                        m_deferredHideAfterMenu = true;
                        if (m_floatingBarWindow.isVisible()) {
                            ack |= static_cast<LRESULT>(kUiHostAckFloatingBarDeferred);
                        }
                        if (m_symbolWindow.isVisible()) {
                            ack |= static_cast<LRESULT>(kUiHostAckSymbolWindowDeferred);
                        }
                    } else {
                        hideAllPopups();
                        m_activeClientHwnd = nullptr;
                        m_activeClientPid = 0;
                        m_nonForegroundTicks = 0;
                    }
                }
                return ack;
            }
            case UiHostCommand::LaunchPreferences: {
                uint32_t rawTarget = 0;
                if (!r.readU32(rawTarget)) {
                    return 0;
                }
                return launchWhitelistedPreferences(static_cast<UiHostPrefTarget>(rawTarget)) ? 1 : 0;
            }
            default:
                return 0;
        }
    }

    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_COPYDATA:
                return handleCopyData(reinterpret_cast<HWND>(wp), reinterpret_cast<const COPYDATASTRUCT*>(lp));
            case WM_TIMER:
                if (wp == kTimerClientWatchdog) {
                    if (HasEvictedMarkerFile(m_exeDir)) {
                        PostQuitMessage(0);
                        return 0;
                    }
                    if (m_activeClientHwnd != nullptr) {
                        if (!IsWindow(m_activeClientHwnd)) {
                            hideAllPopups();
                            m_activeClientHwnd = nullptr;
                            m_activeClientPid = 0;
                            m_nonForegroundTicks = 0;
                        } else if (!m_disableForegroundWatchdog && !m_inPopupMenu && anyPopupVisible()) {
                            if (IsClientForegroundOrHosted(m_activeClientPid)) {
                                m_nonForegroundTicks = 0;
                            } else if (++m_nonForegroundTicks >= kForegroundGraceTicks) {
                                postCallback(UiHostCallbackType::HostHidPopups);
                                hideAllPopups();
                                m_activeClientHwnd = nullptr;
                                m_activeClientPid = 0;
                                m_nonForegroundTicks = 0;
                            }
                        }
                    }
                }
                return 0;
            case WM_SETTINGCHANGE:
                if (lp == 0 || _wcsicmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                    InvalidateCachedSystemTheme();
                    if (m_floatingBarWindow.isVisible() && m_floatingBarWindow.hwnd()) {
                        SendMessageW(m_floatingBarWindow.hwnd(), WM_SETTINGCHANGE, wp, lp);
                    }
                }
                return 0;
            case WM_QUERYENDSESSION:
                return TRUE;
            case WM_ENDSESSION:
                if (wp) {
                    PostQuitMessage(0);
                }
                return 0;
            case WM_CLOSE:
                PostQuitMessage(0);
                return 0;
            default:
                return DefWindowProcW(m_ipcHwnd, msg, wp, lp);
        }
    }

    HINSTANCE m_hInst = nullptr;
    std::wstring m_ipcClassName;
    std::wstring m_exeDir;
    bool m_disableForegroundWatchdog = false;
    HWND m_ipcHwnd = nullptr;
    HWND m_activeClientHwnd = nullptr;
    DWORD m_activeClientPid = 0;
    uint64_t m_clientBindGeneration = 0;
    int m_nonForegroundTicks = 0;
    bool m_inPopupMenu = false;
    bool m_deferredHideAfterMenu = false;

    KeyKeyPopupMenuSnapshot m_menuSnapshot;
    std::vector<KeyKeySymbolCategory> m_symbolCategories;

    CandidateWindow m_candidateWindow;
    FloatingBarWindow m_floatingBarWindow;
    InputBufferWindow m_inputBufferWindow;
    NotifyWindow m_notifyWindow;
    NotifyWindow m_toolTipWindow;
    PunctuationKeyboardWindow m_punctuationKeyboardWindow;
    SymbolWindow m_symbolWindow;
};

} // namespace

} // namespace KeyKeyWin

extern "C" __declspec(dllexport) int WINAPI KeyKeyRunUiHostW(const wchar_t* reservedCmdLine) {
    HMODULE hSelfMod = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&KeyKeyRunUiHostW),
        &hSelfMod);
    HINSTANCE hInst = hSelfMod ? static_cast<HINSTANCE>(hSelfMod) : GetModuleHandleW(nullptr);

    std::wstring ipcClassName = KeyKeyWin::kUiHostWindowClassName;
    std::wstring evictEventName = KeyKeyWin::kUiHostEvictEventName;
    bool disableWatchdog = false;

    const wchar_t* rawCmd = (reservedCmdLine && reservedCmdLine[0] != L'\0')
        ? reservedCmdLine
        : GetCommandLineW();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(rawCmd, &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--test-class") == 0 && i + 1 < argc) {
                ipcClassName = argv[++i];
            } else if (wcscmp(argv[i], L"--evict-event") == 0 && i + 1 < argc) {
                evictEventName = argv[++i];
            } else if (wcscmp(argv[i], L"--no-watchdog") == 0) {
                disableWatchdog = true;
            }
        }
        LocalFree(argv);
    }

    const std::wstring exeDir = KeyKeyWin::GetExeDirectory();
    if (KeyKeyWin::HasEvictedMarkerFile(exeDir)) {
        return 0;
    }

    // Refuse to run the production session UI broker at Low/AppContainer or High/System integrity
    // (prevents Low-IL mutex squatting and High-IL UIPI privilege escalation).
    if (ipcClassName == KeyKeyWin::kUiHostWindowClassName &&
        !KeyKeyWin::IsCurrentProcessExactMediumIntegrity()) {
        return 0;
    }

    DWORD sessionId = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &sessionId);
    std::wstring mutexName = L"Local\\KeyKeyWin_UIHost_Mutex_S" + std::to_wstring(sessionId);
    if (ipcClassName != KeyKeyWin::kUiHostWindowClassName) {
        mutexName += L"_" + ipcClassName;
    }
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
    if (!hMutex) {
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(hMutex);
        return 0;
    }

    HANDLE hEvictEvent = KeyKeyWin::OpenOrCreateCrossSessionEvictEvent(evictEventName);
    if (hEvictEvent && WaitForSingleObject(hEvictEvent, 0) == WAIT_OBJECT_0) {
        CloseHandle(hEvictEvent);
        CloseHandle(hMutex);
        return 0;
    }

    KeyKeyWin::KeyKeyUiHostApp app(hInst, ipcClassName, exeDir, disableWatchdog);
    if (!app.createIpcWindow()) {
        if (hEvictEvent) CloseHandle(hEvictEvent);
        CloseHandle(hMutex);
        return 1;
    }

    bool running = true;
    while (running) {
        if (hEvictEvent) {
            DWORD waitRes = MsgWaitForMultipleObjects(1, &hEvictEvent, FALSE, INFINITE, QS_ALLINPUT);
            if (waitRes == WAIT_OBJECT_0) {
                break;
            }
        } else {
            if (WaitMessage() == 0) {
                break;
            }
        }

        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    app.destroyAll();
    if (hEvictEvent) {
        CloseHandle(hEvictEvent);
    }
    CloseHandle(hMutex);
    return 0;
}
