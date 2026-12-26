//
// ThemeHelper.h
// Windows 11 theme detection, Per-Monitor DPI helpers, DWM rounded corners, and monitor work-area clamping.
//

#pragma once

#include "UiTypes.h"

#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#ifndef WM_POINTERACTIVATE
#define WM_POINTERACTIVATE 0x024B
#endif
#ifndef PA_NOACTIVATE
#define PA_NOACTIVATE 3
#endif
#ifndef EVENT_OBJECT_IME_SHOW
#define EVENT_OBJECT_IME_SHOW 0x8027
#endif
#ifndef EVENT_OBJECT_IME_HIDE
#define EVENT_OBJECT_IME_HIDE 0x8028
#endif
#ifndef EVENT_OBJECT_IME_CHANGE
#define EVENT_OBJECT_IME_CHANGE 0x8029
#endif
#ifndef MSGFLT_ALLOW
#define MSGFLT_ALLOW 1
#endif

namespace KeyKeyWin {

struct UiPalette {
    D2D1_COLOR_F background;
    D2D1_COLOR_F border;
    D2D1_COLOR_F accent;
    D2D1_COLOR_F highlightBg;
    D2D1_COLOR_F textPrimary;
    D2D1_COLOR_F textSecondary;
    bool isDark;
};

struct CachedSystemThemeState {
    std::atomic<uint64_t> appsTickMs{0};
    std::atomic<bool> appsLight{true};
    std::atomic<uint64_t> taskbarTickMs{0};
    std::atomic<bool> taskbarLight{false};
};

inline CachedSystemThemeState& GetCachedSystemThemeState() {
    static CachedSystemThemeState s;
    return s;
}

inline void InvalidateCachedSystemTheme() {
    auto& s = GetCachedSystemThemeState();
    s.appsTickMs.store(0, std::memory_order_relaxed);
    s.taskbarTickMs.store(0, std::memory_order_relaxed);
}

inline bool IsSystemAppsLightTheme() {
    constexpr uint64_t kThemeCacheTtlMs = 2000ULL;
    auto& s = GetCachedSystemThemeState();
    const uint64_t now = GetTickCount64();
    const uint64_t prev = s.appsTickMs.load(std::memory_order_acquire);
    if (prev != 0 && (now - prev) < kThemeCacheTtlMs) {
        return s.appsLight.load(std::memory_order_relaxed);
    }
    HKEY hKey = nullptr;
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(hKey);
    }
    const bool isLight = (value != 0);
    s.appsLight.store(isLight, std::memory_order_relaxed);
    s.appsTickMs.store(now != 0 ? now : 1ULL, std::memory_order_release);
    return isLight;
}

inline bool IsSystemTaskbarLightTheme() {
    constexpr uint64_t kThemeCacheTtlMs = 2000ULL;
    auto& s = GetCachedSystemThemeState();
    const uint64_t now = GetTickCount64();
    const uint64_t prev = s.taskbarTickMs.load(std::memory_order_acquire);
    if (prev != 0 && (now - prev) < kThemeCacheTtlMs) {
        return s.taskbarLight.load(std::memory_order_relaxed);
    }
    HKEY hKey = nullptr;
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(hKey, L"SystemUsesLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(hKey);
    }
    const bool isLight = (value != 0);
    s.taskbarLight.store(isLight, std::memory_order_relaxed);
    s.taskbarTickMs.store(now != 0 ? now : 1ULL, std::memory_order_release);
    return isLight;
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
    } else if (useDark) {
        // Windows 11 Dark Fluent palette
        p.background = D2D1::ColorF(0.15f, 0.15f, 0.16f, 0.98f);
        p.border = D2D1::ColorF(0.28f, 0.28f, 0.30f, 1.0f);
        p.accent = D2D1::ColorF(0.38f, 0.68f, 0.98f, 1.0f);
        p.highlightBg = D2D1::ColorF(0.24f, 0.27f, 0.33f, 1.0f);
        p.textPrimary = D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f);
        p.textSecondary = D2D1::ColorF(0.68f, 0.68f, 0.72f, 1.0f);
    } else {
        // Windows 11 Light Fluent palette
        p.background = D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.99f);
        p.border = D2D1::ColorF(0.82f, 0.83f, 0.86f, 1.0f);
        p.accent = D2D1::ColorF(0.00f, 0.40f, 0.75f, 1.0f);
        p.highlightBg = D2D1::ColorF(0.90f, 0.94f, 0.99f, 1.0f);
        p.textPrimary = D2D1::ColorF(0.10f, 0.10f, 0.12f, 1.0f);
        p.textSecondary = D2D1::ColorF(0.42f, 0.43f, 0.47f, 1.0f);
    }
    return p;
}

inline bool TryParseCustomColor(const std::string& raw, D2D1_COLOR_F& outColor) {
    if (raw.empty()) {
        return false;
    }
    // Check legacy Yahoo! KeyKey 1.1.2528 serialized forms before stripping spaces:
    //   "Color <signed_or_unsigned_32bit_argb>" (e.g. "Color -16711936" from .NET Color.ToArgb())
    //   "Color <r> <g> <b>" (decimal 0..255 channel triplet)
    {
        std::vector<std::string> tokens;
        size_t pos = 0;
        while (pos < raw.size()) {
            while (pos < raw.size() &&
                   (raw[pos] == ' ' || raw[pos] == '\t' || raw[pos] == '\r' || raw[pos] == '\n')) {
                ++pos;
            }
            if (pos >= raw.size()) {
                break;
            }
            size_t start = pos;
            while (pos < raw.size() &&
                   raw[pos] != ' ' && raw[pos] != '\t' && raw[pos] != '\r' && raw[pos] != '\n') {
                ++pos;
            }
            tokens.emplace_back(raw.substr(start, pos - start));
        }
        auto equalsColorWord = [](const std::string& t) -> bool {
            if (t.size() != 5) return false;
            constexpr char kTarget[6] = "color";
            for (size_t i = 0; i < 5; ++i) {
                char c = t[i];
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                if (c != kTarget[i]) return false;
            }
            return true;
        };
        auto parseSigned64 = [](const std::string& t, int64_t& out) -> bool {
            if (t.empty()) return false;
            size_t idx = 0;
            bool neg = false;
            if (t[idx] == '-' || t[idx] == '+') {
                neg = (t[idx] == '-');
                ++idx;
            }
            if (idx >= t.size()) return false;
            uint64_t acc = 0;
            for (; idx < t.size(); ++idx) {
                char ch = t[idx];
                if (ch < '0' || ch > '9') return false;
                uint64_t digit = static_cast<uint64_t>(ch - '0');
                if (acc > (0xFFFFFFFFULL + 1ULL)) return false;
                acc = acc * 10ULL + digit;
            }
            if (neg) {
                if (acc > 2147483648ULL) return false;
                out = (acc == 2147483648ULL)
                    ? static_cast<int64_t>(-2147483648LL)
                    : -static_cast<int64_t>(acc);
            } else {
                if (acc > 0xFFFFFFFFULL) return false;
                out = static_cast<int64_t>(acc);
            }
            return true;
        };
        auto parseByte = [](const std::string& t, int& out) -> bool {
            if (t.empty() || t.size() > 3) return false;
            int acc = 0;
            for (char ch : t) {
                if (ch < '0' || ch > '9') return false;
                acc = acc * 10 + (ch - '0');
            }
            if (acc < 0 || acc > 255) return false;
            out = acc;
            return true;
        };
        if (tokens.size() == 2 && equalsColorWord(tokens[0])) {
            int64_t signedArgb = 0;
            if (parseSigned64(tokens[1], signedArgb)) {
                uint32_t argb = static_cast<uint32_t>(signedArgb);
                uint32_t r = (argb >> 16) & 0xFFu;
                uint32_t g = (argb >> 8) & 0xFFu;
                uint32_t b = argb & 0xFFu;
                outColor = D2D1::ColorF(
                    static_cast<float>(r) / 255.0f,
                    static_cast<float>(g) / 255.0f,
                    static_cast<float>(b) / 255.0f,
                    1.0f);
                return true;
            }
        } else if (tokens.size() == 4 && equalsColorWord(tokens[0])) {
            int r = 0, g = 0, b = 0;
            if (parseByte(tokens[1], r) && parseByte(tokens[2], g) && parseByte(tokens[3], b)) {
                outColor = D2D1::ColorF(
                    static_cast<float>(r) / 255.0f,
                    static_cast<float>(g) / 255.0f,
                    static_cast<float>(b) / 255.0f,
                    1.0f);
                return true;
            }
        }
    }
    std::string s;
    s.reserve(raw.size());
    for (char c : raw) {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            s.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
        }
    }
    if (s.empty() || s == "default" || s == "auto" || s == "themedefault") {
        return false;
    }
    if (s == "purple") { outColor = D2D1::ColorF(0.45f, 0.21f, 0.65f, 1.0f); return true; }
    if (s == "blue")   { outColor = D2D1::ColorF(0.08f, 0.42f, 0.78f, 1.0f); return true; }
    if (s == "green")  { outColor = D2D1::ColorF(0.12f, 0.52f, 0.28f, 1.0f); return true; }
    if (s == "red")    { outColor = D2D1::ColorF(0.72f, 0.16f, 0.20f, 1.0f); return true; }
    if (s == "orange") { outColor = D2D1::ColorF(0.84f, 0.44f, 0.08f, 1.0f); return true; }
    if (s == "black")  { outColor = D2D1::ColorF(0.06f, 0.06f, 0.08f, 0.98f); return true; }
    if (s == "white")  { outColor = D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.99f); return true; }
    if (s == "darkgray" || s == "darkgrey")   { outColor = D2D1::ColorF(0.20f, 0.20f, 0.23f, 0.99f); return true; }
    if (s == "lightgray" || s == "lightgrey") { outColor = D2D1::ColorF(0.89f, 0.91f, 0.94f, 0.99f); return true; }
    if (s == "gray" || s == "grey") { outColor = D2D1::ColorF(0.32f, 0.33f, 0.36f, 0.98f); return true; }
    if (s == "yellow") { outColor = D2D1::ColorF(0.95f, 0.80f, 0.16f, 1.0f); return true; }
    auto hexNib = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        return -1;
    };
    if (s.size() == 4 && s[0] == '#') {
        int r = hexNib(s[1]);
        int g = hexNib(s[2]);
        int b = hexNib(s[3]);
        if (r >= 0 && g >= 0 && b >= 0) {
            outColor = D2D1::ColorF(
                static_cast<float>((r << 4) | r) / 255.0f,
                static_cast<float>((g << 4) | g) / 255.0f,
                static_cast<float>((b << 4) | b) / 255.0f,
                1.0f);
            return true;
        }
    }
    if (s.size() == 7 && s[0] == '#') {
        int r1 = hexNib(s[1]), r2 = hexNib(s[2]);
        int g1 = hexNib(s[3]), g2 = hexNib(s[4]);
        int b1 = hexNib(s[5]), b2 = hexNib(s[6]);
        if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
            outColor = D2D1::ColorF(
                static_cast<float>((r1 << 4) | r2) / 255.0f,
                static_cast<float>((g1 << 4) | g2) / 255.0f,
                static_cast<float>((b1 << 4) | b2) / 255.0f,
                1.0f);
            return true;
        }
    }
    return false;
}

inline UiPalette ResolveUiPaletteWithCustomColors(const std::string& themeMode,
                                                  const std::string& highlightColor,
                                                  const std::string& backgroundColor,
                                                  const std::string& textColor) {
    UiPalette p = ResolveUiPalette(themeMode);
    D2D1_COLOR_F custom = {};
    if (TryParseCustomColor(backgroundColor, custom)) {
        float luma = 0.299f * custom.r + 0.587f * custom.g + 0.114f * custom.b;
        bool newDark = (luma < 0.5f);
        if (newDark != p.isDark) {
            p = ResolveUiPalette(newDark ? "Dark" : "Light");
        }
        p.background = custom;
        p.isDark = newDark;
        p.border = p.isDark
            ? D2D1::ColorF(0.32f, 0.32f, 0.36f, 1.0f)
            : D2D1::ColorF(0.76f, 0.77f, 0.82f, 1.0f);
    }
    if (TryParseCustomColor(highlightColor, custom)) {
        p.highlightBg = custom;
        p.accent = custom;
    }
    if (TryParseCustomColor(textColor, custom)) {
        p.textPrimary = custom;
        p.textSecondary = D2D1::ColorF(custom.r, custom.g, custom.b, 0.72f);
    }
    return p;
}

inline UINT GetWindowDpiSafe(HWND hwnd, POINT fallbackPt = {0, 0}, bool hasFallbackPt = false) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    auto queryMonitorDpi = [](HMONITOR mon) -> UINT {
        if (!mon) {
            return 0;
        }
        HMODULE hShcore = GetModuleHandleW(L"shcore.dll");
        bool loadedTemp = false;
        if (!hShcore) {
            hShcore = LoadLibraryW(L"shcore.dll");
            loadedTemp = (hShcore != nullptr);
        }
        UINT result = 0;
        if (hShcore) {
            auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(hShcore, "GetDpiForMonitor"));
            if (fn) {
                UINT dx = 96, dy = 96;
                if (SUCCEEDED(fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 72) {
                    result = dx;
                }
            }
            if (loadedTemp) {
                FreeLibrary(hShcore);
            }
        }
        return result;
    };

    // When a target anchor point is supplied (e.g., before SetWindowPos across mixed-DPI monitors,
    // including primary-monitor origin `{0, 0}`), query the destination monitor's DPI first.
    if (hasFallbackPt || fallbackPt.x != 0 || fallbackPt.y != 0) {
        HMONITOR targetMon = MonitorFromPoint(fallbackPt, MONITOR_DEFAULTTONEAREST);
        UINT monDpi = queryMonitorDpi(targetMon);
        if (monDpi >= 72) {
            return monDpi;
        }
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    auto getDpiForWindow = hUser32
        ? reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(hUser32, "GetDpiForWindow"))
        : nullptr;
    if (hwnd && getDpiForWindow) {
        UINT dpi = getDpiForWindow(hwnd);
        if (dpi >= 72) {
            return dpi;
        }
    }
    HMONITOR mon = MonitorFromPoint(fallbackPt, MONITOR_DEFAULTTONEAREST);
    UINT fallbackDpi = queryMonitorDpi(mon);
    if (fallbackDpi >= 72) {
        return fallbackDpi;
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

inline COLORREF D2DColorToColorRef(const D2D1_COLOR_F& c) {
    auto toByte = [](float v) -> BYTE {
        float clamped = (std::max)(0.0f, (std::min)(1.0f, v));
        return static_cast<BYTE>(clamped * 255.0f + 0.5f);
    };
    return RGB(toByte(c.r), toByte(c.g), toByte(c.b));
}

inline bool ApplyWin11WindowChrome(HWND hwnd, bool isDark, const D2D1_COLOR_F* borderColor = nullptr) {
    if (!hwnd) {
        return false;
    }
    // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2
    DWORD cornerPref = 2;
    DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20
    BOOL darkAttr = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &darkAttr, sizeof(darkAttr));
    // DWMWA_BORDER_COLOR = 34 (Windows 11 22000+ hardware rounded border matching corner radius)
    if (borderColor) {
        COLORREF borderRef = D2DColorToColorRef(*borderColor);
        return SUCCEEDED(DwmSetWindowAttribute(hwnd, 34, &borderRef, sizeof(borderRef)));
    }
    return false;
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

struct SharedDirect2DFactories {
    std::mutex mutex;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dwrite = nullptr;
};

inline SharedDirect2DFactories& GetSharedDirect2DFactories() {
    static SharedDirect2DFactories factories;
    return factories;
}

inline ID2D1Factory* AcquireSharedD2DFactory() {
    auto& f = GetSharedDirect2DFactories();
    std::lock_guard<std::mutex> lock(f.mutex);
    if (!f.d2d) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, &f.d2d);
    }
    if (f.d2d) {
        f.d2d->AddRef();
    }
    return f.d2d;
}

inline bool HasDirectWriteSystemFonts(IDWriteFactory* dw) {
    if (!dw) {
        return false;
    }
    IDWriteFontCollection* coll = nullptr;
    HRESULT hr = dw->GetSystemFontCollection(&coll, FALSE);
    UINT32 count = 0;
    if (SUCCEEDED(hr) && coll) {
        count = coll->GetFontFamilyCount();
        coll->Release();
    }
    return count > 0;
}

inline IDWriteFactory* AcquireSharedDWriteFactory() {
    auto& f = GetSharedDirect2DFactories();
    std::lock_guard<std::mutex> lock(f.mutex);
    if (!f.dwrite) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&f.dwrite));
        if (!f.dwrite || !HasDirectWriteSystemFonts(f.dwrite)) {
            if (f.dwrite) {
                f.dwrite->Release();
                f.dwrite = nullptr;
            }
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(&f.dwrite));
        }
    }
    if (f.dwrite) {
        f.dwrite->AddRef();
    }
    return f.dwrite;
}

inline bool CanRenderDirectWriteTextInCurrentProcess() {
    static const bool s_canRender = []() -> bool {
        IDWriteFactory* dw = AcquireSharedDWriteFactory();
        if (!dw) {
            return false;
        }
        const bool ok = HasDirectWriteSystemFonts(dw);
        dw->Release();
        return ok;
    }();
    return s_canRender;
}

inline void EvictSharedDirect2DFactories() {
    auto& f = GetSharedDirect2DFactories();
    std::lock_guard<std::mutex> lock(f.mutex);
    if (f.dwrite) {
        f.dwrite->Release();
        f.dwrite = nullptr;
    }
    if (f.d2d) {
        f.d2d->Release();
        f.d2d = nullptr;
    }
}

inline DWORD GetWindowBandSafe(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return 0;
    }
    using GetWindowBandFn = BOOL(WINAPI*)(HWND, DWORD*);
    static GetWindowBandFn s_getWindowBand = []() -> GetWindowBandFn {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        return hUser32
            ? reinterpret_cast<GetWindowBandFn>(GetProcAddress(hUser32, "GetWindowBand"))
            : nullptr;
    }();
    if (!s_getWindowBand) {
        return 0;
    }
    DWORD band = 0;
    return s_getWindowBand(hwnd, &band) ? band : 0;
}

inline DWORD GetWindowCloakedStateSafe(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return 0;
    }
    DWORD cloaked = 0;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return 0;
    }
    return cloaked;
}

inline bool IsPopupOwnerDegraded(HWND ownerHwnd) {
    if (!ownerHwnd || !IsWindow(ownerHwnd)) {
        return true;
    }
    if (IsIconic(ownerHwnd)) {
        return true;
    }
    if (GetWindowCloakedStateSafe(ownerHwnd) != 0) {
        return true;
    }
    return false;
}

// Normalizes a candidate popup owner HWND to a top-level GA_ROOT window belonging to BOTH
// the current process AND the current thread. Returning a cross-thread owner inside the same
// PID causes win32kfull!zzzAttachThreadInput and synchronous cross-thread window-manager
// deadlocks in multi-UI-thread Windows 11 apps (such as WinUI 3 Notepad.exe).
inline HWND NormalizePopupOwnerHwnd(HWND rawOwner) {
    if (!rawOwner || !IsWindow(rawOwner)) {
        return nullptr;
    }
    if ((GetWindowLongPtrW(rawOwner, GWL_STYLE) & WS_CHILD) != 0) {
        HWND root = GetAncestor(rawOwner, GA_ROOT);
        if (root && IsWindow(root)) {
            rawOwner = root;
        }
    }
    DWORD ownerPid = 0;
    DWORD ownerTid = GetWindowThreadProcessId(rawOwner, &ownerPid);
    if (ownerPid != GetCurrentProcessId() || ownerTid != GetCurrentThreadId()) {
        return nullptr;
    }
    return rawOwner;
}

inline bool NeedsPopupOwnerOrBandRebind(HWND existingHwnd, HWND rawDesiredOwner) {
    if (!existingHwnd || !IsWindow(existingHwnd)) {
        return true;
    }
    HWND currentOwner = GetWindow(existingHwnd, GW_OWNER);
    HWND desiredOwner = NormalizePopupOwnerHwnd(rawDesiredOwner);
    if (!desiredOwner || desiredOwner == existingHwnd) {
        // Rebind back to unowned if the current owner became dead, minimized, or DWM-cloaked
        // so Windows never keeps the owned candidate popup buried or cloaked alongside it.
        return currentOwner != nullptr && IsPopupOwnerDegraded(currentOwner);
    }
    return currentOwner != desiredOwner;
}

inline HWND CreateOwnedTopmostPopupWindow(DWORD exStyle,
                                          const wchar_t* className,
                                          const wchar_t* title,
                                          DWORD style,
                                          int x,
                                          int y,
                                          int width,
                                          int height,
                                          HWND rawOwnerHwnd,
                                          HINSTANCE hInst,
                                          void* createParam) {
    HWND owner = NormalizePopupOwnerHwnd(rawOwnerHwnd);
    HWND hwnd = CreateWindowExW(
        exStyle, className, title, style,
        x, y, width, height,
        owner, nullptr, hInst, createParam);
    if (!hwnd && owner != nullptr) {
        hwnd = CreateWindowExW(
            exStyle, className, title, style,
            x, y, width, height,
            nullptr, nullptr, hInst, createParam);
    }
    return hwnd;
}

inline void NotifyImePopupWindowPosChanged(HWND hwnd, const WINDOWPOS* wp) {
    if (!hwnd || !wp) {
        return;
    }
    if ((wp->flags & SWP_SHOWWINDOW) != 0) {
        NotifyWinEvent(EVENT_OBJECT_IME_SHOW, hwnd, OBJID_WINDOW, CHILDID_SELF);
    } else if ((wp->flags & SWP_HIDEWINDOW) != 0) {
        NotifyWinEvent(EVENT_OBJECT_IME_HIDE, hwnd, OBJID_WINDOW, CHILDID_SELF);
    } else if (IsWindowVisible(hwnd) &&
               ((wp->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE))) {
        NotifyWinEvent(EVENT_OBJECT_IME_CHANGE, hwnd, OBJID_WINDOW, CHILDID_SELF);
    }
}

inline bool IsCurrentProcessInputForeground() {
    const DWORD selfPid = GetCurrentProcessId();
    const DWORD selfTid = GetCurrentThreadId();
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD fgPid = 0;
        DWORD fgTid = GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid == selfPid) {
            if (fgTid != selfTid) {
                GUITHREADINFO gti = {};
                gti.cbSize = sizeof(gti);
                if (GetGUIThreadInfo(0, &gti)) {
                    HWND focusHwnd = gti.hwndFocus ? gti.hwndFocus : gti.hwndCaret;
                    if (focusHwnd) {
                        DWORD focusPid = 0;
                        DWORD focusTid = GetWindowThreadProcessId(focusHwnd, &focusPid);
                        if (focusPid == selfPid && focusTid != 0 && focusTid != selfTid) {
                            return false;
                        }
                    }
                }
            }
            return true;
        }
        // Universal UWP ApplicationFrameWindow check: only ApplicationFrameWindow hosts a child
        // UWP CoreWindow owned by selfPid (skip EnumChildWindows for Win32/Chromium/Electron hosts).
        wchar_t fgClass[32] = {};
        if (GetClassNameW(fg, fgClass, ARRAYSIZE(fgClass)) > 0 &&
            _wcsicmp(fgClass, L"ApplicationFrameWindow") == 0) {
            struct ChildPidProbe {
                DWORD targetPid;
                bool found;
            } probe{selfPid, false};
            EnumChildWindows(fg, [](HWND child, LPARAM lp) -> BOOL {
                auto* st = reinterpret_cast<ChildPidProbe*>(lp);
                DWORD pid = 0;
                GetWindowThreadProcessId(child, &pid);
                if (pid == st->targetPid) {
                    st->found = true;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&probe));
            if (probe.found) {
                return true;
            }
        }
    }
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(0, &gti)) {
        const HWND candidates[] = {
            gti.hwndFocus,
            gti.hwndActive,
            gti.hwndCaret,
            gti.hwndCapture,
            gti.hwndMenuOwner
        };
        for (HWND h : candidates) {
            if (h) {
                DWORD pid = 0;
                GetWindowThreadProcessId(h, &pid);
                if (pid == selfPid) {
                    return true;
                }
            }
        }
    }
    return false;
}

inline bool IsCurrentThreadInputForeground() {
    const DWORD selfTid = GetCurrentThreadId();
    HWND fg = GetForegroundWindow();
    if (fg) {
        if (GetWindowThreadProcessId(fg, nullptr) == selfTid) {
            return true;
        }
        wchar_t fgClass[32] = {};
        if (GetClassNameW(fg, fgClass, ARRAYSIZE(fgClass)) > 0 &&
            _wcsicmp(fgClass, L"ApplicationFrameWindow") == 0) {
            struct ChildTidProbe {
                DWORD targetTid;
                bool found;
            } probe{selfTid, false};
            EnumChildWindows(fg, [](HWND child, LPARAM lp) -> BOOL {
                auto* st = reinterpret_cast<ChildTidProbe*>(lp);
                if (GetWindowThreadProcessId(child, nullptr) == st->targetTid) {
                    st->found = true;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&probe));
            if (probe.found) {
                return true;
            }
        }
    }
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(0, &gti)) {
        const HWND candidates[] = {
            gti.hwndFocus,
            gti.hwndActive,
            gti.hwndCaret,
            gti.hwndCapture,
            gti.hwndMenuOwner
        };
        for (HWND h : candidates) {
            if (h && GetWindowThreadProcessId(h, nullptr) == selfTid) {
                return true;
            }
        }
    }
    return false;
}

inline bool IsRuntimeDirectoryEvictedInline(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return true;
    }
    std::wstring trimmed = dirPath;
    while (trimmed.size() > 3 && (trimmed.back() == L'\\' || trimmed.back() == L'/')) {
        trimmed.pop_back();
    }
    std::wstring marker = trimmed + L"\\.keykey_evicted";
    DWORD mAttrs = GetFileAttributesW(marker.c_str());
    if (mAttrs != INVALID_FILE_ATTRIBUTES && (mAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return true;
    }
    size_t slash = trimmed.find_last_of(L"\\/");
    std::wstring leaf = (slash != std::wstring::npos) ? trimmed.substr(slash + 1) : trimmed;
    for (wchar_t& ch : leaf) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    return leaf.rfind(L"keykeywin-pendingdelete-", 0) == 0;
}

inline std::wstring ResolveActiveRuntimeSubPath(HMODULE moduleHandle, const wchar_t* relativeSubPath) {
    if (!relativeSubPath || !*relativeSubPath) {
        return L"";
    }
    auto fileExists = [](const std::wstring& p) -> bool {
        if (p.empty()) return false;
        DWORD a = GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
    };
    auto trimSlash = [](std::wstring p) -> std::wstring {
        while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
            p.pop_back();
        }
        return p;
    };
    auto parentDir = [&](const std::wstring& p) -> std::wstring {
        std::wstring t = trimSlash(p);
        size_t pos = t.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return L"";
        if (pos == 2 && t.size() >= 3 && t[1] == L':') return t.substr(0, 3);
        return t.substr(0, pos);
    };
    auto joinPath = [&](const std::wstring& dir, const wchar_t* rel) -> std::wstring {
        if (dir.empty()) return rel;
        if (dir.back() == L'\\' || dir.back() == L'/') return dir + rel;
        return dir + L"\\" + rel;
    };
    auto getEnv = [](const wchar_t* name) -> std::wstring {
        DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
        if (needed == 0) return L"";
        std::wstring buf(needed, L'\0');
        DWORD got = GetEnvironmentVariableW(name, &buf[0], needed);
        buf.resize(got);
        return buf;
    };
    auto scanNewestRuntime = [&](const std::wstring& baseDir) -> std::wstring {
        if (baseDir.empty() || IsRuntimeDirectoryEvictedInline(baseDir)) return L"";
        std::wstring pattern = joinPath(baseDir, L"runtime-*");
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return L"";
        std::wstring bestName;
        std::wstring bestFile;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
            std::wstring name(fd.cFileName);
            std::wstring candDir = joinPath(baseDir, name.c_str());
            if (IsRuntimeDirectoryEvictedInline(candDir)) continue;
            std::wstring candFile = joinPath(candDir, relativeSubPath);
            if (!fileExists(candFile)) continue;
            if (bestName.empty() || name > bestName) {
                bestName = name;
                bestFile = candFile;
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
        return bestFile;
    };
    auto readHklmString = [](const wchar_t* subKey, const wchar_t* valName, REGSAM sam) -> std::wstring {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey, 0, sam, &hKey) != ERROR_SUCCESS || !hKey) {
            return L"";
        }
        DWORD type = 0;
        DWORD cb = 0;
        std::wstring out;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && cb > 0) {
            std::vector<wchar_t> buf((cb / sizeof(wchar_t)) + 2, L'\0');
            DWORD cbRead = static_cast<DWORD>((buf.size() - 1) * sizeof(wchar_t));
            if (RegQueryValueExW(hKey, valName, nullptr, &type,
                                 reinterpret_cast<LPBYTE>(buf.data()), &cbRead) == ERROR_SUCCESS) {
                out.assign(buf.data());
            }
        }
        RegCloseKey(hKey);
        return out;
    };

    // 1 & 2: Fast steady-state check next to loaded module or its parent directory.
    std::wstring modDir;
    std::wstring parent;
    {
        wchar_t buf[MAX_PATH * 4] = {};
        DWORD len = GetModuleFileNameW(moduleHandle, buf, ARRAYSIZE(buf));
        if (len > 0 && len < ARRAYSIZE(buf)) {
            std::wstring modPath(buf, len);
            modDir = parentDir(modPath);
            if (!modDir.empty()) {
                if (!IsRuntimeDirectoryEvictedInline(modDir)) {
                    std::wstring direct = joinPath(modDir, relativeSubPath);
                    if (fileExists(direct)) {
                        return direct;
                    }
                }
                parent = parentDir(modDir);
                if (!parent.empty() && !IsRuntimeDirectoryEvictedInline(parent)) {
                    std::wstring inParent = joinPath(parent, relativeSubPath);
                    if (fileExists(inParent)) {
                        return inParent;
                    }
                }
            }
        }
    }

    // 3: Explicit active-runtime test override (used by hermetic unit tests without mutating HKLM).
    std::wstring overrideRt = trimSlash(getEnv(L"KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE"));
    if (!overrideRt.empty() && !IsRuntimeDirectoryEvictedInline(overrideRt)) {
        std::wstring cand = joinPath(overrideRt, relativeSubPath);
        if (fileExists(cand)) {
            return cand;
        }
    }

    // 4: Installed machine registry lookup (skipped in isolated test env unless override was explicitly set).
    const bool isolatedTestEnv =
        overrideRt.empty() &&
        (!getEnv(L"KEYKEYWIN_DATA_DIR").empty() || !getEnv(L"KEYKEYWIN_USER_DIR").empty());
    if (!isolatedTestEnv) {
        std::wstring activeRt = trimSlash(readHklmString(
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KeyKeyWin",
            L"ActiveRuntimeDir",
            KEY_READ | KEY_WOW64_64KEY));
        if (!activeRt.empty() && !IsRuntimeDirectoryEvictedInline(activeRt)) {
            std::wstring cand = joinPath(activeRt, relativeSubPath);
            if (fileExists(cand)) {
                return cand;
            }
        }

        // HKLM\SOFTWARE\Classes\CLSID\{CLSID}\InprocServer32 is guaranteed readable even inside LPAC.
        std::wstring inprocDll = readHklmString(
            L"SOFTWARE\\Classes\\CLSID\\{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}\\InprocServer32",
            L"",
            KEY_READ | KEY_WOW64_64KEY);
        if (inprocDll.empty()) {
            inprocDll = readHklmString(
                L"SOFTWARE\\Classes\\CLSID\\{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}\\InprocServer32",
                L"",
                KEY_READ);
        }
        if (!inprocDll.empty()) {
            std::wstring inprocDir = parentDir(inprocDll);
            if (!inprocDir.empty() && !IsRuntimeDirectoryEvictedInline(inprocDir)) {
                std::wstring cand = joinPath(inprocDir, relativeSubPath);
                if (fileExists(cand)) {
                    return cand;
                }
            }
        }

        std::wstring installLoc = trimSlash(readHklmString(
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KeyKeyWin",
            L"InstallLocation",
            KEY_READ | KEY_WOW64_64KEY));
        if (!installLoc.empty() && !IsRuntimeDirectoryEvictedInline(installLoc)) {
            std::wstring candTop = joinPath(installLoc, relativeSubPath);
            if (fileExists(candTop)) {
                return candTop;
            }
            std::wstring newest = scanNewestRuntime(installLoc);
            if (!newest.empty()) {
                return newest;
            }
        }
    }

    // 5: Sibling runtime-* scan under parentDir (handles in-place upgrade under custom install paths).
    if (!parent.empty()) {
        std::wstring newest = scanNewestRuntime(parent);
        if (!newest.empty()) {
            return newest;
        }
    }

    return L"";
}

inline bool IsWindowResponsiveFast(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || IsHungAppWindow(hwnd)) {
        return false;
    }
    DWORD_PTR ack = 0;
    return SendMessageTimeoutW(
        hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_NORMAL, 50, &ack) != 0;
}

inline UINT RunKeyKeyModalPopupMenu(HINSTANCE hInst,
                                    HMENU hMenu,
                                    UINT tpmFlags,
                                    POINT screenAnchor,
                                    bool restorePrevForegroundOnNonPref = true,
                                    bool (*isPrefCmdFn)(UINT) = nullptr,
                                    HWND rawOwnerHwnd = nullptr) {
    if (!hMenu) {
        return 0;
    }
    HWND prevFg = GetForegroundWindow();
    HINSTANCE effInst = hInst ? hInst : GetModuleHandleW(nullptr);
    // 1x1 layered (alpha=1) visible helper popup satisfies win32k!xxxSetForegroundWindow's
    // IsWindowVisible requirement without flashing any pixel or tying menu teardown to FloatingBarWindow,
    // while optional host-root ownership via CreateOwnedTopmostPopupWindow preserves Band 6 inheritance
    // in LPAC hosts such as SearchHost.exe without triggering XAML Light Dismiss.
    HWND menuHwnd = CreateOwnedTopmostPopupWindow(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        L"STATIC",
        L"",
        WS_POPUP,
        screenAnchor.x, screenAnchor.y, 1, 1,
        rawOwnerHwnd,
        effInst,
        nullptr);
    UINT cmd = 0;
    bool shouldRestoreFg = false;
    if (menuHwnd) {
        SetLayeredWindowAttributes(menuHwnd, 0, 1, LWA_ALPHA);
        ShowWindow(menuHwnd, SW_SHOWNA);
        if (!SetForegroundWindow(menuHwnd) && prevFg && IsWindow(prevFg)) {
#ifdef _WIN64
            DWORD fgTid = GetWindowThreadProcessId(prevFg, nullptr);
            DWORD curTid = GetCurrentThreadId();
            if (fgTid != 0 && fgTid != curTid && IsWindowResponsiveFast(prevFg)) {
                const bool attached = (AttachThreadInput(curTid, fgTid, TRUE) != FALSE);
                SetForegroundWindow(menuHwnd);
                SetFocus(menuHwnd);
                if (attached) {
                    AttachThreadInput(curTid, fgTid, FALSE);
                }
            }
#endif
        }
        cmd = static_cast<UINT>(TrackPopupMenuEx(
            hMenu, tpmFlags, screenAnchor.x, screenAnchor.y, menuHwnd, nullptr));
        PostMessageW(menuHwnd, WM_NULL, 0, 0);
        shouldRestoreFg = restorePrevForegroundOnNonPref &&
                          prevFg && IsWindow(prevFg) &&
                          (cmd == 0 || !isPrefCmdFn || !isPrefCmdFn(cmd));
        // Restore previous foreground while menuHwnd still holds foreground permission,
        // before DestroyWindow relinquishes foreground to an arbitrary z-order window.
        if (shouldRestoreFg && !IsHungAppWindow(prevFg)) {
            DWORD fgTid = GetWindowThreadProcessId(prevFg, nullptr);
            if (fgTid == GetCurrentThreadId() || IsWindowResponsiveFast(prevFg)) {
                SetForegroundWindow(prevFg);
            }
        }
        DestroyWindow(menuHwnd);
    }
    DestroyMenu(hMenu);

    if (shouldRestoreFg && IsWindow(prevFg) && GetForegroundWindow() != prevFg && !IsHungAppWindow(prevFg)) {
        DWORD fgTid = GetWindowThreadProcessId(prevFg, nullptr);
        if (fgTid == GetCurrentThreadId() || IsWindowResponsiveFast(prevFg)) {
            SetForegroundWindow(prevFg);
        }
    }
    return cmd;
}

inline bool IsCurrentProcessAppContainer() {
    static const bool s_isAppContainer = []() -> bool {
        HANDLE hToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken) || !hToken) {
            return false;
        }
        DWORD isAc = 0;
        DWORD retLen = 0;
        BOOL ok = GetTokenInformation(hToken, TokenIsAppContainer, &isAc, sizeof(isAc), &retLen);
        CloseHandle(hToken);
        return ok && isAc != 0;
    }();
    return s_isAppContainer;
}

inline DWORD GetCurrentProcessIntegrityRid() {
    static const DWORD s_rid = []() -> DWORD {
        HANDLE hToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken) || !hToken) {
            return 0;
        }
        DWORD needed = 0;
        GetTokenInformation(hToken, TokenIntegrityLevel, nullptr, 0, &needed);
        DWORD rid = 0;
        if (needed > 0) {
            std::vector<BYTE> buf(needed);
            if (GetTokenInformation(hToken, TokenIntegrityLevel, buf.data(), needed, &needed)) {
                auto* tml = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buf.data());
                if (tml && tml->Label.Sid && IsValidSid(tml->Label.Sid)) {
                    PUCHAR subCount = GetSidSubAuthorityCount(tml->Label.Sid);
                    if (subCount && *subCount > 0) {
                        PDWORD subAuth = GetSidSubAuthority(tml->Label.Sid, static_cast<DWORD>(*subCount - 1));
                        if (subAuth) {
                            rid = *subAuth;
                        }
                    }
                }
            }
        }
        CloseHandle(hToken);
        return rid;
    }();
    return s_rid;
}

inline bool IsCurrentProcessExactMediumIntegrity() {
    if (IsCurrentProcessAppContainer()) {
        return false;
    }
    const DWORD rid = GetCurrentProcessIntegrityRid();
    return rid >= SECURITY_MANDATORY_MEDIUM_RID && rid < SECURITY_MANDATORY_HIGH_RID;
}

inline bool IsCurrentProcessHighOrAboveIntegrity() {
    const DWORD rid = GetCurrentProcessIntegrityRid();
    return rid >= SECURITY_MANDATORY_HIGH_RID;
}

constexpr DWORD kZbidDesktop = 1;
constexpr DWORD kZbidImmersiveRestricted = 15;

inline bool IsPopupRestrictedOrSelfCloaked(HWND popupHwnd, HWND rawHostOwnerHwnd = nullptr) {
    if (!popupHwnd || !IsWindow(popupHwnd)) {
        return false;
    }
    const DWORD band = GetWindowBandSafe(popupHwnd);
    if (band == kZbidImmersiveRestricted) {
        return true;
    }
    if (IsCurrentProcessAppContainer() && IsWindowVisible(popupHwnd)) {
        const DWORD popupCloaked = GetWindowCloakedStateSafe(popupHwnd);
        if (popupCloaked != 0) {
            HWND hostRoot = (rawHostOwnerHwnd && IsWindow(rawHostOwnerHwnd))
                ? GetAncestor(rawHostOwnerHwnd, GA_ROOT)
                : GetForegroundWindow();
            if (!hostRoot || !IsWindow(hostRoot)) {
                hostRoot = GetForegroundWindow();
            }
            if (hostRoot && IsWindow(hostRoot) && GetWindowCloakedStateSafe(hostRoot) == 0) {
                return true;
            }
        }
    }
    return false;
}

// Unified Direct2D DC-to-DIBSection software presenter for all 6 TSF popups.
// Avoids DXGI HWND swapchains (which dxgi.dll rejects inside packaged UWP AppContainers such as
// SearchHost.exe) while preserving 100% of Direct2D/DirectWrite rendering quality, Per-Monitor DPI,
// DWM rounded borders, and SetLayeredWindowAttributes(LWA_ALPHA) support.
class PopupD2DPresenter {
public:
    PopupD2DPresenter() = default;
    ~PopupD2DPresenter() {
        discard();
    }

    PopupD2DPresenter(const PopupD2DPresenter&) = delete;
    PopupD2DPresenter& operator=(const PopupD2DPresenter&) = delete;

    bool ensureTarget(ID2D1Factory* factory) {
        if (m_dcTarget) {
            return true;
        }
        if (!factory) {
            return false;
        }
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f,
            96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT);
        HRESULT hr = factory->CreateDCRenderTarget(&props, &m_dcTarget);
        if (FAILED(hr) || !m_dcTarget) {
            m_dcTarget = nullptr;
            const D2D1_RENDER_TARGET_PROPERTIES swProps = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f,
                96.0f,
                D2D1_RENDER_TARGET_USAGE_NONE,
                D2D1_FEATURE_LEVEL_DEFAULT);
            hr = factory->CreateDCRenderTarget(&swProps, &m_dcTarget);
        }
        if (FAILED(hr) || !m_dcTarget) {
            m_dcTarget = nullptr;
            return false;
        }
        m_dcTarget->SetDpi(96.0f, 96.0f);
        return true;
    }

    void discard() {
        if (m_dcTarget) {
            m_dcTarget->Release();
            m_dcTarget = nullptr;
        }
        releaseSurface();
    }

    ID2D1RenderTarget* target() const { return m_dcTarget; }
    bool hasTarget() const { return m_dcTarget != nullptr; }

    bool getDpi(float& dpiX, float& dpiY) const {
        if (!m_dcTarget) {
            return false;
        }
        m_dcTarget->GetDpi(&dpiX, &dpiY);
        return true;
    }

    template <typename DrawFn>
    bool present(HWND hwnd, HDC paintDc, ID2D1Factory* factory, bool& deviceLostFlag, DrawFn&& drawFn) {
        if (!hwnd || !factory) {
            return false;
        }
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        const int w = (std::max)(1L, rc.right - rc.left);
        const int h = (std::max)(1L, rc.bottom - rc.top);

        HDC dstDc = paintDc;
        bool releaseDstDc = false;
        if (!dstDc) {
            dstDc = GetDC(hwnd);
            releaseDstDc = (dstDc != nullptr);
        }
        if (!dstDc) {
            return false;
        }

        bool presented = false;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!ensureTarget(factory) || !ensureSurface(dstDc, w, h)) {
                break;
            }
            RECT subRect = {0, 0, w, h};
            HRESULT hrBind = m_dcTarget->BindDC(m_memDc, &subRect);
            if (FAILED(hrBind)) {
                discard();
                continue;
            }
            m_dcTarget->SetDpi(96.0f, 96.0f);
            deviceLostFlag = false;
            drawFn(static_cast<ID2D1RenderTarget*>(m_dcTarget),
                   static_cast<float>(w),
                   static_cast<float>(h));
            if (deviceLostFlag) {
                deviceLostFlag = false;
                discard();
                continue;
            }
            BitBlt(dstDc, 0, 0, w, h, m_memDc, 0, 0, SRCCOPY);
            presented = true;
            break;
        }

        if (releaseDstDc) {
            ReleaseDC(hwnd, dstDc);
        }
        return presented;
    }

private:
    bool ensureSurface(HDC refDc, int width, int height) {
        width = (std::max)(1, width);
        height = (std::max)(1, height);
        if (m_memDc && m_dib && m_dibW == width && m_dibH == height) {
            return true;
        }
        releaseSurface();
        m_memDc = CreateCompatibleDC(refDc);
        if (!m_memDc) {
            return false;
        }
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height; // top-down 32-bpp BGRA DIB
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        m_dib = CreateDIBSection(m_memDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!m_dib) {
            DeleteDC(m_memDc);
            m_memDc = nullptr;
            return false;
        }
        m_oldBmp = SelectObject(m_memDc, m_dib);
        m_dibW = width;
        m_dibH = height;
        return true;
    }

    void releaseSurface() {
        if (m_memDc) {
            if (m_oldBmp) {
                SelectObject(m_memDc, m_oldBmp);
                m_oldBmp = nullptr;
            }
            DeleteDC(m_memDc);
            m_memDc = nullptr;
        }
        if (m_dib) {
            DeleteObject(m_dib);
            m_dib = nullptr;
        }
        m_dibW = 0;
        m_dibH = 0;
    }

    ID2D1DCRenderTarget* m_dcTarget = nullptr;
    HDC m_memDc = nullptr;
    HBITMAP m_dib = nullptr;
    HGDIOBJ m_oldBmp = nullptr;
    int m_dibW = 0;
    int m_dibH = 0;
};

constexpr const wchar_t* kPreferencesWindowPropTag = L"KeyKeyWin.Preferences.WindowTag";
constexpr ULONG_PTR kPreferencesIpcMagic = 0x4B4B5052;
constexpr ULONGLONG kPreferencesLaunchDebounceMs = 3500;

inline std::string MapPreferencesArgsToIpcCommand(const std::wstring& arguments) {
    if (arguments.empty()) {
        return "OPEN:GENERAL";
    }
    if (_wcsicmp(arguments.c_str(), L"/phrases") == 0) {
        return "OPEN:PHRASES";
    }
    if (_wcsicmp(arguments.c_str(), L"/generic") == 0) {
        return "OPEN:GENERIC";
    }
    if (_wcsicmp(arguments.c_str(), L"/snippets") == 0) {
        return "OPEN:SNIPPETS";
    }
    if (_wcsicmp(arguments.c_str(), L"/update") == 0) {
        return "OPEN:UPDATE";
    }
    return std::string();
}

inline bool TryActivateExistingKeyKeyPreferences(const std::string& ipcCommand) {
    if (ipcCommand.empty()) {
        return false;
    }
    DWORD selfSessionId = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &selfSessionId)) {
        return false;
    }
    struct EnumCtx {
        DWORD selfSessionId;
        HWND found;
        DWORD foundPid;
    };
    EnumCtx ctx = { selfSessionId, nullptr, 0 };
    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            if (GetPropW(hwnd, kPreferencesWindowPropTag) != reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(1))) {
                return TRUE;
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == 0) {
                return TRUE;
            }
            DWORD targetSessionId = 0;
            auto* c = reinterpret_cast<EnumCtx*>(lParam);
            if (!ProcessIdToSessionId(pid, &targetSessionId) || targetSessionId != c->selfSessionId) {
                return TRUE;
            }
            c->found = hwnd;
            c->foundPid = pid;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    if (!ctx.found) {
        return false;
    }

    AllowSetForegroundWindow(ctx.foundPid);
    COPYDATASTRUCT cds = {};
    cds.dwData = kPreferencesIpcMagic;
    cds.cbData = static_cast<DWORD>(ipcCommand.size());
    cds.lpData = const_cast<char*>(ipcCommand.data());
    DWORD_PTR ack = 0;
    LRESULT sent = SendMessageTimeoutW(
        ctx.found,
        WM_COPYDATA,
        0,
        reinterpret_cast<LPARAM>(&cds),
        SMTO_ABORTIFHUNG,
        1000,
        &ack);
    if (sent == 0 || ack == 0) {
        return false;
    }
    if (IsIconic(ctx.found)) {
        ShowWindow(ctx.found, SW_RESTORE);
    }
    SetForegroundWindow(ctx.found);
    return true;
}

// Trivial POD debounce state + SRWLOCK_INIT: zero leaked HANDLEs and zero
// C++ heap destructors during COM DLL unload (DLL_PROCESS_DETACH).
struct PendingPrefLaunchState {
    SRWLOCK lock;
    DWORD pid;
    FILETIME creationTime;
    ULONGLONG tickMs;
    wchar_t args[64];
};

inline PendingPrefLaunchState& GetPendingPrefLaunchState() {
    static PendingPrefLaunchState s_state = { SRWLOCK_INIT, 0, { 0, 0 }, 0, {} };
    return s_state;
}

inline void ResetPendingPreferencesLaunchForTest() {
    PendingPrefLaunchState& st = GetPendingPrefLaunchState();
    AcquireSRWLockExclusive(&st.lock);
    st.pid = 0;
    st.creationTime.dwLowDateTime = 0;
    st.creationTime.dwHighDateTime = 0;
    st.tickMs = 0;
    st.args[0] = L'\0';
    ReleaseSRWLockExclusive(&st.lock);
}

inline void RecordPendingPreferencesLaunch(DWORD pid,
                                           FILETIME creationTime,
                                           ULONGLONG tickMs,
                                           const std::wstring& arguments) {
    if (pid == 0 || arguments.size() >= 64) {
        return;
    }
    PendingPrefLaunchState& st = GetPendingPrefLaunchState();
    AcquireSRWLockExclusive(&st.lock);
    st.pid = pid;
    st.creationTime = creationTime;
    st.tickMs = tickMs;
    std::wmemcpy(st.args, arguments.c_str(), arguments.size() + 1);
    ReleaseSRWLockExclusive(&st.lock);
}

inline bool ShouldDebouncePendingPreferencesLaunch(const std::wstring& arguments,
                                                   ULONGLONG nowMs,
                                                   DWORD* outAlivePid = nullptr) {
    if (outAlivePid) {
        *outAlivePid = 0;
    }
    if (arguments.size() >= 64) {
        return false;
    }
    PendingPrefLaunchState& st = GetPendingPrefLaunchState();
    DWORD candidatePid = 0;
    FILETIME candidateCreateFt = {};
    AcquireSRWLockExclusive(&st.lock);
    if (st.pid != 0 &&
        nowMs >= st.tickMs &&
        (nowMs - st.tickMs) < kPreferencesLaunchDebounceMs &&
        _wcsicmp(st.args, arguments.c_str()) == 0) {
        candidatePid = st.pid;
        candidateCreateFt = st.creationTime;
    }
    ReleaseSRWLockExclusive(&st.lock);
    if (candidatePid == 0) {
        return false;
    }

    HANDLE hProc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, candidatePid);
    bool stillStarting = false;
    if (hProc) {
        FILETIME cFt = {}, eFt = {}, kFt = {}, uFt = {};
        if (GetProcessTimes(hProc, &cFt, &eFt, &kFt, &uFt) &&
            cFt.dwLowDateTime == candidateCreateFt.dwLowDateTime &&
            cFt.dwHighDateTime == candidateCreateFt.dwHighDateTime &&
            WaitForSingleObject(hProc, 0) == WAIT_TIMEOUT) {
            stillStarting = true;
        }
        CloseHandle(hProc);
    }
    if (stillStarting) {
        if (outAlivePid) {
            *outAlivePid = candidatePid;
        }
        return true;
    }
    AcquireSRWLockExclusive(&st.lock);
    if (st.pid == candidatePid &&
        st.creationTime.dwLowDateTime == candidateCreateFt.dwLowDateTime &&
        st.creationTime.dwHighDateTime == candidateCreateFt.dwHighDateTime) {
        st.pid = 0;
    }
    ReleaseSRWLockExclusive(&st.lock);
    return false;
}

inline bool LaunchOrActivateKeyKeyPreferences(const std::wstring& exePath,
                                              const std::wstring& arguments,
                                              const std::wstring& workDir,
                                              DWORD* outLastError = nullptr) {
    if (outLastError) {
        *outLastError = ERROR_SUCCESS;
    }
    const std::string ipcCmd = MapPreferencesArgsToIpcCommand(arguments);
    if (!ipcCmd.empty() && TryActivateExistingKeyKeyPreferences(ipcCmd)) {
        return true;
    }

    DWORD alivePid = 0;
    if (ShouldDebouncePendingPreferencesLaunch(arguments, GetTickCount64(), &alivePid)) {
        if (alivePid != 0) {
            AllowSetForegroundWindow(alivePid);
        }
        return true;
    }

    std::wstring cmdLine = L"\"" + exePath + L"\"";
    if (!arguments.empty()) {
        cmdLine.push_back(L' ');
        cmdLine += arguments;
    }
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_FORCEONFEEDBACK | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;
    PROCESS_INFORMATION pi = {};

    SetLastError(ERROR_SUCCESS);
    BOOL ok = CreateProcessW(
        exePath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);
    if (!ok) {
        if (outLastError) {
            *outLastError = GetLastError();
        }
        return false;
    }

    AllowSetForegroundWindow(pi.dwProcessId);
    FILETIME createFt = {}, exitFt = {}, kernelFt = {}, userFt = {};
    if (GetProcessTimes(pi.hProcess, &createFt, &exitFt, &kernelFt, &userFt)) {
        RecordPendingPreferencesLaunch(pi.dwProcessId, createFt, GetTickCount64(), arguments);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace KeyKeyWin
