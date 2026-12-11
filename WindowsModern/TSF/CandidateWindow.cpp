//
// CandidateWindow.cpp
// Per-Monitor DPI-aware Windows 11 Direct2D/DirectWrite candidate list popup.
//

#include "CandidateWindow.h"
#include "ThemeHelper.h"

#include <windowsx.h>
#include <algorithm>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kCandidateWindowClass = L"KeyKeyWin.TSF.CandidateWindow";

bool RegisterCandidateClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (GetClassInfoExW(hInst, kCandidateWindowClass, &wc)) {
        return true;
    }
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kCandidateWindowClass;
    return RegisterClassExW(&wc) != 0;
}

size_t CountVisualGlyphs(const std::wstring& s) {
    size_t count = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch >= 0xD800 && ch <= 0xDBFF && (i + 1) < s.size() &&
            s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            ++i;
        }
        ++count;
    }
    return (std::max<size_t>)(1, count);
}

int QueryMonitorWorkWidth(POINT anchor) {
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi) && mi.rcWork.right > mi.rcWork.left) {
        return static_cast<int>(mi.rcWork.right - mi.rcWork.left);
    }
    int cx = GetSystemMetrics(SM_CXSCREEN);
    return (cx > 0) ? cx : 1024;
}

} // namespace

CandidateWindow::CandidateWindow() = default;

CandidateWindow::~CandidateWindow() {
    destroy();
}

bool CandidateWindow::ensureCreated(HINSTANCE hInst) {
    if (m_hwnd && IsWindow(m_hwnd)) {
        return true;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterCandidateClass(effectiveInst)) {
        return false;
    }
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kCandidateWindowClass,
        L"",
        WS_POPUP,
        0, 0, 160, 200,
        nullptr, nullptr, effectiveInst, nullptr);
    if (!m_hwnd) {
        return false;
    }
    SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&CandidateWindow::WndProc));
    return true;
}

void CandidateWindow::destroy() {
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

void CandidateWindow::setCallbacks(CandidateClickCallback onClick, PageChangeCallback onPage) {
    m_onClick = std::move(onClick);
    m_onPage = std::move(onPage);
}

void CandidateWindow::ensureD2DResources() {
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

bool CandidateWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    if (!m_renderTarget) {
        return false;
    }
    m_renderTarget->GetDpi(&dpiX, &dpiY);
    return true;
}

void CandidateWindow::discardD2DResources() {
    if (m_renderTarget) {
        m_renderTarget->Release();
        m_renderTarget = nullptr;
    }
}

void CandidateWindow::computeLayout(UINT dpi, int maxWorkWidth, int& outWidth, int& outHeight) {
    m_itemRects.clear();
    const int pad = ScaleByDpi(8, dpi);
    const int fontPx = ScaleByDpi((std::clamp)(m_data.fontSizePt, 11, 28) + 4, dpi);
    const int rowH = fontPx + ScaleByDpi(12, dpi);
    const int footerH = (m_data.pageCount > 1) ? ScaleByDpi(26, dpi) : 0;

    if (m_data.horizontal) {
        const int minPopupW = ScaleByDpi(120, dpi);
        const int maxPopupW = (std::max)(minPopupW, maxWorkWidth);
        const int maxContentRight = maxPopupW - pad;
        const int maxSingleItemW = (std::max)(ScaleByDpi(44, dpi), maxPopupW - pad * 2);
        const int gapX = ScaleByDpi(4, dpi);
        const int gapY = ScaleByDpi(4, dpi);
        const int itemPadX = ScaleByDpi(10, dpi);
        const int keyWidth = ScaleByDpi(18, dpi);

        int curX = pad;
        int curY = pad;
        int maxRightSeen = pad;
        for (size_t i = 0; i < m_data.candidates.size(); ++i) {
            int textW = static_cast<int>(CountVisualGlyphs(m_data.candidates[i])) * fontPx + ScaleByDpi(8, dpi);
            int itemW = (std::min)(maxSingleItemW, (std::max)(ScaleByDpi(44, dpi), keyWidth + textW + itemPadX));
            if (curX > pad && curX + itemW > maxContentRight) {
                curX = pad;
                curY += rowH + gapY;
            }
            RECT r = {curX, curY, curX + itemW, curY + rowH};
            m_itemRects.push_back(r);
            maxRightSeen = (std::max)(maxRightSeen, static_cast<int>(r.right));
            curX += itemW + gapX;
        }
        if (m_data.pageCount > 1) {
            const int navW = ScaleByDpi(24, dpi);
            const int pageIndW = ScaleByDpi(42, dpi);
            const int navBlockW = navW + gapX + pageIndW + navW;
            if (curX > pad && curX + navBlockW > maxContentRight) {
                curY += rowH + gapY;
                int alignedLeft = (std::min)(maxContentRight - navBlockW, (std::max)(pad, maxRightSeen - navBlockW));
                curX = (std::max)(pad, alignedLeft);
            }
            m_prevPageRect = {curX, curY, curX + navW, curY + rowH};
            int nextLeft = curX + navW + gapX + pageIndW;
            m_nextPageRect = {nextLeft, curY, nextLeft + navW, curY + rowH};
            maxRightSeen = (std::max)(maxRightSeen, static_cast<int>(m_nextPageRect.right));
        } else {
            m_prevPageRect = {};
            m_nextPageRect = {};
        }
        outWidth = (std::min)(maxPopupW, (std::max)(maxRightSeen + pad, minPopupW));
        outHeight = curY + rowH + pad;
    } else {
        size_t maxLen = 1;
        for (const auto& c : m_data.candidates) {
            maxLen = (std::max)(maxLen, c.size());
        }
        int contentW = ScaleByDpi(42, dpi) + static_cast<int>(maxLen) * fontPx + ScaleByDpi(24, dpi);
        outWidth = (std::clamp)(contentW, ScaleByDpi(156, dpi), ScaleByDpi(420, dpi));

        int curY = pad;
        for (size_t i = 0; i < m_data.candidates.size(); ++i) {
            RECT r = {pad, curY, outWidth - pad, curY + rowH};
            m_itemRects.push_back(r);
            curY += rowH + ScaleByDpi(2, dpi);
        }
        if (m_data.pageCount > 1) {
            int btnW = ScaleByDpi(26, dpi);
            int yTop = curY + ScaleByDpi(2, dpi);
            int yBot = yTop + footerH - ScaleByDpi(4, dpi);
            m_nextPageRect = {outWidth - pad - btnW, yTop, outWidth - pad, yBot};
            m_prevPageRect = {m_nextPageRect.left - btnW - ScaleByDpi(4, dpi), yTop, m_nextPageRect.left - ScaleByDpi(4, dpi), yBot};
            curY += footerH;
        } else {
            m_prevPageRect = {};
            m_nextPageRect = {};
        }
        outHeight = curY + pad;
    }
}

void CandidateWindow::updateAndShow(const CandidateWindowData& data, const RECT& caretRect) {
    if (!m_hwnd) {
        return;
    }
    if (data.candidates.empty()) {
        hide();
        return;
    }
    m_data = data;
    m_hoverIndex = -1;

    POINT anchor = {caretRect.left, caretRect.bottom};
    UINT dpi = GetWindowDpiSafe(m_hwnd, anchor);
    int maxWorkWidth = (m_data.maxWorkWidthPx > 0) ? m_data.maxWorkWidthPx : QueryMonitorWorkWidth(anchor);
    int w = 0, h = 0;
    computeLayout(dpi, maxWorkWidth, w, h);

    POINT pos = ClampPopupToMonitorWorkArea(caretRect, w, h, ScaleByDpi(6, dpi));
    UiPalette pal = ResolveUiPalette(m_data.themeMode);
    ApplyWin11WindowChrome(m_hwnd, pal.isDark);

    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (m_renderTarget) {
        m_renderTarget->Resize(D2D1::SizeU(static_cast<UINT32>(w), static_cast<UINT32>(h)));
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void CandidateWindow::hide() {
    if (m_hwnd && IsWindowVisible(m_hwnd)) {
        ShowWindow(m_hwnd, SW_HIDE);
    }
    m_hoverIndex = -1;
}

bool CandidateWindow::isVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd) != FALSE;
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        return self->handleMessage(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CandidateWindow::handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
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
        case WM_MOUSEMOVE: {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int newHover = -1;
            for (size_t i = 0; i < m_itemRects.size(); ++i) {
                if (PtInRect(&m_itemRects[i], pt)) {
                    newHover = static_cast<int>(i);
                    break;
                }
            }
            if (newHover != m_hoverIndex) {
                m_hoverIndex = newHover;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (m_data.pageCount > 1 && PtInRect(&m_prevPageRect, pt)) {
                if (m_onPage) m_onPage(false);
                return 0;
            }
            if (m_data.pageCount > 1 && PtInRect(&m_nextPageRect, pt)) {
                if (m_onPage) m_onPage(true);
                return 0;
            }
            for (size_t i = 0; i < m_itemRects.size(); ++i) {
                if (PtInRect(&m_itemRects[i], pt)) {
                    if (m_onClick) m_onClick(i);
                    return 0;
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (m_onPage && m_data.pageCount > 1 && delta != 0) {
                m_onPage(delta < 0);
            }
            return 0;
        }
        default:
            return DefWindowProcW(m_hwnd, msg, wp, lp);
    }
}

void CandidateWindow::render() {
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

    UiPalette pal = ResolveUiPalette(m_data.themeMode);
    m_renderTarget->BeginDraw();
    m_renderTarget->Clear(pal.background);

    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* accentBrush = nullptr;
    ID2D1SolidColorBrush* highlightBrush = nullptr;
    ID2D1SolidColorBrush* textBrush = nullptr;
    ID2D1SolidColorBrush* secondaryBrush = nullptr;
    ID2D1SolidColorBrush* keyBrush = nullptr;
    ID2D1SolidColorBrush* keyHighlightBrush = nullptr;

    m_renderTarget->CreateSolidColorBrush(pal.border, &borderBrush);
    m_renderTarget->CreateSolidColorBrush(pal.accent, &accentBrush);
    m_renderTarget->CreateSolidColorBrush(pal.highlightBg, &highlightBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textPrimary, &textBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textSecondary, &secondaryBrush);
    m_renderTarget->CreateSolidColorBrush(pal.keyBadgeText, &keyBrush);
    m_renderTarget->CreateSolidColorBrush(pal.keyBadgeHighlightText, &keyHighlightBrush);

    if (borderBrush) {
        m_renderTarget->DrawRectangle(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), borderBrush, 1.0f);
    }

    float fontDip = static_cast<float>((std::clamp)(m_data.fontSizePt, 11, 28)) * scale;
    IDWriteTextFormat* candFmt = nullptr;
    IDWriteTextFormat* keyFmt = nullptr;
    IDWriteTextFormat* footerFmt = nullptr;
    m_dwriteFactory->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontDip, L"zh-TW", &candFmt);
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontDip * 0.85f, L"en-US", &keyFmt);
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.0f * scale, L"en-US", &footerFmt);

    if (candFmt) {
        candFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        candFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = nullptr;
        DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(candFmt, &ellipsis)) && ellipsis) {
            candFmt->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        } else {
            candFmt->SetTrimming(&trimming, nullptr);
        }
    }
    if (keyFmt) {
        keyFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        keyFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (footerFmt) {
        footerFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    for (size_t i = 0; i < m_itemRects.size() && i < m_data.candidates.size(); ++i) {
        const RECT& ir = m_itemRects[i];
        D2D1_RECT_F rf = D2D1::RectF(static_cast<float>(ir.left), static_cast<float>(ir.top),
                                     static_cast<float>(ir.right), static_cast<float>(ir.bottom));
        bool isHighlighted = (i == m_data.highlightedIndex) || (static_cast<int>(i) == m_hoverIndex);
        if (isHighlighted && highlightBrush) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rf, 5.0f * scale, 5.0f * scale);
            m_renderTarget->FillRoundedRectangle(rr, highlightBrush);
            if (i == m_data.highlightedIndex && accentBrush) {
                D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                    D2D1::RectF(rf.left + 2.0f * scale, rf.top + 5.0f * scale,
                                rf.left + 5.0f * scale, rf.bottom - 5.0f * scale),
                    1.5f * scale, 1.5f * scale);
                m_renderTarget->FillRoundedRectangle(pill, accentBrush);
            }
        }

        wchar_t keyCh = (i < m_data.selectionKeys.size()) ? m_data.selectionKeys[i] : static_cast<wchar_t>(L'1' + (i % 9));
        std::wstring keyStr(1, keyCh);
        float keyColW = 24.0f * scale;
        if (keyFmt && keyBrush && keyHighlightBrush) {
            D2D1_RECT_F kr = D2D1::RectF(rf.left + 4.0f * scale, rf.top, rf.left + keyColW, rf.bottom);
            m_renderTarget->DrawTextW(keyStr.c_str(), 1, keyFmt, kr, isHighlighted ? keyHighlightBrush : keyBrush);
        }

        if (candFmt && textBrush) {
            D2D1_RECT_F tr = D2D1::RectF(rf.left + keyColW + 2.0f * scale, rf.top, rf.right - 6.0f * scale, rf.bottom);
            m_renderTarget->DrawTextW(m_data.candidates[i].c_str(),
                                      static_cast<UINT32>(m_data.candidates[i].size()),
                                      candFmt, tr, textBrush);
        }
    }

    if (m_data.pageCount > 1 && footerFmt && secondaryBrush) {
        std::wstring pageText = std::to_wstring(m_data.currentPage + 1) + L"/" + std::to_wstring(m_data.pageCount);
        if (m_data.horizontal) {
            D2D1_RECT_F pr = D2D1::RectF(static_cast<float>(m_prevPageRect.right), static_cast<float>(m_prevPageRect.top),
                                         static_cast<float>(m_nextPageRect.left), static_cast<float>(m_prevPageRect.bottom));
            footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_renderTarget->DrawTextW(pageText.c_str(), static_cast<UINT32>(pageText.size()), footerFmt, pr, secondaryBrush);
        } else {
            D2D1_RECT_F pr = D2D1::RectF(10.0f * scale, static_cast<float>(m_prevPageRect.top),
                                         static_cast<float>(m_prevPageRect.left - 4), static_cast<float>(m_prevPageRect.bottom));
            footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            m_renderTarget->DrawTextW(pageText.c_str(), static_cast<UINT32>(pageText.size()), footerFmt, pr, secondaryBrush);
        }

        footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        D2D1_RECT_F prevR = D2D1::RectF(static_cast<float>(m_prevPageRect.left), static_cast<float>(m_prevPageRect.top),
                                        static_cast<float>(m_prevPageRect.right), static_cast<float>(m_prevPageRect.bottom));
        D2D1_RECT_F nextR = D2D1::RectF(static_cast<float>(m_nextPageRect.left), static_cast<float>(m_nextPageRect.top),
                                        static_cast<float>(m_nextPageRect.right), static_cast<float>(m_nextPageRect.bottom));
        m_renderTarget->DrawTextW(L"\u25C0", 1, footerFmt, prevR, secondaryBrush);
        m_renderTarget->DrawTextW(L"\u25B6", 1, footerFmt, nextR, secondaryBrush);
    }

    if (candFmt) candFmt->Release();
    if (keyFmt) keyFmt->Release();
    if (footerFmt) footerFmt->Release();
    if (borderBrush) borderBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (highlightBrush) highlightBrush->Release();
    if (textBrush) textBrush->Release();
    if (secondaryBrush) secondaryBrush->Release();
    if (keyBrush) keyBrush->Release();
    if (keyHighlightBrush) keyHighlightBrush->Release();

    if (m_renderTarget->EndDraw() == D2DERR_RECREATE_TARGET) {
        discardD2DResources();
    }
}

} // namespace KeyKeyWin
