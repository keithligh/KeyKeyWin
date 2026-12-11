//
// SymbolWindow.cpp
// Non-activating Windows 11 symbol, punctuation, and canned-message picker popup.
//

#include "SymbolWindow.h"
#include "ThemeHelper.h"

#include <windowsx.h>
#include <algorithm>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kSymbolWindowClass = L"KeyKeyWin.TSF.SymbolWindow";

bool RegisterSymbolClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (GetClassInfoExW(hInst, kSymbolWindowClass, &wc)) {
        return true;
    }
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kSymbolWindowClass;
    return RegisterClassExW(&wc) != 0;
}

} // namespace

SymbolWindow::SymbolWindow() = default;

SymbolWindow::~SymbolWindow() {
    destroy();
}

bool SymbolWindow::ensureCreated(HINSTANCE hInst) {
    if (m_hwnd && IsWindow(m_hwnd)) {
        return true;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterSymbolClass(effectiveInst)) {
        return false;
    }
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kSymbolWindowClass,
        L"KeyKey \u7B26\u865F\u8868",
        WS_POPUP,
        0, 0, 440, 260,
        nullptr, nullptr, effectiveInst, nullptr);
    if (!m_hwnd) {
        return false;
    }
    SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&SymbolWindow::WndProc));
    return true;
}

void SymbolWindow::destroy() {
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

void SymbolWindow::setOnSymbolSelected(SymbolSelectedCallback cb) {
    m_onSelected = std::move(cb);
}

void SymbolWindow::ensureD2DResources() {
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

bool SymbolWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    if (!m_renderTarget) {
        return false;
    }
    m_renderTarget->GetDpi(&dpiX, &dpiY);
    return true;
}

void SymbolWindow::discardD2DResources() {
    if (m_renderTarget) {
        m_renderTarget->Release();
        m_renderTarget = nullptr;
    }
}

void SymbolWindow::computeLayout(UINT dpi, bool ensureSelectedTabVisible) {
    m_tabRects.clear();
    m_visibleTabCategories.clear();
    m_itemRects.clear();
    m_prevTabPageRect = {};
    m_nextTabPageRect = {};

    RECT rc = {};
    GetClientRect(m_hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int pad = ScaleByDpi(8, dpi);
    int headerH = ScaleByDpi(30, dpi);
    int gap = ScaleByDpi(4, dpi);

    m_closeRect = {w - pad - ScaleByDpi(24, dpi), pad, w - pad, pad + ScaleByDpi(24, dpi)};

    if (m_selectedCategory >= m_categories.size()) {
        m_selectedCategory = 0;
    }
    if (m_categories.empty()) {
        m_tabPageOffset = 0;
        m_tabsPerPage = 1;
        return;
    }

    int tabY = pad;
    int tabH = ScaleByDpi(26, dpi);
    int baseTabW = ScaleByDpi(66, dpi);
    int fullAvailW = (std::max)(baseTabW, static_cast<int>(m_closeRect.left) - gap - pad);
    size_t unpagedFit = (std::max<size_t>)(1, static_cast<size_t>((fullAvailW + gap) / (baseTabW + gap)));

    int tabStripRight = m_closeRect.left - gap;
    if (m_categories.size() > unpagedFit) {
        int navW = ScaleByDpi(22, dpi);
        m_nextTabPageRect = {tabStripRight - navW, tabY, tabStripRight, tabY + tabH};
        m_prevTabPageRect = {m_nextTabPageRect.left - gap - navW, tabY, m_nextTabPageRect.left - gap, tabY + tabH};
        tabStripRight = m_prevTabPageRect.left - gap;
    }

    int pagedAvailW = (std::max)(baseTabW, tabStripRight - pad);
    m_tabsPerPage = (std::max<size_t>)(1, (std::min)(m_categories.size(), static_cast<size_t>((pagedAvailW + gap) / (baseTabW + gap))));
    const size_t maxOffset = (m_categories.size() > m_tabsPerPage) ? (m_categories.size() - m_tabsPerPage) : 0;

    if (m_tabPageOffset > maxOffset) {
        m_tabPageOffset = maxOffset;
    }
    if (ensureSelectedTabVisible) {
        if (m_selectedCategory < m_tabPageOffset) {
            m_tabPageOffset = m_selectedCategory;
        } else if (m_selectedCategory >= m_tabPageOffset + m_tabsPerPage) {
            m_tabPageOffset = (std::min)(maxOffset, (m_selectedCategory / m_tabsPerPage) * m_tabsPerPage);
            if (m_selectedCategory >= m_tabPageOffset + m_tabsPerPage) {
                m_tabPageOffset = (std::min)(maxOffset, m_selectedCategory - m_tabsPerPage + 1);
            }
        }
    }

    int tabW = baseTabW;
    if (m_tabsPerPage > 0) {
        int dynamicW = (pagedAvailW - gap * static_cast<int>(m_tabsPerPage - 1)) / static_cast<int>(m_tabsPerPage);
        tabW = (std::clamp)(dynamicW, ScaleByDpi(58, dpi), ScaleByDpi(76, dpi));
    }

    int tabX = pad;
    for (size_t i = 0; i < m_tabsPerPage && (m_tabPageOffset + i) < m_categories.size(); ++i) {
        if (tabX + tabW > tabStripRight && !m_tabRects.empty()) {
            break;
        }
        m_tabRects.push_back(RECT{tabX, tabY, tabX + tabW, tabY + tabH});
        m_visibleTabCategories.push_back(m_tabPageOffset + i);
        tabX += tabW + gap;
    }

    const auto& cat = m_categories[m_selectedCategory];
    int gridTop = pad + headerH + ScaleByDpi(6, dpi);
    int availW = w - pad * 2;
    bool denseButtons = cat.isButtonList;
    int cols = denseButtons ? 9 : 3;
    int cellGap = ScaleByDpi(4, dpi);
    int cellW = (availW - cellGap * (cols - 1)) / cols;
    int cellH = ScaleByDpi(denseButtons ? 34 : 30, dpi);

    for (size_t i = 0; i < cat.items.size(); ++i) {
        int r = static_cast<int>(i / cols);
        int c = static_cast<int>(i % cols);
        int x = pad + c * (cellW + cellGap);
        int y = gridTop + r * (cellH + cellGap);
        if (y + cellH > h - pad) {
            break;
        }
        m_itemRects.push_back(RECT{x, y, x + cellW, y + cellH});
    }
}

void SymbolWindow::show(const std::vector<KeyKeySymbolCategory>& categories,
                        const RECT& anchorRect,
                        const std::string& themeMode) {
    if (!m_hwnd || categories.empty()) {
        return;
    }
    m_categories = categories;
    m_themeMode = themeMode;
    m_hoverItem = -1;
    if (m_selectedCategory >= m_categories.size()) {
        m_selectedCategory = 0;
    }

    UINT dpi = GetWindowDpiSafe(m_hwnd, POINT{anchorRect.left, anchorRect.bottom});
    int width = ScaleByDpi(460, dpi);
    int height = ScaleByDpi(268, dpi);
    POINT pos = ClampPopupToMonitorWorkArea(anchorRect, width, height, ScaleByDpi(8, dpi));

    UiPalette pal = ResolveUiPalette(m_themeMode);
    ApplyWin11WindowChrome(m_hwnd, pal.isDark);
    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (m_renderTarget) {
        m_renderTarget->Resize(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }
    computeLayout(dpi, true);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void SymbolWindow::hide() {
    if (m_hwnd && IsWindowVisible(m_hwnd)) {
        ShowWindow(m_hwnd, SW_HIDE);
    }
    m_hoverItem = -1;
}

bool SymbolWindow::isVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd) != FALSE;
}

LRESULT CALLBACK SymbolWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<SymbolWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        return self->handleMessage(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SymbolWindow::handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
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
            if (newHover != m_hoverItem) {
                m_hoverItem = newHover;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&m_closeRect, pt)) {
                hide();
                return 0;
            }
            if ((m_prevTabPageRect.right > m_prevTabPageRect.left) && PtInRect(&m_prevTabPageRect, pt)) {
                if (m_tabPageOffset > 0) {
                    m_tabPageOffset = (m_tabPageOffset > m_tabsPerPage) ? (m_tabPageOffset - m_tabsPerPage) : 0;
                    computeLayout(GetWindowDpiSafe(m_hwnd), false);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if ((m_nextTabPageRect.right > m_nextTabPageRect.left) && PtInRect(&m_nextTabPageRect, pt)) {
                const size_t maxOffset = (m_categories.size() > m_tabsPerPage) ? (m_categories.size() - m_tabsPerPage) : 0;
                if (m_tabPageOffset < maxOffset) {
                    m_tabPageOffset = (std::min)(maxOffset, m_tabPageOffset + m_tabsPerPage);
                    computeLayout(GetWindowDpiSafe(m_hwnd), false);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                return 0;
            }
            for (size_t i = 0; i < m_tabRects.size() && i < m_visibleTabCategories.size(); ++i) {
                if (PtInRect(&m_tabRects[i], pt)) {
                    m_selectedCategory = m_visibleTabCategories[i];
                    m_hoverItem = -1;
                    computeLayout(GetWindowDpiSafe(m_hwnd), true);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            if (m_selectedCategory < m_categories.size()) {
                const auto& items = m_categories[m_selectedCategory].items;
                for (size_t i = 0; i < m_itemRects.size() && i < items.size(); ++i) {
                    if (PtInRect(&m_itemRects[i], pt)) {
                        std::wstring chosen = items[i];
                        hide();
                        if (m_onSelected) {
                            m_onSelected(chosen);
                        }
                        return 0;
                    }
                }
            }
            return 0;
        }
        default:
            return DefWindowProcW(m_hwnd, msg, wp, lp);
    }
}

void SymbolWindow::render() {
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
    ID2D1SolidColorBrush* highlightBrush = nullptr;
    ID2D1SolidColorBrush* textBrush = nullptr;
    ID2D1SolidColorBrush* secondaryBrush = nullptr;
    m_renderTarget->CreateSolidColorBrush(pal.border, &borderBrush);
    m_renderTarget->CreateSolidColorBrush(pal.accent, &accentBrush);
    m_renderTarget->CreateSolidColorBrush(pal.highlightBg, &highlightBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textPrimary, &textBrush);
    m_renderTarget->CreateSolidColorBrush(pal.textSecondary, &secondaryBrush);

    if (borderBrush) {
        m_renderTarget->DrawRectangle(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), borderBrush, 1.0f);
    }

    IDWriteTextFormat* tabFmt = nullptr;
    IDWriteTextFormat* itemFmt = nullptr;
    m_dwriteFactory->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.0f * scale, L"zh-TW", &tabFmt);
    m_dwriteFactory->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f * scale, L"zh-TW", &itemFmt);
    if (tabFmt) {
        tabFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tabFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tabFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = nullptr;
        DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(tabFmt, &ellipsis)) && ellipsis) {
            tabFmt->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        } else {
            tabFmt->SetTrimming(&trimming, nullptr);
        }
    }
    if (itemFmt) {
        itemFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        itemFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    for (size_t i = 0; i < m_tabRects.size() && i < m_visibleTabCategories.size(); ++i) {
        size_t catIdx = m_visibleTabCategories[i];
        if (catIdx >= m_categories.size()) {
            continue;
        }
        D2D1_RECT_F tr = D2D1::RectF(static_cast<float>(m_tabRects[i].left), static_cast<float>(m_tabRects[i].top),
                                     static_cast<float>(m_tabRects[i].right), static_cast<float>(m_tabRects[i].bottom));
        bool active = (catIdx == m_selectedCategory);
        if (active && highlightBrush) {
            m_renderTarget->FillRoundedRectangle(D2D1::RoundedRect(tr, 4.0f * scale, 4.0f * scale), highlightBrush);
            if (accentBrush) {
                m_renderTarget->FillRectangle(D2D1::RectF(tr.left + 6.0f * scale, tr.bottom - 2.0f * scale,
                                                          tr.right - 6.0f * scale, tr.bottom), accentBrush);
            }
        }
        if (tabFmt && textBrush && secondaryBrush) {
            m_renderTarget->DrawTextW(m_categories[catIdx].name.c_str(),
                                      static_cast<UINT32>(m_categories[catIdx].name.size()),
                                      tabFmt, tr, active ? textBrush : secondaryBrush);
        }
    }

    if (tabFmt && textBrush && secondaryBrush && (m_prevTabPageRect.right > m_prevTabPageRect.left)) {
        const size_t maxOffset = (m_categories.size() > m_tabsPerPage) ? (m_categories.size() - m_tabsPerPage) : 0;
        const bool canPrev = (m_tabPageOffset > 0);
        const bool canNext = (m_tabPageOffset < maxOffset);
        D2D1_RECT_F pr = D2D1::RectF(static_cast<float>(m_prevTabPageRect.left), static_cast<float>(m_prevTabPageRect.top),
                                     static_cast<float>(m_prevTabPageRect.right), static_cast<float>(m_prevTabPageRect.bottom));
        D2D1_RECT_F nr = D2D1::RectF(static_cast<float>(m_nextTabPageRect.left), static_cast<float>(m_nextTabPageRect.top),
                                     static_cast<float>(m_nextTabPageRect.right), static_cast<float>(m_nextTabPageRect.bottom));
        if (borderBrush) {
            m_renderTarget->DrawRoundedRectangle(D2D1::RoundedRect(pr, 4.0f * scale, 4.0f * scale), borderBrush, 0.7f);
            m_renderTarget->DrawRoundedRectangle(D2D1::RoundedRect(nr, 4.0f * scale, 4.0f * scale), borderBrush, 0.7f);
        }
        m_renderTarget->DrawTextW(L"\u2039", 1, tabFmt, pr, canPrev ? textBrush : secondaryBrush);
        m_renderTarget->DrawTextW(L"\u203A", 1, tabFmt, nr, canNext ? textBrush : secondaryBrush);
    }

    if (tabFmt && secondaryBrush) {
        D2D1_RECT_F cr = D2D1::RectF(static_cast<float>(m_closeRect.left), static_cast<float>(m_closeRect.top),
                                     static_cast<float>(m_closeRect.right), static_cast<float>(m_closeRect.bottom));
        m_renderTarget->DrawTextW(L"\u2715", 1, tabFmt, cr, secondaryBrush);
    }

    if (m_selectedCategory < m_categories.size() && itemFmt && textBrush) {
        const auto& items = m_categories[m_selectedCategory].items;
        for (size_t i = 0; i < m_itemRects.size() && i < items.size(); ++i) {
            D2D1_RECT_F ir = D2D1::RectF(static_cast<float>(m_itemRects[i].left), static_cast<float>(m_itemRects[i].top),
                                         static_cast<float>(m_itemRects[i].right), static_cast<float>(m_itemRects[i].bottom));
            if (static_cast<int>(i) == m_hoverItem && highlightBrush) {
                m_renderTarget->FillRoundedRectangle(D2D1::RoundedRect(ir, 4.0f * scale, 4.0f * scale), highlightBrush);
            } else if (borderBrush) {
                m_renderTarget->DrawRoundedRectangle(D2D1::RoundedRect(ir, 4.0f * scale, 4.0f * scale), borderBrush, 0.7f);
            }
            m_renderTarget->DrawTextW(items[i].c_str(), static_cast<UINT32>(items[i].size()), itemFmt, ir, textBrush);
        }
    }

    if (tabFmt) tabFmt->Release();
    if (itemFmt) itemFmt->Release();
    if (borderBrush) borderBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (highlightBrush) highlightBrush->Release();
    if (textBrush) textBrush->Release();
    if (secondaryBrush) secondaryBrush->Release();

    if (m_renderTarget->EndDraw() == D2DERR_RECREATE_TARGET) {
        discardD2DResources();
    }
}

} // namespace KeyKeyWin
