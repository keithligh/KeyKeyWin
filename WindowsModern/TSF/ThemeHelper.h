//
// ThemeHelper.h
// Windows 11 theme detection, Per-Monitor DPI helpers, DWM rounded corners, and monitor work-area clamping.
//

#pragma once

#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <algorithm>
#include <string>

namespace KeyKeyWin {

struct UiPalette {
    D2D1_COLOR_F background;
    D2D1_COLOR_F border;
    D2D1_COLOR_F accent;
    D2D1_COLOR_F highlightBg;
    D2D1_COLOR_F textPrimary;
    D2D1_COLOR_F textSecondary;
    D2D1_COLOR_F keyBadgeText;
    D2D1_COLOR_F keyBadgeHighlightText;
    bool isDark;
};

inline bool IsSystemAppsLightTheme() {
    HKEY hKey = nullptr;
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(hKey);
    }
    return value != 0;
}

inline bool IsSystemTaskbarLightTheme() {
    HKEY hKey = nullptr;
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(hKey, L"SystemUsesLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(hKey);
    }
    return value != 0;
}

inline UiPalette ResolveUiPalette(const std::string& themeMode) {
    bool useDark = false;
    bool classicPurple = false;
    if (themeMode == "Classic") {
        useDark = true;
        classicPurple = true;
    } else if (themeMode == "Dark") {
        useDark = true;
    } else if (themeMode == "Light") {
        useDark = false;
    } else {
        useDark = !IsSystemAppsLightTheme();
    }

    UiPalette p = {};
    p.isDark = useDark;
    if (classicPurple) {
        p.background = D2D1::ColorF(0.11f, 0.10f, 0.14f, 0.98f);
        p.border = D2D1::ColorF(0.49f, 0.25f, 0.68f, 1.0f);
        p.accent = D2D1::ColorF(0.57f, 0.28f, 0.80f, 1.0f);
        p.highlightBg = D2D1::ColorF(0.45f, 0.21f, 0.65f, 1.0f);
        p.textPrimary = D2D1::ColorF(0.97f, 0.97f, 0.99f, 1.0f);
        p.textSecondary = D2D1::ColorF(0.76f, 0.72f, 0.84f, 1.0f);
        p.keyBadgeText = D2D1::ColorF(0.84f, 0.66f, 0.98f, 1.0f);
        p.keyBadgeHighlightText = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
    } else if (useDark) {
        // Windows 11 Dark Fluent palette
        p.background = D2D1::ColorF(0.15f, 0.15f, 0.16f, 0.98f);
        p.border = D2D1::ColorF(0.28f, 0.28f, 0.30f, 1.0f);
        p.accent = D2D1::ColorF(0.38f, 0.68f, 0.98f, 1.0f);
        p.highlightBg = D2D1::ColorF(0.24f, 0.27f, 0.33f, 1.0f);
        p.textPrimary = D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f);
        p.textSecondary = D2D1::ColorF(0.68f, 0.68f, 0.72f, 1.0f);
        p.keyBadgeText = D2D1::ColorF(0.48f, 0.76f, 1.0f, 1.0f);
        p.keyBadgeHighlightText = D2D1::ColorF(0.60f, 0.84f, 1.0f, 1.0f);
    } else {
        // Windows 11 Light Fluent palette
        p.background = D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.99f);
        p.border = D2D1::ColorF(0.82f, 0.83f, 0.86f, 1.0f);
        p.accent = D2D1::ColorF(0.00f, 0.40f, 0.75f, 1.0f);
        p.highlightBg = D2D1::ColorF(0.90f, 0.94f, 0.99f, 1.0f);
        p.textPrimary = D2D1::ColorF(0.10f, 0.10f, 0.12f, 1.0f);
        p.textSecondary = D2D1::ColorF(0.42f, 0.43f, 0.47f, 1.0f);
        p.keyBadgeText = D2D1::ColorF(0.00f, 0.40f, 0.75f, 1.0f);
        p.keyBadgeHighlightText = D2D1::ColorF(0.00f, 0.32f, 0.65f, 1.0f);
    }
    return p;
}

inline UINT GetWindowDpiSafe(HWND hwnd, POINT fallbackPt = {0, 0}) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static HMODULE s_shcore = []() -> HMODULE {
        HMODULE h = GetModuleHandleW(L"shcore.dll");
        return h ? h : LoadLibraryW(L"shcore.dll");
    }();
    static GetDpiForMonitorFn s_getDpiForMonitor = s_shcore
        ? reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(s_shcore, "GetDpiForMonitor"))
        : nullptr;

    // When a target anchor point is supplied (e.g., before SetWindowPos across mixed-DPI monitors),
    // query the destination monitor's DPI first so initial layout matches the destination display.
    if ((fallbackPt.x != 0 || fallbackPt.y != 0) && s_getDpiForMonitor) {
        HMONITOR targetMon = MonitorFromPoint(fallbackPt, MONITOR_DEFAULTTONEAREST);
        if (targetMon) {
            UINT dx = 96, dy = 96;
            if (SUCCEEDED(s_getDpiForMonitor(targetMon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 72) {
                return dx;
            }
        }
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static GetDpiForWindowFn s_getDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (hwnd && s_getDpiForWindow) {
        UINT dpi = s_getDpiForWindow(hwnd);
        if (dpi >= 72) {
            return dpi;
        }
    }
    HMONITOR mon = MonitorFromPoint(fallbackPt, MONITOR_DEFAULTTONEAREST);
    if (s_getDpiForMonitor && mon) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(s_getDpiForMonitor(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 72) {
            return dx;
        }
    }
    HDC hdc = GetDC(nullptr);
    UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) {
        ReleaseDC(nullptr, hdc);
    }
    return (dpi >= 72) ? dpi : 96;
}

inline int ScaleByDpi(int px96, UINT dpi) {
    return MulDiv(px96, static_cast<int>(dpi), 96);
}

inline void ApplyWin11WindowChrome(HWND hwnd, bool isDark) {
    if (!hwnd) {
        return;
    }
    // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2
    DWORD cornerPref = 2;
    DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20
    BOOL darkAttr = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &darkAttr, sizeof(darkAttr));
}

inline POINT ClampPopupToMonitorWorkArea(const RECT& caretRect, int popupWidth, int popupHeight, int gapPx) {
    POINT anchor = {caretRect.left, caretRect.bottom};
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }

    int x = caretRect.left;
    int y = caretRect.bottom + gapPx;

    if (y + popupHeight > work.bottom) {
        int aboveY = caretRect.top - popupHeight - gapPx;
        if (aboveY >= work.top) {
            y = aboveY;
        } else {
            y = (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - popupHeight);
        }
    }
    if (y < work.top) {
        y = work.top;
    }
    if (x + popupWidth > work.right) {
        x = (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - popupWidth);
    }
    if (x < work.left) {
        x = work.left;
    }
    return POINT{x, y};
}

} // namespace KeyKeyWin
