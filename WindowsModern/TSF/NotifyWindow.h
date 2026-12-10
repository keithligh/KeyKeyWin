//
// NotifyWindow.h
// Non-activating Windows 11 mode-switch toast and reverse-lookup tooltip window.
//

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>

namespace KeyKeyWin {

class NotifyWindow {
public:
    NotifyWindow();
    ~NotifyWindow();

    bool ensureCreated(HINSTANCE hInst);
    void destroy();

    void showToast(const std::wstring& title,
                   const std::wstring& message,
                   const RECT& anchorRect,
                   bool nearCaret,
                   const std::string& themeMode);
    void hide();
    bool isVisible() const;
    HWND hwnd() const { return m_hwnd; }
    bool getRenderTargetDpi(float& dpiX, float& dpiY) const;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void render();
    void ensureD2DResources();
    void discardD2DResources();

    HWND m_hwnd = nullptr;
    std::wstring m_title;
    std::wstring m_message;
    std::string m_themeMode = "Auto";
    BYTE m_alpha = 240;
    int m_phase = 0; // 0 = hold, 1 = fade

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    ID2D1HwndRenderTarget* m_renderTarget = nullptr;
};

} // namespace KeyKeyWin
