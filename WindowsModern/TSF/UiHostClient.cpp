//
// UiHostClient.cpp
// AppContainer/LPAC-compatible HWND_MESSAGE IPC client for delegating Band-15 /
// DWM-cloaked UWP TSF popups to the lightweight Medium-IL KeyKeyUIHost.exe broker.
// KeyKeyWin created by Keith Li. MIT License.
//

#include "UiHostClient.h"
#include "ComServer.h"
#include "ThemeHelper.h"

#include <atomic>
#include <mutex>

namespace KeyKeyWin {

namespace {

std::mutex& HostOverrideMutex() {
    static std::mutex m;
    return m;
}

std::wstring& HostClassOverrideStorage() {
    static std::wstring s;
    return s;
}

bool RegisterCallbackWindowClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (GetClassInfoExW(hInst, kUiHostClientWindowClassName, &wc)) {
        return true;
    }
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.lpszClassName = kUiHostClientWindowClassName;
    return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool IsUiHostEvictionSignaled(const std::wstring& exeDir) {
    HANDLE hEvt = OpenEventW(SYNCHRONIZE, FALSE, kUiHostEvictEventName);
    if (hEvt) {
        DWORD waitRes = WaitForSingleObject(hEvt, 0);
        CloseHandle(hEvt);
        if (waitRes == WAIT_OBJECT_0) {
            return true;
        }
    }
    if (!exeDir.empty()) {
        std::wstring marker = exeDir + L"\\.keykey_evicted";
        if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return true;
        }
    }
    return false;
}

} // namespace

UiHostClient::UiHostClient() = default;

UiHostClient::~UiHostClient() {
    destroy();
}

void UiHostClient::SetHostWindowClassOverrideForTest(const wchar_t* className) {
    std::lock_guard<std::mutex> lock(HostOverrideMutex());
    if (className && *className) {
        HostClassOverrideStorage() = className;
    } else {
        HostClassOverrideStorage().clear();
    }
}

std::wstring UiHostClient::ActiveHostWindowClassName() {
    std::lock_guard<std::mutex> lock(HostOverrideMutex());
    if (!HostClassOverrideStorage().empty()) {
        return HostClassOverrideStorage();
    }
    return std::wstring(kUiHostWindowClassName);
}

bool UiHostClient::EnsureHostProcessRunning(HINSTANCE hInst) {
    // Only spawn the Medium-IL UI broker from exact Medium-IL hosts so elevated Admin hosts
    // never spawn a High-IL broker (UIPI/ShellExecute escalation) and Low-IL/AppContainer hosts
    // cannot squat the session mutex.
    if (!IsCurrentProcessExactMediumIntegrity()) {
        return false;
    }
    // Never leak a detached build-dir KeyKeyUIHost.exe process out of hermetic unit tests.
    {
        std::lock_guard<std::mutex> lock(HostOverrideMutex());
        if (HostClassOverrideStorage().empty() &&
            GetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr, 0) > 0) {
            return false;
        }
    }
    const std::wstring hostClass = ActiveHostWindowClassName();
    if (FindWindowExW(HWND_MESSAGE, nullptr, hostClass.c_str(), nullptr) != nullptr) {
        return true;
    }

    // Rate-limit spawn probes so missing binaries in isolated test dirs add zero overhead.
    static std::atomic<ULONGLONG> s_lastAttemptTick{0};
    const ULONGLONG now = GetTickCount64();
    ULONGLONG prev = s_lastAttemptTick.load(std::memory_order_relaxed);
    if (prev != 0 && (now - prev) < 5000ULL) {
        return false;
    }
    if (!s_lastAttemptTick.compare_exchange_strong(prev, now, std::memory_order_relaxed)) {
        return false;
    }

    std::wstring exePath = ResolveActiveRuntimeSubPath(hInst, L"KeyKeyUIHost.exe");
    if (exePath.empty()) {
        std::wstring dllPath;
        if (FAILED(GetModuleFullPath(hInst, dllPath)) || dllPath.empty()) {
            return false;
        }
        size_t slashPos = dllPath.find_last_of(L"\\/");
        if (slashPos == std::wstring::npos) {
            return false;
        }
        exePath = dllPath.substr(0, slashPos) + L"\\KeyKeyUIHost.exe";
    }
    size_t exeSlash = exePath.find_last_of(L"\\/");
    if (exeSlash == std::wstring::npos) {
        return false;
    }
    std::wstring exeDir = exePath.substr(0, exeSlash);
    if (IsUiHostEvictionSignaled(exeDir)) {
        return false;
    }
    DWORD attrs = GetFileAttributesW(exePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }

    std::wstring cmdLine = L"\"" + exePath + L"\" --background";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(
            exePath.c_str(),
            &cmdLine[0],
            nullptr,
            nullptr,
            FALSE,
            DETACHED_PROCESS | CREATE_NO_WINDOW,
            nullptr,
            exeDir.c_str(),
            &si,
            &pi)) {
        return false;
    }
    if (pi.hThread) CloseHandle(pi.hThread);
    if (pi.hProcess) CloseHandle(pi.hProcess);
    return true;
}

bool UiHostClient::ensureCallbackWindow(HINSTANCE hInst, CallbackFn onCallback) {
    m_onCallback = std::move(onCallback);
    if (m_callbackHwnd && IsWindow(m_callbackHwnd)) {
        return true;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterCallbackWindowClass(effectiveInst)) {
        return false;
    }
    m_callbackHwnd = CreateWindowExW(
        0,
        kUiHostClientWindowClassName,
        L"",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        effectiveInst,
        nullptr);
    if (!m_callbackHwnd) {
        return false;
    }
    SetWindowLongPtrW(m_callbackHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(m_callbackHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&UiHostClient::WndProc));
    ChangeWindowMessageFilterEx(m_callbackHwnd, kMsgUiHostCallback, MSGFLT_ALLOW, nullptr);
    return true;
}

void UiHostClient::destroy() {
    m_onCallback = nullptr;
    if (m_callbackHwnd) {
        HWND hwnd = m_callbackHwnd;
        m_callbackHwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
    }
}

HWND UiHostClient::findHostHwnd() const {
    const std::wstring hostClass = ActiveHostWindowClassName();
    return FindWindowExW(HWND_MESSAGE, nullptr, hostClass.c_str(), nullptr);
}

bool UiHostClient::isHostAvailable() const {
    return findHostHwnd() != nullptr;
}

LRESULT CALLBACK UiHostClient::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<UiHostClient*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        if (msg == kMsgUiHostCallback) {
            if (self->m_onCallback) {
                self->m_onCallback(static_cast<UiHostCallbackType>(static_cast<uint32_t>(wp)), lp);
            }
            return 0;
        }
        if (msg == WM_NCDESTROY) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            self->m_callbackHwnd = nullptr;
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

DWORD_PTR UiHostClient::sendPacketRaw(const UiHostWireWriter& writer) {
    if (!writer.ok() || !m_callbackHwnd || !IsWindow(m_callbackHwnd)) {
        return 0;
    }
    HWND hostHwnd = findHostHwnd();
    if (!hostHwnd) {
        return 0;
    }
    const auto& payload = writer.bytes();
    COPYDATASTRUCT cds = {};
    cds.dwData = static_cast<ULONG_PTR>(kUiHostProtocolMagic);
    cds.cbData = static_cast<DWORD>(payload.size());
    cds.lpData = const_cast<uint8_t*>(payload.data());

    DWORD_PTR ack = 0;
    LRESULT sent = SendMessageTimeoutW(
        hostHwnd,
        WM_COPYDATA,
        reinterpret_cast<WPARAM>(m_callbackHwnd),
        reinterpret_cast<LPARAM>(&cds),
        SMTO_ABORTIFHUNG | SMTO_BLOCK,
        1500,
        &ack);
    return (sent != 0) ? ack : 0;
}

bool UiHostClient::sendPacket(const UiHostWireWriter& writer) {
    return sendPacketRaw(writer) != 0;
}

bool UiHostClient::sendUpdateCandidate(const CandidateWindowData& data,
                                       const RECT& caretRect,
                                       bool useInputBufferAnchor) {
    UiHostWireWriter w(UiHostCommand::UpdateCandidate);
    w.writeCandidateData(data);
    w.writeRect(caretRect);
    w.writeBool(useInputBufferAnchor);
    w.writeCandidateAnnotationsTail(data);
    return sendPacket(w);
}

bool UiHostClient::sendHideCandidate() {
    UiHostWireWriter w(UiHostCommand::HideCandidate);
    return sendPacket(w);
}

bool UiHostClient::sendShowFloatingBar(const FloatingBarState& state,
                                       int savedPosX,
                                       int savedPosY,
                                       bool updateOnly,
                                       const KeyKeyPopupMenuSnapshot& menuSnapshot) {
    UiHostWireWriter w(UiHostCommand::ShowFloatingBar);
    w.writeFloatingBarState(state);
    w.writeI32(static_cast<int32_t>(savedPosX));
    w.writeI32(static_cast<int32_t>(savedPosY));
    w.writeBool(updateOnly);
    w.writeMenuSnapshot(menuSnapshot);
    w.writeBool(state.punctKeyboardAvailable);
    w.writeBool(state.punctKeyboardOpen);
    return sendPacket(w);
}

bool UiHostClient::sendHideFloatingBar(bool* outDeferred) {
    UiHostWireWriter w(UiHostCommand::HideFloatingBar);
    const DWORD_PTR ack = sendPacketRaw(w);
    if (outDeferred) {
        *outDeferred = (ack & kUiHostAckFloatingBarDeferred) != 0;
    }
    return ack != 0;
}

bool UiHostClient::sendUpdateInputBuffer(const InputBufferWindowData& data, const RECT& anchorCaretRect) {
    UiHostWireWriter w(UiHostCommand::UpdateInputBuffer);
    w.writeInputBufferData(data);
    w.writeRect(anchorCaretRect);
    return sendPacket(w);
}

bool UiHostClient::sendHideInputBuffer() {
    UiHostWireWriter w(UiHostCommand::HideInputBuffer);
    return sendPacket(w);
}

bool UiHostClient::sendShowNotify(bool isToolTip,
                                  const std::wstring& title,
                                  const std::wstring& message,
                                  const RECT& anchorRect,
                                  bool nearCaret,
                                  const std::string& themeMode) {
    UiHostWireWriter w(UiHostCommand::ShowNotify);
    w.writeBool(isToolTip);
    w.writeWString(title);
    w.writeWString(message);
    w.writeRect(anchorRect);
    w.writeBool(nearCaret);
    w.writeString(themeMode);
    return sendPacket(w);
}

bool UiHostClient::sendHideNotify(bool isToolTip) {
    UiHostWireWriter w(UiHostCommand::HideNotify);
    w.writeBool(isToolTip);
    return sendPacket(w);
}

bool UiHostClient::sendShowPunctKeyboard(const RECT& anchorRect,
                                         bool followCursor,
                                         const std::string& themeMode,
                                         const std::string& uiLanguage) {
    UiHostWireWriter w(UiHostCommand::ShowPunctKeyboard);
    w.writeRect(anchorRect);
    w.writeBool(followCursor);
    w.writeString(themeMode);
    w.writeString(uiLanguage);
    return sendPacket(w);
}

bool UiHostClient::sendHidePunctKeyboard() {
    UiHostWireWriter w(UiHostCommand::HidePunctKeyboard);
    return sendPacket(w);
}

bool UiHostClient::sendShowSymbolWindow(const std::vector<KeyKeySymbolCategory>& categories,
                                        const RECT& anchorRect,
                                        bool anchorToFloatingBar,
                                        const std::string& themeMode,
                                        const std::string& uiLanguage,
                                        size_t initialCategory) {
    UiHostWireWriter w(UiHostCommand::ShowSymbolWindow);
    w.writeSymbolCategories(categories);
    w.writeRect(anchorRect);
    w.writeBool(anchorToFloatingBar);
    w.writeString(themeMode);
    w.writeString(uiLanguage);
    w.writeU32(static_cast<uint32_t>(initialCategory));
    return sendPacket(w);
}

bool UiHostClient::sendHideSymbolWindow(bool* outDeferred) {
    UiHostWireWriter w(UiHostCommand::HideSymbolWindow);
    const DWORD_PTR ack = sendPacketRaw(w);
    if (outDeferred) {
        *outDeferred = (ack & kUiHostAckSymbolWindowDeferred) != 0;
    }
    return ack != 0;
}

bool UiHostClient::sendSymbolNavKey(UINT vk, bool shiftDown, bool altDown) {
    UiHostWireWriter w(UiHostCommand::SymbolNavKey);
    w.writeU32(static_cast<uint32_t>(vk));
    w.writeBool(shiftDown);
    w.writeBool(altDown);
    return sendPacket(w);
}

bool UiHostClient::sendHideAll(bool* outFloatingBarDeferred, bool* outSymbolDeferred) {
    UiHostWireWriter w(UiHostCommand::HideAll);
    const DWORD_PTR ack = sendPacketRaw(w);
    if (outFloatingBarDeferred) {
        *outFloatingBarDeferred = (ack & kUiHostAckFloatingBarDeferred) != 0;
    }
    if (outSymbolDeferred) {
        *outSymbolDeferred = (ack & kUiHostAckSymbolWindowDeferred) != 0;
    }
    return ack != 0;
}

bool UiHostClient::sendLaunchPreferences(UiHostPrefTarget target) {
    UiHostWireWriter w(UiHostCommand::LaunchPreferences);
    w.writeU32(static_cast<uint32_t>(target));
    return sendPacket(w);
}

} // namespace KeyKeyWin
