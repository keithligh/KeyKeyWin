//
// UiHostClient.h
// AppContainer/LPAC-compatible HWND_MESSAGE IPC client for delegating Band-15 /
// DWM-cloaked UWP TSF popups to the lightweight Medium-IL KeyKeyUIHost.exe broker.
// KeyKeyWin created by Keith Li. MIT License.
//

#pragma once

#include "UiHostProtocol.h"

#include <functional>
#include <string>
#include <vector>

namespace KeyKeyWin {

class UiHostClient {
public:
    using CallbackFn = std::function<void(UiHostCallbackType type, LPARAM lParam)>;

    UiHostClient();
    ~UiHostClient();

    UiHostClient(const UiHostClient&) = delete;
    UiHostClient& operator=(const UiHostClient&) = delete;

    // Ensures sibling Medium-IL KeyKeyUIHost.exe is running when called from a non-AppContainer host.
    static bool EnsureHostProcessRunning(HINSTANCE hInst);

    // Test isolation hook so automated suites can target a private KeyKeyUIHost instance.
    static void SetHostWindowClassOverrideForTest(const wchar_t* className);
    static std::wstring ActiveHostWindowClassName();

    bool ensureCallbackWindow(HINSTANCE hInst, CallbackFn onCallback);
    void destroy();
    HWND callbackHwnd() const { return m_callbackHwnd; }

    bool isHostAvailable() const;
    HWND findHostHwnd() const;

    bool sendUpdateCandidate(const CandidateWindowData& data,
                             const RECT& caretRect,
                             bool useInputBufferAnchor);
    bool sendHideCandidate();
    bool sendShowFloatingBar(const FloatingBarState& state,
                             int savedPosX,
                             int savedPosY,
                             bool updateOnly,
                             const KeyKeyPopupMenuSnapshot& menuSnapshot);
    bool sendHideFloatingBar(bool* outDeferred = nullptr);
    bool sendUpdateInputBuffer(const InputBufferWindowData& data, const RECT& anchorCaretRect);
    bool sendHideInputBuffer();
    bool sendShowNotify(bool isToolTip,
                        const std::wstring& title,
                        const std::wstring& message,
                        const RECT& anchorRect,
                        bool nearCaret,
                        const std::string& themeMode);
    bool sendHideNotify(bool isToolTip);
    bool sendShowPunctKeyboard(const RECT& anchorRect,
                               bool followCursor,
                               const std::string& themeMode,
                               const std::string& uiLanguage);
    bool sendHidePunctKeyboard();
    bool sendShowSymbolWindow(const std::vector<KeyKeySymbolCategory>& categories,
                              const RECT& anchorRect,
                              bool anchorToFloatingBar,
                              const std::string& themeMode,
                              const std::string& uiLanguage,
                              size_t initialCategory);
    bool sendHideSymbolWindow(bool* outDeferred = nullptr);
    bool sendSymbolNavKey(UINT vk, bool shiftDown, bool altDown);
    bool sendHideAll(bool* outFloatingBarDeferred = nullptr, bool* outSymbolDeferred = nullptr);
    bool sendLaunchPreferences(UiHostPrefTarget target);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    DWORD_PTR sendPacketRaw(const UiHostWireWriter& writer);
    bool sendPacket(const UiHostWireWriter& writer);

    HWND m_callbackHwnd = nullptr;
    CallbackFn m_onCallback;
};

} // namespace KeyKeyWin
