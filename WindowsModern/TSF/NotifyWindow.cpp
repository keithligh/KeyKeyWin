//
// NotifyWindow.cpp
// Non-activating Windows 11 fluent mode-switch toast and reverse-lookup tooltip.
//

#include "NotifyWindow.h"
#include "ThemeHelper.h"

#include <algorithm>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kNotifyWindowClass = L"KeyKeyWin.TSF.NotifyWindow";
constexpr UINT_PTR kTimerHold = 1;
constexpr UINT_PTR kTimerFade = 2;

bool RegisterNotifyClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (GetClassInfoExW(hInst, kNotifyWindowClass, &wc)) {
        return true;
    }
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kNotifyWindowClass;
    return RegisterClassExW(&wc) != 0;
}

} // namespace

NotifyWindow::NotifyWindow() = default;

NotifyWindow::~NotifyWindow() {
    destroy();
}

bool NotifyWindow::ensureCreated(HINSTANCE hInst) {
    if (m_hwnd && IsWindow(m_hwnd)) {
        return true;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterNotifyClass(effectiveInst)) {
        return false;
    }
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED,
        kNotifyWindowClass,
        L"",
        WS_POPUP,
        0, 0, 180, 56,
        nullptr, nullptr, effectiveInst, nullptr);
    if (!m_hwnd) {
        return false;
    }
    SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&NotifyWindow::WndProc));
    SetLayeredWindowAttributes(m_hwnd, 0, 240, LWA_ALPHA);
    return true;
}

void NotifyWindow::destroy() {
    discardD2DResources();
    if (m_dwriteFactory) {
        m_dwriteFactory->Release();
        m_dwriteFactory = nullptr;
    }
    if (m_d2dFactory) {
        m_d2dFactory->Release();
        m_d2dFactory = nullptr;
    }
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void NotifyWindow::ensureD2DResources() {
    if (!m_d2dFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_d2dFactory);
    }
    if (!m_dwriteFactory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&m_dwriteFactory));
    }
    if (m_d2dFactory && m_hwnd && !m_renderTarget) {
        RECT rc = {};
        GetClientRect(m_hwnd, &rc);
        D2D1_SIZE_U sz = D2D1::SizeU(static_cast<UINT32>((std::max)(1L, rc.right - rc.left)),
                                     static_cast<UINT32>((std::max)(1L, rc.bottom - rc.top)));
        if (SUCCEEDED(m_d2dFactory->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(
                    D2D1_RENDER_TARGET_TYPE_DEFAULT,
                    D2D1::PixelFormat(),
                    96.0f,
                    96.0f),
                D2D1::HwndRenderTargetProperties(m_hwnd, sz),
                &m_renderTarget)) && m_renderTarget) {
            m_renderTarget->SetDpi(96.0f, 96.0f);
        }
    }
}

bool NotifyWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    if (!m_renderTarget) {
        return false;
    }
    m_renderTarget->GetDpi(&dpiX, &dpiY);
    return true;
}

void NotifyWindow::discardD2DResources() {
    if (m_renderTarget) {
        m_renderTarget->Release();
        m_renderTarget = nullptr;
    }
}

void NotifyWindow::showToast(const std::wstring& title,
                             const std::wstring& message,
                             const RECT& anchorRect,
                             bool nearCaret,
                             const std::string& themeMode) {
    if (!m_hwnd || (title.empty() && message.empty())) {
        return;
    }
    m_title = title;
    m_message = message;
    m_themeMode = themeMode;
    m_alpha = 242;
    m_phase = 0;

    UINT dpi = GetWindowDpiSafe(m_hwnd, POINT{anchorRect.left, anchorRect.bottom});
    int maxChars = static_cast<int>((std::max)(m_title.size(), m_message.size()));
    int width = ScaleByDpi((std::clamp)(96 + maxChars * 14, 150, 360), dpi);
    int height = ScaleByDpi(m_title.empty() ? 38 : 58, dpi);

    POINT pos = {};
    if (nearCaret) {
        pos = ClampPopupToMonitorWorkArea(anchorRect, width, height, ScaleByDpi(8, dpi));
    } else {
        HMONITOR mon = MonitorFromPoint(POINT{anchorRect.left, anchorRect.bottom}, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (mon && GetMonitorInfoW(mon, &mi)) {
            work = mi.rcWork;
        }
        int margin = ScaleByDpi(16, dpi);
        pos.x = work.right - width - margin;
        pos.y = work.top + margin;
    }

    UiPalette pal = ResolveUiPalette(m_themeMode);
    ApplyWin11WindowChrome(m_hwnd, pal.isDark);
    SetLayeredWindowAttributes(m_hwnd, 0, m_alpha, LWA_ALPHA);
    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (m_renderTarget) {
        m_renderTarget->Resize(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);

    KillTimer(m_hwnd, kTimerHold);
    KillTimer(m_hwnd, kTimerFade);
    SetTimer(m_hwnd, kTimerHold, 1400, nullptr);
}

void NotifyWindow::hide() {
    if (!m_hwnd) {
        return;
    }
    KillTimer(m_hwnd, kTimerHold);
    KillTimer(m_hwnd, kTimerFade);
    ShowWindow(m_hwnd, SW_HIDE);
}

bool NotifyWindow::isVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd) != FALSE;
}

LRESULT CALLBACK NotifyWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<NotifyWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        return self->handleMessage(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT NotifyWindow::handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(m_hwnd, &ps);
            render();
            EndPaint(m_hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == kTimerHold) {
                KillTimer(m_hwnd, kTimerHold);
                m_phase = 1;
                SetTimer(m_hwnd, kTimerFade, 40, nullptr);
            } else if (wp == kTimerFade) {
                if (m_alpha <= 36) {
                    hide();
                } else {
                    m_alpha = static_cast<BYTE>(m_alpha - 36);
                    SetLayeredWindowAttributes(m_hwnd, 0, m_alpha, LWA_ALPHA);
                }
            }
            return 0;
        default:
            return DefWindowProcW(m_hwnd, msg, wp, lp);
    }
}

void NotifyWindow::render() {
    ensureD2DResources();
    if (!m_renderTarget || !m_dwriteFactory) {
        return;
    }
    RECT rc = {};
    GetClientRect(m_hwnd, &rc);
    float w = static_cast<float>(rc.right - rc.left);
    float h = static_cast<float>(rc.bottom - rc.top);
    UINT dpi = GetWindowDpiSafe(m_hwnd);
    float scale = static_cast<float>(dpi) / 96.0f;

    UiPalette pal = ResolveUiPalette(m_themeMode);
    m_renderTarget->BeginDraw();
    m_renderTarget->Clear(pal.background);

    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* accentBrush = nullptr;
    ID2D1SolidColorBrush* primaryBrush = nullptr;
    ID2D1SolidColorBrush* secondaryBrush = nullptr;
    m_renderTarget->CreateSolidColorBrush(pal.border, &borderBrush);
    m_renderTarget->CreateSolidColorBrush(pal.accent, &accentBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textPrimary, &primaryBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textSecondary, &secondaryBrush);

    // Subtle accent top bar + border
    if (accentBrush) {
        m_renderTarget->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, 3.0f * scale), accentBrush);
    }
    if (borderBrush) {
        m_renderTarget->DrawRectangle(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), borderBrush, 1.0f);
    }

    float padX = 12.0f * scale;
    if (!m_title.empty() && secondaryBrush) {
        IDWriteTextFormat* titleFmt = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                11.0f * scale, L"zh-TW", &titleFmt))) {
            D2D1_RECT_F tr = D2D1::RectF(padX, 6.0f * scale, w - padX, 24.0f * scale);
            m_renderTarget->DrawTextW(m_title.c_str(), static_cast<UINT32>(m_title.size()), titleFmt, tr, secondaryBrush);
            titleFmt->Release();
        }
    }

    if (!m_message.empty() && primaryBrush) {
        IDWriteTextFormat* bodyFmt = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                14.0f * scale, L"zh-TW", &bodyFmt))) {
            float topY = m_title.empty() ? (8.0f * scale) : (25.0f * scale);
            D2D1_RECT_F br = D2D1::RectF(padX, topY, w - padX, h - 6.0f * scale);
            m_renderTarget->DrawTextW(m_message.c_str(), static_cast<UINT32>(m_message.size()), bodyFmt, br, primaryBrush);
            bodyFmt->Release();
        }
    }

    if (borderBrush) borderBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (primaryBrush) primaryBrush->Release();
    if (secondaryBrush) secondaryBrush->Release();

    if (m_renderTarget->EndDraw() == D2DERR_RECREATE_TARGET) {
        discardD2DResources();
    }
}

} // namespace KeyKeyWin
