//
// FloatingBarWindow.cpp
// Non-activating Per-Monitor DPI V2 Direct2D/DirectWrite Floating Language Bar for KeyKey on Windows 11.
//

#include "FloatingBarWindow.h"
#include "ThemeHelper.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace KeyKeyWin {

namespace {

constexpr int kDragThresholdPx = 4;

enum class BarLang { ZhHk, ZhCn, En };

BarLang ResolveBarLang(const std::string& raw) {
    if (IsEnglishUiLocaleTagInline(raw)) {
        return BarLang::En;
    }
    if (IsSimplifiedChineseUiLocaleTagInline(raw)) {
        return BarLang::ZhCn;
    }
    return BarLang::ZhHk;
}

bool RegisterFloatingBarClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (GetClassInfoExW(hInst, FloatingBarWindow::kWindowClassName, &wc)) {
        return true;
    }
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW | CS_DBLCLKS;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = FloatingBarWindow::kWindowClassName;
    return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

float MeasureTextWidth(IDWriteFactory* dwrite, IDWriteTextFormat* fmt, const std::wstring& text, float fallbackCharPx) {
    if (text.empty()) {
        return 0.0f;
    }
    if (dwrite && fmt) {
        IDWriteTextLayout* layout = nullptr;
        if (SUCCEEDED(dwrite->CreateTextLayout(
                text.c_str(), static_cast<UINT32>(text.size()), fmt, 2000.0f, 100.0f, &layout)) && layout) {
            DWRITE_TEXT_METRICS m = {};
            float w = 0.0f;
            if (SUCCEEDED(layout->GetMetrics(&m))) {
                w = m.widthIncludingTrailingWhitespace;
            }
            layout->Release();
            if (w > 0.0f) {
                return w;
            }
        }
    }
    float total = 0.0f;
    for (wchar_t ch : text) {
        total += (ch < 0x80) ? (fallbackCharPx * 0.58f) : fallbackCharPx;
    }
    return total;
}

RECT QueryActiveMonitorWorkArea(POINT preferredPt, bool hasPreferredPt) {
    HMONITOR mon = nullptr;
    if (hasPreferredPt) {
        mon = MonitorFromPoint(preferredPt, MONITOR_DEFAULTTONEAREST);
    } else {
        HWND fg = GetForegroundWindow();
        if (fg) {
            mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        }
        if (!mon) {
            mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        }
    }
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi) &&
        mi.rcWork.right > mi.rcWork.left && mi.rcWork.bottom > mi.rcWork.top) {
        return mi.rcWork;
    }
    return RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

struct DeferredForegroundHookState {
    HWINEVENTHOOK hook = nullptr;
    std::vector<FloatingBarWindow*> waiters;
};

DeferredForegroundHookState& GetThreadDeferredForegroundHookState() {
    thread_local DeferredForegroundHookState state;
    return state;
}

D2D1_COLOR_F BlendAlpha(const D2D1_COLOR_F& base, float alpha) {
    return D2D1::ColorF(base.r, base.g, base.b, alpha);
}

} // namespace

void CALLBACK FloatingBarWindow::OnDeferredForegroundWinEvent(
    HWINEVENTHOOK /*hWinEventHook*/,
    DWORD event,
    HWND /*hwnd*/,
    LONG /*idObject*/,
    LONG /*idChild*/,
    DWORD /*dwEventThread*/,
    DWORD /*dwmsEventTime*/) {
    if (event != EVENT_SYSTEM_FOREGROUND) {
        return;
    }
    auto& st = GetThreadDeferredForegroundHookState();
    if (st.waiters.empty()) {
        return;
    }
    std::vector<FloatingBarWindow*> snapshot = st.waiters;
    for (FloatingBarWindow* bar : snapshot) {
        auto it = std::find(st.waiters.begin(), st.waiters.end(), bar);
        if (it != st.waiters.end() && bar != nullptr) {
            bar->onSystemForegroundEvent();
        }
    }
}

void FloatingBarWindow::setForegroundOverrideForTest(int mode) {
    m_foregroundOverrideForTest = mode;
    if (mode >= 0) {
        unregisterDeferredForegroundHook();
    }
}

void FloatingBarWindow::onSystemForegroundEvent() {
    if (!m_deferredShowPending || m_foregroundOverrideForTest >= 0 || !m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    if (isCurrentProcessForegroundEffective()) {
        show(m_state, m_savedPosX, m_savedPosY);
    }
}

void FloatingBarWindow::registerDeferredForegroundHook() {
    if (m_foregroundOverrideForTest >= 0) {
        return;
    }
    auto& st = GetThreadDeferredForegroundHookState();
    if (std::find(st.waiters.begin(), st.waiters.end(), this) == st.waiters.end()) {
        st.waiters.push_back(this);
    }
    if (!st.hook) {
        st.hook = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND,
            EVENT_SYSTEM_FOREGROUND,
            nullptr,
            &FloatingBarWindow::OnDeferredForegroundWinEvent,
            0,
            0,
            WINEVENT_OUTOFCONTEXT);
    }
}

void FloatingBarWindow::unregisterDeferredForegroundHook() {
    auto& st = GetThreadDeferredForegroundHookState();
    auto it = std::remove(st.waiters.begin(), st.waiters.end(), this);
    if (it != st.waiters.end()) {
        st.waiters.erase(it, st.waiters.end());
    }
    if (st.waiters.empty()) {
        std::vector<FloatingBarWindow*>().swap(st.waiters);
        if (st.hook) {
            UnhookWinEvent(st.hook);
            st.hook = nullptr;
        }
    }
}

FloatingBarWindow::FloatingBarWindow() = default;

FloatingBarWindow::~FloatingBarWindow() {
    destroy();
}

bool FloatingBarWindow::ensureCreated(HINSTANCE hInst, HWND ownerHwnd) {
    if (m_creatingHwnd) {
        return false;
    }
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (!NeedsPopupOwnerOrBandRebind(m_hwnd, ownerHwnd)) {
            return true;
        }
    }
    struct CreatingGuard {
        bool& flag;
        explicit CreatingGuard(bool& f) : flag(f) { flag = true; }
        ~CreatingGuard() { flag = false; }
    } creatingGuard(m_creatingHwnd);

    if (m_hwnd && IsWindow(m_hwnd)) {
        stopTimers();
        discardD2DResources();
        HWND oldHwnd = m_hwnd;
        m_hwnd = nullptr;
        SetWindowLongPtrW(oldHwnd, GWLP_USERDATA, 0);
        if (GetCapture() == oldHwnd) {
            ReleaseCapture();
        }
        DestroyWindow(oldHwnd);
        m_mouseDown = false;
        m_dragging = false;
        m_trackingMouseLeave = false;
        m_inPopupMenu = false;
        m_hoverPart = FloatingBarPart::None;
        m_pressedPart = FloatingBarPart::None;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterFloatingBarClass(effectiveInst)) {
        return false;
    }
    HWND createdHwnd = CreateOwnedTopmostPopupWindow(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kWindowClassName,
        L"KeyKey",
        WS_POPUP,
        0, 0, 260, 34,
        ownerHwnd, effectiveInst, nullptr);
    if (!createdHwnd) {
        return false;
    }
    if (m_hwnd && m_hwnd != createdHwnd && IsWindow(m_hwnd)) {
        HWND stray = m_hwnd;
        m_hwnd = nullptr;
        SetWindowLongPtrW(stray, GWLP_USERDATA, 0);
        DestroyWindow(stray);
    }
    m_hwnd = createdHwnd;
    SetWindowLongPtrW(createdHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(createdHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&FloatingBarWindow::WndProc));
    ChangeWindowMessageFilterEx(createdHwnd, kMsgHideSiblingBar, MSGFLT_ALLOW, nullptr);
    return true;
}

void FloatingBarWindow::destroy() {
    stopTimers();
    discardD2DResources();
    releaseTextFormats();
    if (m_dwriteFactory) {
        m_dwriteFactory->Release();
        m_dwriteFactory = nullptr;
    }
    if (m_d2dFactory) {
        m_d2dFactory->Release();
        m_d2dFactory = nullptr;
    }
    if (m_hwnd) {
        HWND hwnd = m_hwnd;
        m_hwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }
        DestroyWindow(hwnd);
    }
    m_mouseDown = false;
    m_dragging = false;
    m_trackingMouseLeave = false;
    m_inPopupMenu = false;
    m_deferredShowPending = false;
}

void FloatingBarWindow::setCallbacks(FloatingBarCallbacks callbacks) {
    m_callbacks = std::move(callbacks);
}

void FloatingBarWindow::setInPopupMenu(bool inMenu) {
    m_inPopupMenu = inMenu;
    applyOpacity();
}

void FloatingBarWindow::applyOpacity() {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    LONG_PTR ex = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
    if (m_state.transparentStatusBar) {
        if ((ex & WS_EX_LAYERED) == 0) {
            SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        }
        bool fullOpaque = m_trackingMouseLeave || m_dragging || m_inPopupMenu || (m_hoverPart != FloatingBarPart::None);
        SetLayeredWindowAttributes(m_hwnd, 0, fullOpaque ? 255 : 135, LWA_ALPHA);
    } else if ((ex & WS_EX_LAYERED) != 0) {
        SetLayeredWindowAttributes(m_hwnd, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }
}

bool FloatingBarWindow::isCurrentProcessForegroundEffective() const {
    if (m_foregroundOverrideForTest >= 0) {
        return m_foregroundOverrideForTest != 0;
    }
    return IsCurrentProcessInputForeground();
}

void FloatingBarWindow::stopTimers() {
    unregisterDeferredForegroundHook();
    if (m_hwnd && IsWindow(m_hwnd)) {
        KillTimer(m_hwnd, kTimerForegroundWatch);
        KillTimer(m_hwnd, kTimerDeferredShow);
    }
    m_deferredShowPending = false;
    m_deferredShowUsesShortFirstTick = false;
    m_deferredShowElapsedTicks = 0;
}

void FloatingBarWindow::ensureD2DResources() {
    if (!m_d2dFactory) {
        m_d2dFactory = AcquireSharedD2DFactory();
    }
    if (!m_dwriteFactory) {
        m_dwriteFactory = AcquireSharedDWriteFactory();
    }
    if (m_d2dFactory && m_hwnd && !m_presenter.hasTarget()) {
        m_presenter.ensureTarget(m_d2dFactory);
    }
}

void FloatingBarWindow::discardD2DResources() {
    m_presenter.discard();
}

void FloatingBarWindow::releaseTextFormats() {
    if (m_fmtGear) { m_fmtGear->Release(); m_fmtGear = nullptr; }
    if (m_fmtChevron) { m_fmtChevron->Release(); m_fmtChevron = nullptr; }
    if (m_fmtBadge) { m_fmtBadge->Release(); m_fmtBadge = nullptr; }
    if (m_fmtBtn) { m_fmtBtn->Release(); m_fmtBtn = nullptr; }
    if (m_fmtLabel) { m_fmtLabel->Release(); m_fmtLabel = nullptr; }
    m_textFormatsDpi = 0;
}

void FloatingBarWindow::ensureTextFormats(UINT dpi) {
    ensureD2DResources();
    const UINT effDpi = (dpi >= 72) ? dpi : 96;
    if (!m_dwriteFactory) {
        return;
    }
    if (m_textFormatsDpi == effDpi && m_fmtLabel && m_fmtBtn && m_fmtBadge && m_fmtChevron && m_fmtGear) {
        return;
    }
    releaseTextFormats();
    const float scale = static_cast<float>(effDpi) / 96.0f;
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.5f * scale, L"zh-HK", &m_fmtLabel);
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.5f * scale, L"zh-HK", &m_fmtBtn);
    m_dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        11.5f * scale, L"en-US", &m_fmtBadge);
    m_dwriteFactory->CreateTextFormat(
        L"Segoe UI Symbol", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        9.5f * scale, L"en-US", &m_fmtChevron);
    m_dwriteFactory->CreateTextFormat(
        L"Segoe UI Symbol", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        14.0f * scale, L"en-US", &m_fmtGear);

    if (m_fmtLabel) {
        m_fmtLabel->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        m_fmtLabel->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        m_fmtLabel->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        IDWriteInlineObject* ellipsis = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(m_fmtLabel, &ellipsis)) && ellipsis) {
            m_fmtLabel->SetTrimming(&trim, ellipsis);
            ellipsis->Release();
        }
    }
    if (m_fmtBtn) {
        m_fmtBtn->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_fmtBtn->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        m_fmtBtn->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    if (m_fmtBadge) {
        m_fmtBadge->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_fmtBadge->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (m_fmtChevron) {
        m_fmtChevron->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_fmtChevron->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (m_fmtGear) {
        m_fmtGear->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_fmtGear->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    m_textFormatsDpi = effDpi;
}

bool FloatingBarWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    return m_presenter.getDpi(dpiX, dpiY);
}

void FloatingBarWindow::dismissSiblingFloatingBars() const {
    if (!m_hwnd || IsPopupRestrictedOrSelfCloaked(m_hwnd)) {
        return;
    }
    // FindWindowExW uses kernel class-atom matching across Desktop Band 1 and higher Z-order
    // bands (such as Band 6 Search/Start flyouts) without enumerating hundreds of unrelated windows.
    const DWORD selfPid = GetCurrentProcessId();
    HWND prev = nullptr;
    for (int guard = 0; guard < 512; ++guard) {
        HWND found = FindWindowExW(nullptr, prev, kWindowClassName, nullptr);
        if (!found) {
            break;
        }
        if (found != m_hwnd && IsWindowVisible(found)) {
            PostMessageW(found, kMsgHideSiblingBar,
                         static_cast<WPARAM>(selfPid),
                         reinterpret_cast<LPARAM>(m_hwnd));
        }
        prev = found;
    }
}

POINT FloatingBarWindow::resolveClampedPosition(
    int widthPx, int heightPx, UINT dpi, int savedPosX, int savedPosY) const {
    const bool hasSaved = !(savedPosX == -1 && savedPosY == -1);
    const int margin = ScaleByDpi(16, dpi);
    if (hasSaved) {
        // Probe monitor by bar center point (not top-left) so dragging across a multi-monitor seam
        // transitions smoothly once half the bar crosses instead of snapping back by widthPx at 1px overlap.
        POINT centerPt{savedPosX + widthPx / 2, savedPosY + heightPx / 2};
        RECT work = QueryActiveMonitorWorkArea(centerPt, true);
        int maxX = (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - widthPx);
        int maxY = (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - heightPx);
        int x = (std::clamp)(savedPosX, static_cast<int>(work.left), maxX);
        int y = (std::clamp)(savedPosY, static_cast<int>(work.top), maxY);
        if (m_state.miniMode && (maxX - x) <= ScaleByDpi(48, dpi)) {
            x = maxX;
        }
        return POINT{x, y};
    }
    RECT work = QueryActiveMonitorWorkArea(POINT{0, 0}, false);
    int x = m_state.miniMode
        ? (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - widthPx)
        : (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - widthPx - margin);
    int y = (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - heightPx - margin);
    return POINT{x, y};
}

void FloatingBarWindow::computeLayoutForDpi(UINT dpi, int& outWidth, int& outHeight) {
    m_segments.clear();
    m_dividerX = -1;
    m_layoutDpi = (dpi >= 72) ? dpi : 96;
    ensureD2DResources();

    const float scale = static_cast<float>(m_layoutDpi) / 96.0f;
    const BarLang lang = ResolveBarLang(m_state.uiLanguage);

    const int padX = ScaleByDpi(6, m_layoutDpi);
    const int padY = ScaleByDpi(4, m_layoutDpi);
    const int gap = ScaleByDpi(2, m_layoutDpi);
    const int btnH = ScaleByDpi(m_state.miniMode ? 24 : 26, m_layoutDpi);
    const int totalH = btnH + padY * 2;

    const float labelDip = 12.5f * scale;
    const float btnDip = 12.5f * scale;
    ensureTextFormats(m_layoutDpi);
    IDWriteTextFormat* labelFmt = m_fmtLabel;
    IDWriteTextFormat* btnFmt = m_fmtBtn;

    int curX = padX;
    auto pushSegment = [&](FloatingBarPart part, const std::wstring& label, int widthPx,
                           bool activeHighlight, bool disabled, bool chevron) {
        SegmentLayout seg;
        seg.part = part;
        seg.rect = RECT{curX, padY, curX + widthPx, padY + btnH};
        seg.label = label;
        seg.activeHighlight = activeHighlight;
        seg.disabled = disabled;
        seg.hasDropdownChevron = chevron;
        m_segments.push_back(std::move(seg));
        curX += widthPx + gap;
    };

    // 1. Left brand grip pill: `[ ⋮ K ]` (drag to move; double-click toggles Mini Mode)
    const int gripW = ScaleByDpi(32, m_layoutDpi);
    pushSegment(FloatingBarPart::Grip, L"K", gripW, false, false, false);

    if (m_state.miniMode) {
        // Mini Mode: `[ ⋮ K ] [ <Badge> ] [ 半/全 ] [ ⚙ ]`
        std::wstring badge = m_state.badgeGlyph.empty()
            ? (m_state.isAlphanumeric ? L"\u82F1" : L"\u7CB5")
            : m_state.badgeGlyph;
        float badgeTextW = MeasureTextWidth(m_dwriteFactory, btnFmt, badge, btnDip);
        int badgeW = (std::max)(ScaleByDpi(28, m_layoutDpi),
                                static_cast<int>(std::ceil(badgeTextW)) + ScaleByDpi(12, m_layoutDpi));
        pushSegment(FloatingBarPart::ChiEng, badge, badgeW, !m_state.isAlphanumeric, false, false);

        std::wstring widthLabel = m_state.isFullWidth
            ? (lang == BarLang::En ? L"F" : L"\u5168")
            : (lang == BarLang::En ? L"H" : L"\u534A");
        float widthTextW = MeasureTextWidth(m_dwriteFactory, btnFmt, widthLabel, btnDip);
        int widthW = (std::max)(ScaleByDpi(26, m_layoutDpi),
                                static_cast<int>(std::ceil(widthTextW)) + ScaleByDpi(10, m_layoutDpi));
        pushSegment(FloatingBarPart::Width, widthLabel, widthW, m_state.isFullWidth, false, false);

        int gearW = ScaleByDpi(26, m_layoutDpi);
        pushSegment(FloatingBarPart::Settings, L"\u2699", gearW, false, false, false);
    } else {
        // 2. Active Input Method switcher button: `[ <IM Name> ▾ ]`
        std::wstring imLabel = m_state.imDisplayName.empty() ? L"KeyKey" : m_state.imDisplayName;
        float imTextW = MeasureTextWidth(m_dwriteFactory, labelFmt, imLabel, labelDip);
        int chevronSpace = ScaleByDpi(14, m_layoutDpi);
        int imPad = ScaleByDpi(14, m_layoutDpi);
        int minImW = ScaleByDpi(68, m_layoutDpi);
        int maxImW = ScaleByDpi(164, m_layoutDpi);
        int imW = (std::clamp)(static_cast<int>(std::ceil(imTextW)) + imPad + chevronSpace, minImW, maxImW);
        pushSegment(FloatingBarPart::InputMethod, imLabel, imW, false, false, true);

        // Subtle vertical divider separating IM selector from quick-toggle buttons
        m_dividerX = curX + ScaleByDpi(2, m_layoutDpi);
        curX += ScaleByDpi(7, m_layoutDpi);

        auto measureBtn = [&](const std::wstring& txt, int minDipW) -> int {
            float tw = MeasureTextWidth(m_dwriteFactory, btnFmt, txt, btnDip);
            return (std::max)(ScaleByDpi(minDipW, m_layoutDpi),
                              static_cast<int>(std::ceil(tw)) + ScaleByDpi(12, m_layoutDpi));
        };

        // 3. Chi/Eng toggle (`中` / `英`, or `中` / `EN` in English UI; hidden when Caps Lock owns mode toggle)
        if (!m_state.hideChiEngButton) {
            std::wstring chiEngLabel = m_state.isAlphanumeric
                ? (lang == BarLang::En ? L"EN" : L"\u82F1")
                : L"\u4E2D";
            pushSegment(FloatingBarPart::ChiEng, chiEngLabel, measureBtn(chiEngLabel, 28),
                        !m_state.isAlphanumeric, false, false);
        }

        // 4. Half/Full width toggle (`半` / `全`, or `Half` / `Full` in English UI — placed before Trad/Simp to match KeyKeyMac & classic KeyKey)
        std::wstring widthLabel = m_state.isFullWidth
            ? (lang == BarLang::En ? L"Full" : L"\u5168")
            : (lang == BarLang::En ? L"Half" : L"\u534A");
        pushSegment(FloatingBarPart::Width, widthLabel, measureBtn(widthLabel, 28),
                    m_state.isFullWidth, false, false);

        // 5. Trad/Simp toggle (`繁` / `簡` / `简`, or `TC` / `SC`)
        std::wstring tsLabel;
        if (lang == BarLang::En) {
            tsLabel = m_state.isSimplified ? L"SC" : L"TC";
        } else if (lang == BarLang::ZhCn) {
            tsLabel = m_state.isSimplified ? L"\u7B80" : L"\u7E41";
        } else {
            tsLabel = m_state.isSimplified ? L"\u7C21" : L"\u7E41";
        }
        pushSegment(FloatingBarPart::TradSimp, tsLabel, measureBtn(tsLabel, 28),
                    m_state.isSimplified, false, false);

        // 6. Symbols & Canned Messages (`☺` Direct2D vector smiley, matching KeyKeyMac)
        pushSegment(FloatingBarPart::Symbols, L"\u263A", ScaleByDpi(28, m_layoutDpi),
                    m_state.symbolWindowOpen, !m_state.symbolAvailable, false);

        // 7. On-Screen Punctuation Keyboard (`⌨` Direct2D vector keyboard icon, matching KeyKeyMac)
        pushSegment(FloatingBarPart::PunctKeyboard, L"\u2328", ScaleByDpi(28, m_layoutDpi),
                    m_state.punctKeyboardOpen, !m_state.punctKeyboardAvailable, false);

        // 8. Settings / Preferences menu (`⚙`)
        pushSegment(FloatingBarPart::Settings, L"\u2699", ScaleByDpi(28, m_layoutDpi),
                    false, false, false);
    }

    outWidth = curX - gap + padX;
    outHeight = totalH;
}

void FloatingBarWindow::show(const FloatingBarState& state, int savedPosX, int savedPosY) {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    unregisterDeferredForegroundHook();
    KillTimer(m_hwnd, kTimerDeferredShow);
    m_deferredShowPending = false;
    m_deferredShowUsesShortFirstTick = false;
    m_deferredShowElapsedTicks = 0;

    const bool hasSaved = !(savedPosX == -1 && savedPosY == -1);
    const bool savedChanged = (savedPosX != m_savedPosX || savedPosY != m_savedPosY);
    if (hasSaved && (savedChanged || !m_hasUserMovedPos)) {
        m_hasUserMovedPos = false;
    }

    m_state = state;
    m_savedPosX = savedPosX;
    m_savedPosY = savedPosY;

    POINT probePt = hasSaved ? POINT{savedPosX, savedPosY} : POINT{0, 0};
    UINT dpi = GetWindowDpiSafe(m_hwnd, probePt, hasSaved);

    int widthPx = 0;
    int heightPx = 0;
    computeLayoutForDpi(dpi, widthPx, heightPx);

    const bool useLocalMoved = m_hasUserMovedPos && !hasSaved;
    POINT pos = useLocalMoved
        ? resolveClampedPosition(widthPx, heightPx, dpi, m_currentX, m_currentY)
        : resolveClampedPosition(widthPx, heightPx, dpi, savedPosX, savedPosY);

    // Recompute if resolved monitor has a different DPI than our initial probe.
    UINT targetDpi = GetWindowDpiSafe(m_hwnd, pos, true);
    if (targetDpi != dpi) {
        dpi = targetDpi;
        computeLayoutForDpi(dpi, widthPx, heightPx);
        pos = useLocalMoved
            ? resolveClampedPosition(widthPx, heightPx, dpi, m_currentX, m_currentY)
            : resolveClampedPosition(widthPx, heightPx, dpi, savedPosX, savedPosY);
    }

    m_currentX = pos.x;
    m_currentY = pos.y;

    UiPalette pal = ResolveUiPalette(m_state.themeMode);
    m_hasNativeDwmBorder = ApplyWin11WindowChrome(m_hwnd, pal.isDark, &pal.border);

    // Purge any stale kMsgHideSiblingBar posted before this newer show() call so a rapid
    // back-and-forth focus bounce never hides the newly active FloatingBarWindow.
    MSG staleMsg = {};
    while (PeekMessageW(&staleMsg, m_hwnd, kMsgHideSiblingBar, kMsgHideSiblingBar, PM_REMOVE)) {
    }
    dismissSiblingFloatingBars();

    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, widthPx, heightPx,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    applyOpacity();
    if (!m_managedByUiHost) {
        SetTimer(m_hwnd, kTimerForegroundWatch, 250, nullptr);
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void FloatingBarWindow::scheduleShowWhenForeground(const FloatingBarState& state, int savedPosX, int savedPosY) {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    m_state = state;
    m_savedPosX = savedPosX;
    m_savedPosY = savedPosY;

    if (isCurrentProcessForegroundEffective()) {
        show(state, savedPosX, savedPosY);
        return;
    }
    scheduleDeferredShow(state, savedPosX, savedPosY, kDeferredFastIntervalMs);
}

void FloatingBarWindow::scheduleDeferredShow(const FloatingBarState& state,
                                             int savedPosX,
                                             int savedPosY,
                                             UINT initialDelayMs) {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    m_state = state;
    m_savedPosX = savedPosX;
    m_savedPosY = savedPosY;
    // During Win+Space, taskbar IME flyout switching, or initial ActivateEx handoff, arm a
    // transient thread-local EVENT_SYSTEM_FOREGROUND WinEvent hook for instant reveal plus a
    // two-phase WM_TIMER fallback (Phase 1: 25ms x 200 = 5.0s; Phase 2: 500ms x 110 = 55.0s).
    m_deferredShowPending = true;
    m_deferredShowElapsedTicks = 0;
    const UINT delay = (initialDelayMs > 0) ? initialDelayMs : kDeferredFastIntervalMs;
    m_deferredShowUsesShortFirstTick = (delay != kDeferredFastIntervalMs);
    registerDeferredForegroundHook();
    SetTimer(m_hwnd, kTimerDeferredShow, delay, nullptr);
}

void FloatingBarWindow::updateState(const FloatingBarState& state, int savedPosX, int savedPosY) {
    const bool hasSaved = !(savedPosX == -1 && savedPosY == -1);
    const bool posChanged = hasSaved && (savedPosX != m_savedPosX || savedPosY != m_savedPosY);
    const bool wasMini = m_state.miniMode;
    const bool sizeMayChange = (wasMini != state.miniMode) ||
                               (m_state.imDisplayName != state.imDisplayName) ||
                               (m_state.uiLanguage != state.uiLanguage) ||
                               (m_state.isAlphanumeric != state.isAlphanumeric) ||
                               (m_state.isFullWidth != state.isFullWidth) ||
                               (m_state.isSimplified != state.isSimplified) ||
                               (m_state.hideChiEngButton != state.hideChiEngButton) ||
                               posChanged;
    m_state = state;
    m_savedPosX = savedPosX;
    m_savedPosY = savedPosY;
    if (posChanged) {
        m_hasUserMovedPos = false;
    }

    if (!isVisible()) {
        return;
    }
    if (sizeMayChange) {
        RECT oldRc = {};
        int oldWidth = 0;
        if (m_hwnd && GetWindowRect(m_hwnd, &oldRc)) {
            oldWidth = oldRc.right - oldRc.left;
        }
        const bool useExplicitAnchor = hasSaved || m_hasUserMovedPos;
        int anchorX = useExplicitAnchor ? (posChanged ? savedPosX : m_currentX) : -1;
        int anchorY = useExplicitAnchor ? (posChanged ? savedPosY : m_currentY) : -1;
        POINT dpiProbe = useExplicitAnchor ? POINT{anchorX, anchorY} : POINT{m_currentX, m_currentY};
        UINT dpi = GetWindowDpiSafe(m_hwnd, dpiProbe, true);
        int widthPx = 0;
        int heightPx = 0;
        computeLayoutForDpi(dpi, widthPx, heightPx);
        POINT pos = resolveClampedPosition(widthPx, heightPx, dpi, anchorX, anchorY);
        if (!wasMini && m_state.miniMode && useExplicitAnchor && oldWidth > 0) {
            RECT work = QueryActiveMonitorWorkArea(POINT{anchorX, anchorY}, true);
            if ((static_cast<int>(work.right) - (anchorX + oldWidth)) <= ScaleByDpi(48, dpi)) {
                pos.x = (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - widthPx);
            }
        }
        m_currentX = pos.x;
        m_currentY = pos.y;
        UiPalette pal = ResolveUiPalette(m_state.themeMode);
        m_hasNativeDwmBorder = ApplyWin11WindowChrome(m_hwnd, pal.isDark, &pal.border);
        SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, widthPx, heightPx, SWP_NOACTIVATE);
    } else {
        for (auto& seg : m_segments) {
            if (seg.part == FloatingBarPart::Symbols) {
                seg.activeHighlight = m_state.symbolWindowOpen;
                seg.disabled = !m_state.symbolAvailable;
            } else if (seg.part == FloatingBarPart::PunctKeyboard) {
                seg.activeHighlight = m_state.punctKeyboardOpen;
                seg.disabled = !m_state.punctKeyboardAvailable;
            }
        }
        UiPalette pal = ResolveUiPalette(m_state.themeMode);
        m_hasNativeDwmBorder = ApplyWin11WindowChrome(m_hwnd, pal.isDark, &pal.border);
    }
    applyOpacity();
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void FloatingBarWindow::hide() {
    stopTimers();
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (GetCapture() == m_hwnd) {
            ReleaseCapture();
        }
        ShowWindow(m_hwnd, SW_HIDE);
    }
    m_mouseDown = false;
    m_dragging = false;
    m_trackingMouseLeave = false;
    m_hoverPart = FloatingBarPart::None;
    m_pressedPart = FloatingBarPart::None;
}

bool FloatingBarWindow::isVisible() const {
    return m_hwnd && IsWindow(m_hwnd) && IsWindowVisible(m_hwnd);
}

FloatingBarPart FloatingBarWindow::hitTest(int clientX, int clientY) const {
    POINT pt = {clientX, clientY};
    for (const auto& seg : m_segments) {
        if (PtInRect(&seg.rect, pt)) {
            return seg.part;
        }
    }
    return FloatingBarPart::None;
}

RECT FloatingBarWindow::partRect(FloatingBarPart part) const {
    for (const auto& seg : m_segments) {
        if (seg.part == part) {
            return seg.rect;
        }
    }
    return RECT{};
}

bool FloatingBarWindow::computeMenuAnchor(FloatingBarPart part, POINT& outPt, bool& outOpenAbove) const {
    RECT barRect = {};
    if (m_hwnd && IsWindow(m_hwnd)) {
        GetWindowRect(m_hwnd, &barRect);
    } else {
        barRect = RECT{m_currentX, m_currentY, m_currentX + 260, m_currentY + 34};
    }
    RECT segRc = partRect(part);
    RECT work = QueryActiveMonitorWorkArea(POINT{barRect.left, barRect.top}, true);
    int midY = (work.top + work.bottom) / 2;
    outOpenAbove = (barRect.top > midY);
    outPt.x = barRect.left + segRc.left;
    outPt.y = outOpenAbove ? (barRect.top - ScaleByDpi(4, m_layoutDpi))
                           : (barRect.bottom + ScaleByDpi(4, m_layoutDpi));
    return true;
}

void FloatingBarWindow::activatePart(FloatingBarPart part) {
    switch (part) {
        case FloatingBarPart::InputMethod:
            if (m_callbacks.onInputMethodClick) {
                POINT pt = {};
                bool above = true;
                computeMenuAnchor(part, pt, above);
                m_callbacks.onInputMethodClick(pt, above);
            }
            break;
        case FloatingBarPart::ChiEng:
            if (m_callbacks.onChiEngClick) {
                m_callbacks.onChiEngClick();
            }
            break;
        case FloatingBarPart::Width:
            if (m_callbacks.onWidthClick) {
                m_callbacks.onWidthClick();
            }
            break;
        case FloatingBarPart::TradSimp:
            if (m_callbacks.onTradSimpClick) {
                m_callbacks.onTradSimpClick();
            }
            break;
        case FloatingBarPart::Symbols:
            if (m_state.symbolAvailable && m_callbacks.onSymbolsClick) {
                RECT barRect = {};
                if (m_hwnd && IsWindow(m_hwnd)) {
                    GetWindowRect(m_hwnd, &barRect);
                }
                m_callbacks.onSymbolsClick(barRect);
            }
            break;
        case FloatingBarPart::PunctKeyboard:
            if (m_state.punctKeyboardAvailable && m_callbacks.onPunctKeyboardClick) {
                m_callbacks.onPunctKeyboardClick();
            }
            break;
        case FloatingBarPart::Settings:
            if (m_callbacks.onSettingsClick) {
                POINT pt = {};
                bool above = true;
                computeMenuAnchor(part, pt, above);
                m_callbacks.onSettingsClick(pt, above);
            }
            break;
        default:
            break;
    }
}

void FloatingBarWindow::simulateClickPart(FloatingBarPart part) {
    activatePart(part);
}

void FloatingBarWindow::forcePaintForTest() {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return;
    }
    render();
}

void FloatingBarWindow::configureForRenderAudit(const FloatingBarState& state,
                                                UINT dpi,
                                                int& outWidthPx,
                                                int& outHeightPx,
                                                FloatingBarPart hoverPart) {
    m_state = state;
    m_hoverPart = hoverPart;
    m_pressedPart = FloatingBarPart::None;
    computeLayoutForDpi(dpi, outWidthPx, outHeightPx);
}

void FloatingBarWindow::render(HDC paintDc) {
    ensureD2DResources();
    if (!m_d2dFactory || !m_dwriteFactory || !m_hwnd) {
        return;
    }
    m_presenter.present(
        m_hwnd,
        paintDc,
        m_d2dFactory,
        m_deviceLostDuringRender,
        [&](ID2D1RenderTarget* rt, float w, float h) {
            renderToTarget(rt, w, h, m_layoutDpi, !m_hasNativeDwmBorder);
        });
}

void FloatingBarWindow::renderToTarget(ID2D1RenderTarget* rt,
                                       float w,
                                       float h,
                                       UINT dpi,
                                       bool drawFallbackBorder) {
    ensureD2DResources();
    if (!rt || !m_dwriteFactory) {
        return;
    }
    const UINT effDpi = (dpi >= 72) ? dpi : 96;
    UiPalette pal = ResolveUiPalette(m_state.themeMode);
    const float scale = static_cast<float>(effDpi) / 96.0f;

    ID2D1SolidColorBrush* bgBrush = nullptr;
    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* hoverBrush = nullptr;
    ID2D1SolidColorBrush* activeTintBrush = nullptr;
    ID2D1SolidColorBrush* accentBrush = nullptr;
    ID2D1SolidColorBrush* textPrimaryBrush = nullptr;
    ID2D1SolidColorBrush* textSecondaryBrush = nullptr;
    ID2D1SolidColorBrush* whiteBrush = nullptr;

    rt->CreateSolidColorBrush(pal.background, &bgBrush);
    rt->CreateSolidColorBrush(pal.border, &borderBrush);
    rt->CreateSolidColorBrush(pal.highlightBg, &hoverBrush);
    rt->CreateSolidColorBrush(
        BlendAlpha(pal.accent, pal.isDark ? 0.24f : 0.14f), &activeTintBrush);
    rt->CreateSolidColorBrush(pal.accent, &accentBrush);
    rt->CreateSolidColorBrush(pal.textPrimary, &textPrimaryBrush);
    rt->CreateSolidColorBrush(pal.textSecondary, &textSecondaryBrush);
    rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.99f, 1.0f, 1.0f), &whiteBrush);

    ensureTextFormats(effDpi);
    IDWriteTextFormat* labelFmt = m_fmtLabel;
    IDWriteTextFormat* btnFmt = m_fmtBtn;
    IDWriteTextFormat* badgeFmt = m_fmtBadge;
    IDWriteTextFormat* chevronFmt = m_fmtChevron;
    IDWriteTextFormat* gearFmt = m_fmtGear;

    rt->BeginDraw();
    rt->Clear(pal.background);

    if (drawFallbackBorder && borderBrush) {
        D2D1_RECT_F frame = D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f);
        rt->DrawRectangle(frame, borderBrush, 1.0f);
    }

    const float pillRadius = 5.0f * scale;

    for (const auto& seg : m_segments) {
        D2D1_RECT_F r = D2D1::RectF(
            static_cast<float>(seg.rect.left),
            static_cast<float>(seg.rect.top),
            static_cast<float>(seg.rect.right),
            static_cast<float>(seg.rect.bottom));

        if (seg.part == FloatingBarPart::Grip) {
            // Subtle 2x3 grip dots on left + KeyKey K monogram badge
            if (m_hoverPart == FloatingBarPart::Grip && hoverBrush) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(r, pillRadius, pillRadius), hoverBrush);
            }
            if (textSecondaryBrush) {
                float dotR = (std::max)(1.0f, 1.0f * scale);
                float gx0 = r.left + 3.5f * scale;
                float gx1 = r.left + 7.5f * scale;
                float midY = (r.top + r.bottom) * 0.5f;
                float dy = 4.0f * scale;
                for (float gy : {midY - dy, midY, midY + dy}) {
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx0, gy), dotR, dotR), textSecondaryBrush);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx1, gy), dotR, dotR), textSecondaryBrush);
                }
            }
            float badgeSize = (std::min)(r.bottom - r.top - 4.0f * scale, 18.0f * scale);
            float bx = r.right - badgeSize - 2.0f * scale;
            float by = (r.top + r.bottom - badgeSize) * 0.5f;
            D2D1_RECT_F badgeRc = D2D1::RectF(bx, by, bx + badgeSize, by + badgeSize);
            if (accentBrush) {
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(badgeRc, 4.0f * scale, 4.0f * scale), accentBrush);
            }
            if (badgeFmt && whiteBrush) {
                rt->DrawTextW(L"K", 1, badgeFmt, badgeRc, whiteBrush);
            }
            continue;
        }

        const bool isHovered = (!seg.disabled && m_hoverPart == seg.part);
        const bool isPressed = (!seg.disabled && m_pressedPart == seg.part);
        if ((isHovered || isPressed) && hoverBrush) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, pillRadius, pillRadius), hoverBrush);
        } else if (seg.activeHighlight && activeTintBrush) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, pillRadius, pillRadius), activeTintBrush);
        }

        ID2D1SolidColorBrush* fg = seg.disabled
            ? textSecondaryBrush
            : ((isHovered || isPressed)
                ? textPrimaryBrush
                : (seg.activeHighlight && accentBrush ? accentBrush : textPrimaryBrush));

        if (seg.part == FloatingBarPart::InputMethod && labelFmt && fg) {
            float chevronW = 12.0f * scale;
            D2D1_RECT_F textRc = D2D1::RectF(
                r.left + 6.0f * scale, r.top,
                r.right - chevronW - 2.0f * scale, r.bottom);
            rt->DrawTextW(
                seg.label.c_str(), static_cast<UINT32>(seg.label.size()),
                labelFmt, textRc, fg, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if (chevronFmt && textSecondaryBrush) {
                D2D1_RECT_F chevRc = D2D1::RectF(r.right - chevronW - 2.0f * scale, r.top, r.right - 2.0f * scale, r.bottom);
                rt->DrawTextW(L"\u25BE", 1, chevronFmt, chevRc, textSecondaryBrush);
            }
        } else if (seg.part == FloatingBarPart::Symbols && fg) {
            // Crisp Direct2D vector smiley (`☺`) centered inside the pill (matches KeyKeyMac across all DPIs/themes)
            const float cx = (r.left + r.right) * 0.5f;
            const float cy = (r.top + r.bottom) * 0.5f;
            const float rad = 6.8f * scale;
            const float sw = (std::max)(1.15f, 1.35f * scale);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), fg, sw);
            const float eyeR = (std::max)(0.9f, 1.05f * scale);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.3f * scale, cy - 1.6f * scale), eyeR, eyeR), fg);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 2.3f * scale, cy - 1.6f * scale), eyeR, eyeR), fg);
            ID2D1Factory* rtFactory = nullptr;
            rt->GetFactory(&rtFactory);
            if (rtFactory) {
                ID2D1PathGeometry* smileGeo = nullptr;
                if (SUCCEEDED(rtFactory->CreatePathGeometry(&smileGeo)) && smileGeo) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(smileGeo->Open(&sink)) && sink) {
                        sink->BeginFigure(D2D1::Point2F(cx - 2.9f * scale, cy + 1.25f * scale), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
                            D2D1::Point2F(cx, cy + 4.1f * scale),
                            D2D1::Point2F(cx + 2.9f * scale, cy + 1.25f * scale)));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        sink->Release();

                        ID2D1StrokeStyle* roundCapStyle = nullptr;
                        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
                        rtFactory->CreateStrokeStyle(props, nullptr, 0, &roundCapStyle);
                        rt->DrawGeometry(smileGeo, fg, sw, roundCapStyle);
                        if (roundCapStyle) {
                            roundCapStyle->Release();
                        }
                    }
                    smileGeo->Release();
                }
                rtFactory->Release();
            }
        } else if (seg.part == FloatingBarPart::PunctKeyboard && fg) {
            // Crisp Direct2D vector mini-keyboard (`⌨`) centered inside the pill
            const float cx = (r.left + r.right) * 0.5f;
            const float cy = (r.top + r.bottom) * 0.5f;
            const float kw = 15.2f * scale;
            const float kh = 10.6f * scale;
            const float kLeft = cx - kw * 0.5f;
            const float kTop = cy - kh * 0.5f;
            const float sw = (std::max)(1.15f, 1.3f * scale);
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(kLeft, kTop, kLeft + kw, kTop + kh), 2.0f * scale, 2.0f * scale),
                fg,
                sw);
            const float keyW = 1.55f * scale;
            const float keyH = 1.35f * scale;
            const float rowY[2] = {kTop + 3.0f * scale, kTop + 5.35f * scale};
            const float colX[4] = {
                cx - 4.5f * scale,
                cx - 1.5f * scale,
                cx + 1.5f * scale,
                cx + 4.5f * scale
            };
            for (float ky : rowY) {
                for (float kx : colX) {
                    rt->FillRectangle(
                        D2D1::RectF(kx - keyW * 0.5f, ky - keyH * 0.5f, kx + keyW * 0.5f, ky + keyH * 0.5f),
                        fg);
                }
            }
            const float sbY = kTop + 7.85f * scale;
            rt->FillRectangle(
                D2D1::RectF(cx - 3.6f * scale, sbY - keyH * 0.5f, cx + 3.6f * scale, sbY + keyH * 0.5f),
                fg);
        } else if (seg.part == FloatingBarPart::Settings && gearFmt && textPrimaryBrush) {
            rt->DrawTextW(
                seg.label.c_str(), static_cast<UINT32>(seg.label.size()),
                gearFmt, r, isHovered ? textPrimaryBrush : textSecondaryBrush);
        } else if (btnFmt && fg) {
            rt->DrawTextW(
                seg.label.c_str(), static_cast<UINT32>(seg.label.size()),
                btnFmt, r, fg);
        }
    }

    if (m_dividerX > 0 && borderBrush) {
        float dx = static_cast<float>(m_dividerX) + 0.5f;
        float topY = 7.0f * scale;
        float botY = h - 7.0f * scale;
        rt->DrawLine(D2D1::Point2F(dx, topY), D2D1::Point2F(dx, botY), borderBrush, 1.0f);
    }

    if (whiteBrush) whiteBrush->Release();
    if (textSecondaryBrush) textSecondaryBrush->Release();
    if (textPrimaryBrush) textPrimaryBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (activeTintBrush) activeTintBrush->Release();
    if (hoverBrush) hoverBrush->Release();
    if (borderBrush) borderBrush->Release();
    if (bgBrush) bgBrush->Release();

    HRESULT hr = rt->EndDraw();
    ID2D1RenderTarget* presenterTarget = m_presenter.target();
    if (rt == presenterTarget && m_forceRecreateTargetOnceForTest) {
        m_forceRecreateTargetOnceForTest = false;
        hr = D2DERR_RECREATE_TARGET;
    }
    if (hr == D2DERR_RECREATE_TARGET && rt == presenterTarget) {
        discardD2DResources();
        m_deviceLostDuringRender = true;
    }
}

LRESULT CALLBACK FloatingBarWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<FloatingBarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (self->m_hwnd != hwnd) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (msg != WM_DESTROY && msg != WM_NCDESTROY && IsWindow(hwnd)) {
            ShowWindow(hwnd, SW_HIDE);
            DestroyWindow(hwnd);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return self->handleMessage(hwnd, msg, wp, lp);
}

LRESULT FloatingBarWindow::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_POINTERACTIVATE:
            return PA_NOACTIVATE;

        case WM_WINDOWPOSCHANGED:
            NotifyImePopupWindowPosChanged(hwnd, reinterpret_cast<const WINDOWPOS*>(lp));
            return DefWindowProcW(hwnd, msg, wp, lp);

        case WM_ERASEBKGND:
            return 1;

        case kMsgHideSiblingBar: {
            HWND senderHwnd = reinterpret_cast<HWND>(lp);
            bool verifiedSameProcess = false;
            if (senderHwnd && IsWindow(senderHwnd) && senderHwnd != hwnd) {
                DWORD actualSenderPid = 0;
                GetWindowThreadProcessId(senderHwnd, &actualSenderPid);
                if (actualSenderPid == GetCurrentProcessId()) {
                    verifiedSameProcess = true;
                }
            }
            if (!verifiedSameProcess) {
                // Verify foreground loss on cross-process / cross-integrity hide messages
                // (never trust unverified wParam PID or wp == 0 while our bar is actively foreground).
                if (isCurrentProcessForegroundEffective() || m_inPopupMenu || m_dragging) {
                    return 0;
                }
                if (senderHwnd && IsWindow(senderHwnd) &&
                    (!IsWindowVisible(senderHwnd) || IsPopupRestrictedOrSelfCloaked(senderHwnd))) {
                    return 0;
                }
            }
            hide();
            return 0;
        }

        case WM_TIMER:
            if (wp == kTimerForegroundWatch) {
                if (!m_managedByUiHost && !m_inPopupMenu && !m_dragging && isVisible() &&
                    !isCurrentProcessForegroundEffective()) {
                    hide();
                }
                return 0;
            }
            if (wp == kTimerDeferredShow) {
                if (!m_deferredShowPending) {
                    KillTimer(hwnd, kTimerDeferredShow);
                    return 0;
                }
                if (isCurrentProcessForegroundEffective()) {
                    show(m_state, m_savedPosX, m_savedPosY);
                    return 0;
                }
                ++m_deferredShowElapsedTicks;
                if (m_deferredShowElapsedTicks == 1 && m_deferredShowUsesShortFirstTick) {
                    m_deferredShowUsesShortFirstTick = false;
                    SetTimer(hwnd, kTimerDeferredShow, kDeferredFastIntervalMs, nullptr);
                } else if (m_deferredShowElapsedTicks == kDeferredFastTicks) {
                    SetTimer(hwnd, kTimerDeferredShow, kDeferredSlowIntervalMs, nullptr);
                } else if (m_deferredShowElapsedTicks >= (kDeferredFastTicks + kDeferredSlowTicks)) {
                    unregisterDeferredForegroundHook();
                    KillTimer(hwnd, kTimerDeferredShow);
                    m_deferredShowPending = false;
                    m_deferredShowElapsedTicks = 0;
                }
                return 0;
            }
            break;

        case WM_SETTINGCHANGE:
            if (lp == 0 || _wcsicmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                InvalidateCachedSystemTheme();
                if (isVisible() &&
                    m_state.themeMode != "Classic" &&
                    m_state.themeMode != "Dark" &&
                    m_state.themeMode != "Light") {
                    UiPalette pal = ResolveUiPalette(m_state.themeMode);
                    m_hasNativeDwmBorder = ApplyWin11WindowChrome(hwnd, pal.isDark, &pal.border);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    UpdateWindow(hwnd);
                }
            }
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(hwnd, &ps);
            render(ps.hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_PRINTCLIENT: {
            render(reinterpret_cast<HDC>(wp));
            return 0;
        }

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wp);
            if (newDpi >= 72 && newDpi != m_layoutDpi) {
                int w = 0, h = 0;
                computeLayoutForDpi(newDpi, w, h);
                const RECT* suggested = reinterpret_cast<const RECT*>(lp);
                POINT pos = suggested
                    ? resolveClampedPosition(w, h, newDpi, suggested->left, suggested->top)
                    : resolveClampedPosition(w, h, newDpi, m_currentX, m_currentY);
                m_currentX = pos.x;
                m_currentY = pos.y;
                SetWindowPos(hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_NCDESTROY:
            stopTimers();
            discardD2DResources();
            m_mouseDown = false;
            m_dragging = false;
            m_trackingMouseLeave = false;
            m_inPopupMenu = false;
            m_hoverPart = FloatingBarPart::None;
            m_pressedPart = FloatingBarPart::None;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (m_hwnd == hwnd) {
                m_hwnd = nullptr;
            }
            return 0;

        case WM_SETCURSOR: {
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt = {};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                FloatingBarPart p = hitTest(pt.x, pt.y);
                if (p == FloatingBarPart::Grip || p == FloatingBarPart::None) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                } else {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                }
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            int cx = GET_X_LPARAM(lp);
            int cy = GET_Y_LPARAM(lp);
            if (!m_trackingMouseLeave) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) {
                    m_trackingMouseLeave = true;
                    applyOpacity();
                }
            }
            if (m_mouseDown && (m_pressedPart == FloatingBarPart::Grip || m_pressedPart == FloatingBarPart::None)) {
                POINT screenPt = {cx, cy};
                ClientToScreen(hwnd, &screenPt);
                int dx = screenPt.x - m_dragStartScreen.x;
                int dy = screenPt.y - m_dragStartScreen.y;
                if (!m_dragging && (std::abs(dx) >= kDragThresholdPx || std::abs(dy) >= kDragThresholdPx)) {
                    m_dragging = true;
                    applyOpacity();
                }
                if (m_dragging) {
                    RECT wr = {};
                    GetWindowRect(hwnd, &wr);
                    int w = wr.right - wr.left;
                    int h = wr.bottom - wr.top;
                    int prevX = m_currentX;
                    int prevY = m_currentY;
                    POINT clamped = resolveClampedPosition(
                        w, h, m_layoutDpi, m_dragWinStart.x + dx, m_dragWinStart.y + dy);
                    m_currentX = clamped.x;
                    m_currentY = clamped.y;
                    m_hasUserMovedPos = true;
                    SetWindowPos(hwnd, HWND_TOPMOST, clamped.x, clamped.y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    if (m_callbacks.onDraggingDelta && (clamped.x != prevX || clamped.y != prevY)) {
                        m_callbacks.onDraggingDelta(clamped.x - prevX, clamped.y - prevY);
                    }
                }
                return 0;
            }
            FloatingBarPart hit = hitTest(cx, cy);
            if (hit != m_hoverPart) {
                m_hoverPart = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
                UpdateWindow(hwnd);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_trackingMouseLeave = false;
            if (m_hoverPart != FloatingBarPart::None) {
                m_hoverPart = FloatingBarPart::None;
                InvalidateRect(hwnd, nullptr, FALSE);
                UpdateWindow(hwnd);
            }
            applyOpacity();
            return 0;

        case WM_LBUTTONDOWN: {
            int cx = GET_X_LPARAM(lp);
            int cy = GET_Y_LPARAM(lp);
            FloatingBarPart hit = hitTest(cx, cy);
            m_mouseDown = true;
            m_dragging = false;
            m_pressedPart = hit;
            m_dragStartScreen = {cx, cy};
            ClientToScreen(hwnd, &m_dragStartScreen);
            RECT wr = {};
            GetWindowRect(hwnd, &wr);
            m_dragWinStart = {wr.left, wr.top};
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
            return 0;
        }

        case WM_LBUTTONUP: {
            int cx = GET_X_LPARAM(lp);
            int cy = GET_Y_LPARAM(lp);
            bool wasDragging = m_dragging;
            FloatingBarPart pressed = m_pressedPart;
            m_mouseDown = false;
            m_dragging = false;
            m_pressedPart = FloatingBarPart::None;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
            if (wasDragging) {
                if (m_callbacks.onPositionChanged) {
                    m_callbacks.onPositionChanged(m_currentX, m_currentY);
                }
            } else if (pressed != FloatingBarPart::None && pressed != FloatingBarPart::Grip) {
                if (hitTest(cx, cy) == pressed) {
                    activatePart(pressed);
                }
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            int cx = GET_X_LPARAM(lp);
            int cy = GET_Y_LPARAM(lp);
            FloatingBarPart hit = hitTest(cx, cy);
            if (hit == FloatingBarPart::Grip || hit == FloatingBarPart::None) {
                if (m_callbacks.onToggleMiniMode) {
                    m_callbacks.onToggleMiniMode();
                }
                return 0;
            }
            break;
        }

        case WM_RBUTTONUP: {
            if (m_callbacks.onRightClick) {
                POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ClientToScreen(hwnd, &pt);
                RECT work = QueryActiveMonitorWorkArea(pt, true);
                bool openAbove = (pt.y > (work.top + work.bottom) / 2);
                m_callbacks.onRightClick(pt, openAbove);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            m_mouseDown = false;
            m_dragging = false;
            m_pressedPart = FloatingBarPart::None;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace KeyKeyWin
