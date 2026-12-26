//
// CandidateWindow.cpp
// Per-Monitor DPI-aware Windows 11 Direct2D/DirectWrite candidate list popup.
//

#include "CandidateWindow.h"
#include "ThemeHelper.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kCandidateWindowClass = L"KeyKeyWin.TSF.CandidateWindow";
constexpr int kDragThresholdPx = 4;

std::wstring FormatSelectionKeyLabel(wchar_t keyCh) {
    switch (keyCh) {
        case L'!': return L"\u21E71";
        case L'@': return L"\u21E72";
        case L'#': return L"\u21E73";
        case L'$': return L"\u21E74";
        case L'%': return L"\u21E75";
        case L'^': return L"\u21E76";
        case L'&': return L"\u21E77";
        case L'*': return L"\u21E78";
        case L'(': return L"\u21E79";
        case L' ': return L"\u2423";
        default:   return std::wstring(1, keyCh);
    }
}

bool HasWideSelectionKeys(const std::vector<wchar_t>& keys) {
    for (wchar_t ch : keys) {
        if (ch == L'!' || ch == L'@' || ch == L'#' || ch == L'$' || ch == L'%' ||
            ch == L'^' || ch == L'&' || ch == L'*' || ch == L'(') {
            return true;
        }
    }
    return false;
}

std::wstring FormatCandidateAnnotationForMode(const std::wstring& raw, bool horizontal) {
    if (raw.empty()) {
        return {};
    }
    if (!horizontal) {
        return raw;
    }
    // Horizontal mode uses compact source tags ("倉", "粵", "譯", "譯·粵", "EN") while preserving
    // dynamic Cangjie remaining-radical hints (e.g. "grmbc (+金) · 倉" -> "+金·倉").
    const std::wstring sep = L" \u00B7 ";
    const size_t pos = raw.rfind(sep);
    std::wstring tag = (pos != std::wstring::npos) ? raw.substr(pos + sep.size()) : raw;
    if (tag == L"\u82F1\u8B6F") { // 英譯 -> 譯
        tag = L"\u8B6F";
    } else if (tag == L"\u82F1\u8B6F\u00B7\u7CB5") { // 英譯·粵 -> 譯·粵
        tag = L"\u8B6F\u00B7\u7CB5";
    }
    if (pos != std::wstring::npos) {
        const std::wstring prefix = raw.substr(0, pos);
        const size_t hintStart = prefix.rfind(L"(+");
        if (hintStart != std::wstring::npos) {
            const size_t hintEnd = prefix.find(L')', hintStart + 2);
            if (hintEnd != std::wstring::npos && hintEnd > hintStart + 2) {
                std::wstring rem = prefix.substr(hintStart + 1, hintEnd - (hintStart + 1)); // "+金"
                return rem + L"\u00B7" + tag;
            }
        }
    }
    return tag;
}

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
    return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

int EstimateCandidateWidthFallback(const std::wstring& s, int fontPx) {
    int total = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch >= 0xD800 && ch <= 0xDBFF && (i + 1) < s.size() &&
            s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            ++i;
            total += fontPx;
        } else if (ch < 0x80) {
            total += (std::max)(4, (fontPx * 55) / 100);
        } else {
            total += fontPx;
        }
    }
    return (std::max)(fontPx, total);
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

bool CandidateWindow::ensureCreated(HINSTANCE hInst, HWND ownerHwnd) {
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
        m_hoverIndex = -1;
    }
    HINSTANCE effectiveInst = hInst ? hInst : GetModuleHandleW(nullptr);
    if (!RegisterCandidateClass(effectiveInst)) {
        return false;
    }
    HWND createdHwnd = CreateOwnedTopmostPopupWindow(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kCandidateWindowClass,
        L"",
        WS_POPUP,
        0, 0, 160, 200,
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
    SetWindowLongPtrW(createdHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&CandidateWindow::WndProc));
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
}

void CandidateWindow::setCallbacks(CandidateClickCallback onClick, PageChangeCallback onPage) {
    m_onClick = std::move(onClick);
    m_onPage = std::move(onPage);
}

void CandidateWindow::ensureD2DResources() {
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

bool CandidateWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    return m_presenter.getDpi(dpiX, dpiY);
}

void CandidateWindow::discardD2DResources() {
    m_presenter.discard();
}

void CandidateWindow::computeLayout(UINT dpi, int maxWorkWidth, int& outWidth, int& outHeight) {
    m_itemRects.clear();
    m_itemMetrics.clear();
    m_itemMetrics.reserve(m_data.candidates.size());
    m_headerRect = {};
    m_layoutDpi = dpi;
    ensureD2DResources();
    bool hasAnyRawAnnotation = false;
    const size_t annScanLen = (std::min)(m_data.candidateAnnotations.size(), m_data.candidates.size());
    for (size_t i = 0; i < annScanLen; ++i) {
        if (!m_data.candidateAnnotations[i].empty()) {
            hasAnyRawAnnotation = true;
            break;
        }
    }
    const float scale = static_cast<float>(dpi) / 96.0f;
    const int pad = ScaleByDpi(5, dpi);
    const int clampedPt = (std::clamp)(m_data.fontSizePt, 11, 28);
    // DirectWrite font sizes are in 1/96" DIPs; convert typographic points (1/72") -> DIPs (4/3).
    const float candFontDip = static_cast<float>(clampedPt) * (96.0f / 72.0f) * scale;
    const float keyFontDip = (std::max)(11.5f * scale, candFontDip * 0.74f);
    const float annFontDip = (std::max)(10.5f * scale, candFontDip * 0.68f);
    const float headerFontDip = (std::max)(11.5f * scale, candFontDip * 0.76f);
    const float footerFontDip = (std::max)(11.5f * scale, candFontDip * 0.62f);
    const int fallbackGlyphPx = static_cast<int>(std::ceil(candFontDip));
    const int fallbackAnnGlyphPx = static_cast<int>(std::ceil(annFontDip));

    IDWriteTextFormat* measureFmt = nullptr;
    IDWriteTextFormat* annMeasureFmt = nullptr;
    int measuredLineH = static_cast<int>(std::ceil(candFontDip * 1.28f));
    if (m_dwriteFactory) {
        if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                candFontDip, L"zh-HK", &measureFmt)) && measureFmt) {
            measureFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            IDWriteTextLayout* lineLayout = nullptr;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    L"\u6C38", 1, measureFmt, 512.0f, 256.0f, &lineLayout)) && lineLayout) {
                DWRITE_TEXT_METRICS lm = {};
                if (SUCCEEDED(lineLayout->GetMetrics(&lm)) && lm.height > 0.0f) {
                    measuredLineH = static_cast<int>(std::ceil(lm.height));
                }
                lineLayout->Release();
            }
        }
        if (hasAnyRawAnnotation &&
            SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                annFontDip, L"zh-HK", &annMeasureFmt)) && annMeasureFmt) {
            annMeasureFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }

    const int rowH = measuredLineH + ScaleByDpi(5, dpi);
    int measuredFooterLineH = static_cast<int>(std::ceil(footerFontDip * 1.36f));
    int measuredPageW = static_cast<int>(std::ceil(footerFontDip * 2.8f));
    if (m_data.pageCount > 1 && m_dwriteFactory) {
        IDWriteTextFormat* footerMeasureFmt = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                footerFontDip, L"en-US", &footerMeasureFmt)) && footerMeasureFmt) {
            footerMeasureFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            const size_t maxPageNum = (std::max)(m_data.currentPage + 1, m_data.pageCount);
            std::wstring pageSample = std::to_wstring(maxPageNum) + L"/" + std::to_wstring(m_data.pageCount);
            IDWriteTextLayout* pageLayout = nullptr;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    pageSample.c_str(), static_cast<UINT32>(pageSample.size()),
                    footerMeasureFmt, 2048.0f, 256.0f, &pageLayout)) && pageLayout) {
                DWRITE_TEXT_METRICS pm = {};
                if (SUCCEEDED(pageLayout->GetMetrics(&pm))) {
                    if (pm.height > 0.0f) {
                        measuredFooterLineH = static_cast<int>(std::ceil(pm.height));
                    }
                    if (pm.widthIncludingTrailingWhitespace > 0.0f) {
                        measuredPageW = static_cast<int>(std::ceil(pm.widthIncludingTrailingWhitespace));
                    }
                }
                pageLayout->Release();
            }
            footerMeasureFmt->Release();
        }
    }
    const int footerH = (m_data.pageCount > 1)
        ? (std::max)(ScaleByDpi(24, dpi), measuredFooterLineH + ScaleByDpi(7, dpi))
        : 0;
    const int footerNavW = (std::max)(ScaleByDpi(22, dpi), static_cast<int>(std::ceil(footerFontDip * 1.3f)));
    const int footerPageIndW = (std::max)(
        ScaleByDpi(38, dpi),
        (std::max)(static_cast<int>(std::ceil(footerFontDip * 2.8f)), measuredPageW + ScaleByDpi(6, dpi)));
    const int keyLeadPad = ScaleByDpi(6, dpi);
    const bool wideKey = HasWideSelectionKeys(m_data.selectionKeys);
    const int keyBoxW = wideKey
        ? (std::max)(ScaleByDpi(26, dpi), static_cast<int>(std::ceil(keyFontDip * 1.95f)))
        : (std::max)(ScaleByDpi(16, dpi), static_cast<int>(std::ceil(keyFontDip * 1.15f)));
    const int keyGap = ScaleByDpi(5, dpi);
    const int itemTrailPad = ScaleByDpi(8, dpi);

    auto measureTextWidthPx = [&](const std::wstring& s) -> int {
        if (m_dwriteFactory && measureFmt && !s.empty()) {
            IDWriteTextLayout* layout = nullptr;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    s.c_str(), static_cast<UINT32>(s.size()), measureFmt,
                    4096.0f, 256.0f, &layout)) && layout) {
                DWRITE_TEXT_METRICS metrics = {};
                HRESULT hr = layout->GetMetrics(&metrics);
                layout->Release();
                if (SUCCEEDED(hr) && metrics.widthIncludingTrailingWhitespace > 0.0f) {
                    return static_cast<int>(std::ceil(metrics.widthIncludingTrailingWhitespace));
                }
            }
        }
        return EstimateCandidateWidthFallback(s, fallbackGlyphPx);
    };

    auto measureAnnWidthPx = [&](const std::wstring& s) -> int {
        if (s.empty()) return 0;
        if (m_dwriteFactory && annMeasureFmt) {
            IDWriteTextLayout* layout = nullptr;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    s.c_str(), static_cast<UINT32>(s.size()), annMeasureFmt,
                    4096.0f, 256.0f, &layout)) && layout) {
                DWRITE_TEXT_METRICS metrics = {};
                HRESULT hr = layout->GetMetrics(&metrics);
                layout->Release();
                if (SUCCEEDED(hr) && metrics.widthIncludingTrailingWhitespace > 0.0f) {
                    return static_cast<int>(std::ceil(metrics.widthIncludingTrailingWhitespace));
                }
            }
        }
        return EstimateCandidateWidthFallback(s, fallbackAnnGlyphPx);
    };

    int headerLineH = 0;
    int headerTextW = 0;
    int headerBlockH = 0;
    if (!m_data.headerText.empty()) {
        headerLineH = static_cast<int>(std::ceil(headerFontDip * 1.28f));
        headerTextW = EstimateCandidateWidthFallback(m_data.headerText, static_cast<int>(std::ceil(headerFontDip)));
        if (m_dwriteFactory) {
            IDWriteTextFormat* headerMeasureFmt = nullptr;
            if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                    L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    headerFontDip, L"zh-HK", &headerMeasureFmt)) && headerMeasureFmt) {
                headerMeasureFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                IDWriteTextLayout* hLayout = nullptr;
                if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                        m_data.headerText.c_str(), static_cast<UINT32>(m_data.headerText.size()),
                        headerMeasureFmt, 4096.0f, 256.0f, &hLayout)) && hLayout) {
                    DWRITE_TEXT_METRICS hm = {};
                    if (SUCCEEDED(hLayout->GetMetrics(&hm))) {
                        if (hm.height > 0.0f) {
                            headerLineH = static_cast<int>(std::ceil(hm.height));
                        }
                        if (hm.widthIncludingTrailingWhitespace > 0.0f) {
                            headerTextW = static_cast<int>(std::ceil(hm.widthIncludingTrailingWhitespace));
                        }
                    }
                    hLayout->Release();
                }
                headerMeasureFmt->Release();
            }
        }
        headerBlockH = headerLineH + ScaleByDpi(7, dpi);
    }

    if (m_data.horizontal) {
        const int minPopupW = ScaleByDpi(96, dpi);
        const int maxPopupW = (std::max)(minPopupW, maxWorkWidth);
        const int maxContentRight = maxPopupW - pad;
        const int maxSingleItemW = (std::max)(ScaleByDpi(44, dpi), maxPopupW - pad * 2);
        const int gapX = ScaleByDpi(3, dpi);
        const int gapY = ScaleByDpi(3, dpi);

        const int annGapH = ScaleByDpi(5, dpi);
        int curX = pad;
        int curY = pad + headerBlockH;
        int maxRightSeen = (headerBlockH > 0) ? (pad + ScaleByDpi(12, dpi) + headerTextW) : pad;
        for (size_t i = 0; i < m_data.candidates.size(); ++i) {
            int rawTextW = measureTextWidthPx(m_data.candidates[i]);
            int textW = rawTextW + ScaleByDpi(2, dpi);
            int rawAnnW = 0;
            int annExtraW = 0;
            std::wstring formattedAnn;
            if (i < m_data.candidateAnnotations.size() && !m_data.candidateAnnotations[i].empty()) {
                formattedAnn = FormatCandidateAnnotationForMode(m_data.candidateAnnotations[i], true);
                if (!formattedAnn.empty()) {
                    rawAnnW = measureAnnWidthPx(formattedAnn);
                    annExtraW = annGapH + rawAnnW;
                }
            }
            m_itemMetrics.push_back(CachedItemMetrics{
                static_cast<float>(rawTextW),
                static_cast<float>(rawAnnW),
                std::move(formattedAnn),
            });
            int itemW = (std::min)(maxSingleItemW, (std::max)(ScaleByDpi(44, dpi), keyLeadPad + keyBoxW + keyGap + textW + annExtraW + itemTrailPad));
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
            const int navBlockW = footerNavW + gapX + footerPageIndW + footerNavW;
            if (curX > pad && curX + navBlockW > maxContentRight) {
                curY += rowH + gapY;
                int alignedLeft = (std::min)(maxContentRight - navBlockW, (std::max)(pad, maxRightSeen - navBlockW));
                curX = (std::max)(pad, alignedLeft);
            }
            m_prevPageRect = {curX, curY, curX + footerNavW, curY + rowH};
            int nextLeft = curX + footerNavW + gapX + footerPageIndW;
            m_nextPageRect = {nextLeft, curY, nextLeft + footerNavW, curY + rowH};
            maxRightSeen = (std::max)(maxRightSeen, static_cast<int>(m_nextPageRect.right));
        } else {
            m_prevPageRect = {};
            m_nextPageRect = {};
        }
        outWidth = (std::min)(maxPopupW, (std::max)(maxRightSeen + pad, minPopupW));
        if (headerBlockH > 0) {
            m_headerRect = {pad + ScaleByDpi(4, dpi), pad, outWidth - pad - ScaleByDpi(4, dpi), pad + headerLineH + ScaleByDpi(2, dpi)};
        }
        outHeight = curY + rowH + pad;
    } else {
        const int annGapV = ScaleByDpi(12, dpi);
        int maxTextW = fallbackGlyphPx;
        for (size_t i = 0; i < m_data.candidates.size(); ++i) {
            int rawTextW = measureTextWidthPx(m_data.candidates[i]);
            int rowW = rawTextW;
            int rawAnnW = 0;
            std::wstring formattedAnn;
            if (i < m_data.candidateAnnotations.size() && !m_data.candidateAnnotations[i].empty()) {
                formattedAnn = FormatCandidateAnnotationForMode(m_data.candidateAnnotations[i], false);
                if (!formattedAnn.empty()) {
                    rawAnnW = measureAnnWidthPx(formattedAnn);
                    rowW += annGapV + rawAnnW;
                }
            }
            m_itemMetrics.push_back(CachedItemMetrics{
                static_cast<float>(rawTextW),
                static_cast<float>(rawAnnW),
                std::move(formattedAnn),
            });
            maxTextW = (std::max)(maxTextW, rowW);
        }
        const int minFooterVertW = ScaleByDpi(10, dpi) + footerPageIndW + ScaleByDpi(4, dpi) +
                                   footerNavW * 2 + ScaleByDpi(3, dpi) + pad;
        const int minVertW = (m_data.pageCount > 1)
            ? (std::max)(ScaleByDpi(124, dpi), minFooterVertW)
            : ScaleByDpi(108, dpi);
        int contentW = pad * 2 + keyLeadPad + keyBoxW + keyGap + maxTextW + itemTrailPad + ScaleByDpi(4, dpi);
        if (headerBlockH > 0) {
            contentW = (std::max)(contentW, pad * 2 + ScaleByDpi(12, dpi) + headerTextW);
        }
        int maxVertW = (std::max)(minVertW,
                                  (std::min)(ScaleByDpi(640, dpi), maxWorkWidth - ScaleByDpi(24, dpi)));
        outWidth = (std::clamp)(contentW, minVertW, maxVertW);
        if (headerBlockH > 0) {
            m_headerRect = {pad + ScaleByDpi(4, dpi), pad, outWidth - pad - ScaleByDpi(4, dpi), pad + headerLineH + ScaleByDpi(2, dpi)};
        }

        int curY = pad + headerBlockH;
        for (size_t i = 0; i < m_data.candidates.size(); ++i) {
            RECT r = {pad, curY, outWidth - pad, curY + rowH};
            m_itemRects.push_back(r);
            curY += rowH + ScaleByDpi(1, dpi);
        }
        if (m_data.pageCount > 1) {
            int yTop = curY + ScaleByDpi(2, dpi);
            int yBot = yTop + footerH - ScaleByDpi(3, dpi);
            m_nextPageRect = {outWidth - pad - footerNavW, yTop, outWidth - pad, yBot};
            m_prevPageRect = {m_nextPageRect.left - footerNavW - ScaleByDpi(3, dpi), yTop, m_nextPageRect.left - ScaleByDpi(3, dpi), yBot};
            curY += footerH;
        } else {
            m_prevPageRect = {};
            m_nextPageRect = {};
        }
        outHeight = curY + pad;
    }

    if (measureFmt) {
        measureFmt->Release();
    }
    if (annMeasureFmt) {
        annMeasureFmt->Release();
    }
}

void CandidateWindow::configureForRenderAudit(const CandidateWindowData& data,
                                              UINT dpi,
                                              int maxWorkWidthPx,
                                              int& outWidthPx,
                                              int& outHeightPx) {
    m_data = data;
    m_hoverIndex = -1;
    computeLayout(dpi, maxWorkWidthPx, outWidthPx, outHeightPx);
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
    UINT dpi = GetWindowDpiSafe(m_hwnd, anchor, true);
    int maxWorkWidth = (m_data.maxWorkWidthPx > 0) ? m_data.maxWorkWidthPx : QueryMonitorWorkWidth(anchor);
    int w = 0, h = 0;
    computeLayout(dpi, maxWorkWidth, w, h);

    POINT pos = ClampPopupToMonitorWorkArea(caretRect, w, h, ScaleByDpi(6, dpi));
    UiPalette pal = ResolveUiPaletteWithCustomColors(
        m_data.themeMode, m_data.highlightColor, m_data.backgroundColor, m_data.textColor);
    m_hasNativeDwmBorder = ApplyWin11WindowChrome(m_hwnd, pal.isDark, &pal.border);

    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void CandidateWindow::hide() {
    if (m_mouseDown && m_hwnd && GetCapture() == m_hwnd) {
        ReleaseCapture();
    }
    m_mouseDown = false;
    m_dragging = false;
    m_trackingMouseLeave = false;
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

LRESULT CandidateWindow::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
            if (newDpi >= 72 && newDpi != m_layoutDpi && !m_data.candidates.empty()) {
                RECT curRc = {};
                GetWindowRect(hwnd, &curRc);
                const RECT* suggested = reinterpret_cast<const RECT*>(lp);
                int posX = suggested ? suggested->left : curRc.left;
                int posY = suggested ? suggested->top : curRc.top;
                int maxWorkW = (m_data.maxWorkWidthPx > 0)
                    ? m_data.maxWorkWidthPx
                    : QueryMonitorWorkWidth(POINT{posX, posY});
                int w = 0, h = 0;
                computeLayout(newDpi, maxWorkW, w, h);
                SetWindowPos(hwnd, HWND_TOPMOST, posX, posY, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_NCDESTROY:
            discardD2DResources();
            m_mouseDown = false;
            m_dragging = false;
            m_trackingMouseLeave = false;
            m_hoverIndex = -1;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (m_hwnd == hwnd) {
                m_hwnd = nullptr;
            }
            return 0;
        case WM_CAPTURECHANGED:
            m_mouseDown = false;
            m_dragging = false;
            return 0;
        case WM_LBUTTONDOWN: {
            m_mouseDown = true;
            m_dragging = false;
            m_dragStartScreen = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &m_dragStartScreen);
            RECT winRc = {};
            GetWindowRect(hwnd, &winRc);
            m_dragWinStart = {winRc.left, winRc.top};
            SetCapture(hwnd);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!m_trackingMouseLeave && hwnd) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) {
                    m_trackingMouseLeave = true;
                }
            }
            if (m_mouseDown) {
                POINT curScreen = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ClientToScreen(hwnd, &curScreen);
                int dx = curScreen.x - m_dragStartScreen.x;
                int dy = curScreen.y - m_dragStartScreen.y;
                if (!m_dragging && (std::abs(dx) >= kDragThresholdPx || std::abs(dy) >= kDragThresholdPx)) {
                    m_dragging = true;
                }
                if (m_dragging) {
                    RECT wr = {};
                    GetWindowRect(hwnd, &wr);
                    int winW = (std::max)(1, static_cast<int>(wr.right - wr.left));
                    int winH = (std::max)(1, static_cast<int>(wr.bottom - wr.top));
                    HMONITOR mon = MonitorFromPoint(curScreen, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi = {};
                    mi.cbSize = sizeof(mi);
                    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
                    if (mon && GetMonitorInfoW(mon, &mi) &&
                        mi.rcWork.right > mi.rcWork.left && mi.rcWork.bottom > mi.rcWork.top) {
                        work = mi.rcWork;
                    }
                    int maxX = (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - winW);
                    int maxY = (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - winH);
                    int nx = (std::clamp)(static_cast<int>(m_dragWinStart.x) + dx, static_cast<int>(work.left), maxX);
                    int ny = (std::clamp)(static_cast<int>(m_dragWinStart.y) + dy, static_cast<int>(work.top), maxY);
                    SetWindowPos(hwnd, HWND_TOPMOST,
                                 nx, ny,
                                 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
                    return 0;
                }
            }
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
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE: {
            m_trackingMouseLeave = false;
            if (m_hoverIndex != -1) {
                m_hoverIndex = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            const bool hadMouseDown = m_mouseDown;
            const bool wasDragging = m_dragging;
            m_mouseDown = false;
            m_dragging = false;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            if (!hadMouseDown || wasDragging) {
                return 0;
            }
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
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void CandidateWindow::render(HDC paintDc) {
    ensureD2DResources();
    if (!m_d2dFactory || !m_dwriteFactory || !m_hwnd) {
        return;
    }
    UINT dpi = (m_layoutDpi >= 72) ? m_layoutDpi : GetWindowDpiSafe(m_hwnd);
    m_presenter.present(
        m_hwnd,
        paintDc,
        m_d2dFactory,
        m_deviceLostDuringRender,
        [&](ID2D1RenderTarget* rt, float w, float h) {
            renderToTarget(rt, w, h, dpi, !m_hasNativeDwmBorder);
        });
}

void CandidateWindow::renderToTarget(ID2D1RenderTarget* rt,
                                     float w,
                                     float h,
                                     UINT dpi,
                                     bool drawFallbackBorder) {
    ensureD2DResources();
    m_lastRenderLayoutAllocCount = 0;
    if (!rt || !m_dwriteFactory) {
        return;
    }
    float scale = static_cast<float>(dpi) / 96.0f;

    UiPalette pal = ResolveUiPaletteWithCustomColors(
        m_data.themeMode, m_data.highlightColor, m_data.backgroundColor, m_data.textColor);
    rt->BeginDraw();
    rt->Clear(pal.background);

    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* highlightBrush = nullptr;
    ID2D1SolidColorBrush* liveHighlightBrush = nullptr;
    ID2D1SolidColorBrush* accentBrush = nullptr;
    ID2D1SolidColorBrush* keycapBgBrush = nullptr;
    ID2D1SolidColorBrush* keycapHiBgBrush = nullptr;
    ID2D1SolidColorBrush* keycapBorderBrush = nullptr;
    ID2D1SolidColorBrush* textBrush = nullptr;
    ID2D1SolidColorBrush* hiTextBrush = nullptr;
    ID2D1SolidColorBrush* hiAnnBrush = nullptr;
    ID2D1SolidColorBrush* keycapHiTextBrush = nullptr;
    ID2D1SolidColorBrush* secondaryBrush = nullptr;

    rt->CreateSolidColorBrush(pal.border, &borderBrush);
    rt->CreateSolidColorBrush(pal.highlightBg, &highlightBrush);
    D2D1_COLOR_F liveBg = pal.highlightBg;
    liveBg.a = pal.isDark ? 0.58f : 0.65f;
    rt->CreateSolidColorBrush(liveBg, &liveHighlightBrush);
    rt->CreateSolidColorBrush(pal.accent, &accentBrush);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.26f, 0.26f, 0.30f, 1.0f) : D2D1::ColorF(0.92f, 0.93f, 0.95f, 1.0f),
        &keycapBgBrush);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.94f, 0.91f, 0.98f, 0.95f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f),
        &keycapHiBgBrush);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.42f, 0.42f, 0.48f, 0.85f) : D2D1::ColorF(0.76f, 0.78f, 0.83f, 0.95f),
        &keycapBorderBrush);
    rt->CreateSolidColorBrush(pal.textPrimary, &textBrush);
    float hiLuma = 0.299f * pal.highlightBg.r + 0.587f * pal.highlightBg.g + 0.114f * pal.highlightBg.b;
    D2D1_COLOR_F hiTextCol = (m_data.inControl && hiLuma < 0.48f)
        ? D2D1::ColorF(0.98f, 0.98f, 1.0f, 1.0f)
        : pal.textPrimary;
    rt->CreateSolidColorBrush(hiTextCol, &hiTextBrush);
    D2D1_COLOR_F hiAnnCol = (m_data.inControl && hiLuma < 0.48f)
        ? D2D1::ColorF(0.86f, 0.89f, 0.98f, 1.0f)
        : pal.textSecondary;
    rt->CreateSolidColorBrush(hiAnnCol, &hiAnnBrush);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.18f, 0.10f, 0.32f, 1.0f) : pal.accent,
        &keycapHiTextBrush);
    rt->CreateSolidColorBrush(pal.textSecondary, &secondaryBrush);

    if (borderBrush && drawFallbackBorder) {
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), 6.0f * scale, 6.0f * scale),
            borderBrush, 1.0f);
    }

    const int clampedPt = (std::clamp)(m_data.fontSizePt, 11, 28);
    const float candFontDip = static_cast<float>(clampedPt) * (96.0f / 72.0f) * scale;
    const float keyFontDip = (std::max)(11.5f * scale, candFontDip * 0.74f);
    const float annFontDip = (std::max)(10.5f * scale, candFontDip * 0.68f);
    const float headerFontDip = (std::max)(11.5f * scale, candFontDip * 0.76f);
    const float footerFontDip = (std::max)(11.5f * scale, candFontDip * 0.62f);
    const float keyLeadPad = 6.0f * scale;
    const bool wideKey = HasWideSelectionKeys(m_data.selectionKeys);
    const float keyBoxW = wideKey
        ? (std::max)(26.0f * scale, std::ceil(keyFontDip * 1.95f))
        : (std::max)(16.0f * scale, std::ceil(keyFontDip * 1.15f));
    const float keyGap = 5.0f * scale;
    const bool useCachedMetrics =
        (dpi == m_layoutDpi) && (m_itemMetrics.size() == m_data.candidates.size());
    bool hasAnyAnnotation = false;
    if (useCachedMetrics) {
        for (const auto& m : m_itemMetrics) {
            if (!m.formattedAnn.empty()) {
                hasAnyAnnotation = true;
                break;
            }
        }
    } else {
        const size_t annScanLen = (std::min)(m_data.candidateAnnotations.size(), m_data.candidates.size());
        for (size_t i = 0; i < annScanLen; ++i) {
            if (!m_data.candidateAnnotations[i].empty()) {
                hasAnyAnnotation = true;
                break;
            }
        }
    }
    IDWriteTextFormat* candFmt = nullptr;
    IDWriteTextFormat* annFmt = nullptr;
    IDWriteTextFormat* keyFmt = nullptr;
    IDWriteTextFormat* footerFmt = nullptr;
    m_dwriteFactory->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, candFontDip, L"zh-HK", &candFmt);
    if (hasAnyAnnotation) {
        m_dwriteFactory->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, annFontDip, L"zh-HK", &annFmt);
    }
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, keyFontDip, L"en-US", &keyFmt);
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, footerFontDip, L"en-US", &footerFmt);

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
    if (annFmt) {
        annFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        annFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        annFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* annEllipsis = nullptr;
        DWRITE_TRIMMING annTrim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(annFmt, &annEllipsis)) && annEllipsis) {
            annFmt->SetTrimming(&annTrim, annEllipsis);
            annEllipsis->Release();
        } else {
            annFmt->SetTrimming(&annTrim, nullptr);
        }
    }
    if (keyFmt) {
        keyFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        keyFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (footerFmt) {
        footerFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        footerFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (!m_data.headerText.empty() && m_headerRect.bottom > m_headerRect.top && textBrush) {
        IDWriteTextFormat* headerFmt = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateTextFormat(
                L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                headerFontDip, L"zh-HK", &headerFmt)) && headerFmt) {
            headerFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            headerFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            IDWriteInlineObject* hEllipsis = nullptr;
            DWRITE_TRIMMING hTrim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(headerFmt, &hEllipsis)) && hEllipsis) {
                headerFmt->SetTrimming(&hTrim, hEllipsis);
                hEllipsis->Release();
            } else {
                headerFmt->SetTrimming(&hTrim, nullptr);
            }
            D2D1_RECT_F hr = D2D1::RectF(
                static_cast<float>(m_headerRect.left),
                static_cast<float>(m_headerRect.top),
                static_cast<float>(m_headerRect.right),
                static_cast<float>(m_headerRect.bottom));
            ID2D1SolidColorBrush* hFg = pal.isDark ? textBrush : (accentBrush ? accentBrush : textBrush);
            rt->DrawTextW(m_data.headerText.c_str(),
                          static_cast<UINT32>(m_data.headerText.size()),
                          headerFmt, hr, hFg);
            headerFmt->Release();
        }
        if (borderBrush) {
            const float divY = static_cast<float>(m_headerRect.bottom) + 2.0f * scale;
            rt->DrawLine(D2D1::Point2F(5.0f * scale, divY),
                         D2D1::Point2F(w - 5.0f * scale, divY),
                         borderBrush, 1.0f);
        }
    }

    static constexpr wchar_t kDefaultSelKeys[10] = {L'1', L'2', L'3', L'4', L'5', L'6', L'7', L'8', L'9', L'0'};
    for (size_t i = 0; i < m_itemRects.size() && i < m_data.candidates.size(); ++i) {
        const RECT& ir = m_itemRects[i];
        D2D1_RECT_F rf = D2D1::RectF(static_cast<float>(ir.left), static_cast<float>(ir.top),
                                     static_cast<float>(ir.right), static_cast<float>(ir.bottom));
        bool isHighlighted = (i == m_data.highlightedIndex) || (static_cast<int>(i) == m_hoverIndex);
        if (isHighlighted) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rf, 5.0f * scale, 5.0f * scale);
            ID2D1SolidColorBrush* fillBr = m_data.inControl ? highlightBrush : liveHighlightBrush;
            if (fillBr) {
                rt->FillRoundedRectangle(rr, fillBr);
            }
            if (!m_data.inControl && accentBrush) {
                D2D1_ROUNDED_RECT accentBar = D2D1::RoundedRect(
                    D2D1::RectF(rf.left + 1.5f * scale, rf.top + 3.0f * scale,
                                rf.left + 3.5f * scale, rf.bottom - 3.0f * scale),
                    1.0f * scale, 1.0f * scale);
                rt->FillRoundedRectangle(accentBar, accentBrush);
            }
        }

        wchar_t keyCh = (i < m_data.selectionKeys.size()) ? m_data.selectionKeys[i] : kDefaultSelKeys[i % 10];
        std::wstring keyStr = FormatSelectionKeyLabel(keyCh);
        D2D1_RECT_F kr = D2D1::RectF(rf.left + keyLeadPad, rf.top, rf.left + keyLeadPad + keyBoxW, rf.bottom);
        if (keyCh != L'\u00B7') {
            float badgePadY = (std::max)(2.0f * scale, (rf.bottom - rf.top - keyFontDip * 1.25f) * 0.5f);
            D2D1_ROUNDED_RECT krr = D2D1::RoundedRect(
                D2D1::RectF(kr.left, rf.top + badgePadY, kr.right, rf.bottom - badgePadY),
                3.0f * scale, 3.0f * scale);
            ID2D1SolidColorBrush* kFill = (isHighlighted && m_data.inControl) ? keycapHiBgBrush : keycapBgBrush;
            if (kFill) {
                rt->FillRoundedRectangle(krr, kFill);
            }
            if (keycapBorderBrush && !(isHighlighted && m_data.inControl)) {
                rt->DrawRoundedRectangle(krr, keycapBorderBrush, 0.85f);
            }
        }
        if (keyFmt && textBrush && secondaryBrush) {
            ID2D1SolidColorBrush* kFg = (isHighlighted && m_data.inControl && keyCh != L'\u00B7' && keycapHiTextBrush)
                ? keycapHiTextBrush
                : (isHighlighted ? hiTextBrush : secondaryBrush);
            rt->DrawTextW(keyStr.c_str(), static_cast<UINT32>(keyStr.size()), keyFmt, kr, kFg ? kFg : textBrush);
        }

        if (candFmt && textBrush) {
            const float textLeft = kr.right + keyGap;
            const float textRightMax = rf.right - 7.0f * scale;
            std::wstring fallbackAnnText;
            const std::wstring* annTextPtr = nullptr;
            if (useCachedMetrics) {
                annTextPtr = &m_itemMetrics[i].formattedAnn;
            } else if (i < m_data.candidateAnnotations.size() && !m_data.candidateAnnotations[i].empty()) {
                fallbackAnnText = FormatCandidateAnnotationForMode(m_data.candidateAnnotations[i], m_data.horizontal);
                annTextPtr = &fallbackAnnText;
            }
            float candRight = textRightMax;
            if (annTextPtr && !annTextPtr->empty() && annFmt && secondaryBrush) {
                float annW = 0.0f;
                float candW = 0.0f;
                if (useCachedMetrics) {
                    annW = m_itemMetrics[i].annWidthPx;
                    candW = m_itemMetrics[i].candWidthPx;
                } else {
                    annW = static_cast<float>(EstimateCandidateWidthFallback(*annTextPtr, static_cast<int>(std::ceil(annFontDip))));
                    IDWriteTextLayout* annLayout = nullptr;
                    ++m_lastRenderLayoutAllocCount;
                    if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                            annTextPtr->c_str(), static_cast<UINT32>(annTextPtr->size()), annFmt,
                            4096.0f, 256.0f, &annLayout)) && annLayout) {
                        DWRITE_TEXT_METRICS am = {};
                        if (SUCCEEDED(annLayout->GetMetrics(&am)) && am.widthIncludingTrailingWhitespace > 0.0f) {
                            annW = std::ceil(am.widthIncludingTrailingWhitespace);
                        }
                        annLayout->Release();
                    }
                    candW = static_cast<float>(EstimateCandidateWidthFallback(
                        m_data.candidates[i], static_cast<int>(std::ceil(candFontDip))));
                    IDWriteTextLayout* candLayout = nullptr;
                    ++m_lastRenderLayoutAllocCount;
                    if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                            m_data.candidates[i].c_str(), static_cast<UINT32>(m_data.candidates[i].size()),
                            candFmt, 4096.0f, 256.0f, &candLayout)) && candLayout) {
                        DWRITE_TEXT_METRICS cm = {};
                        if (SUCCEEDED(candLayout->GetMetrics(&cm)) && cm.widthIncludingTrailingWhitespace > 0.0f) {
                            candW = std::ceil(cm.widthIncludingTrailingWhitespace);
                        }
                        candLayout->Release();
                    }
                }
                const float annGapPx = (m_data.horizontal ? 4.0f : 10.0f) * scale;
                const float availW = (std::max)(0.0f, textRightMax - textLeft);
                const float minCandReserve = (std::min)(candW + 2.0f * scale, availW * 0.55f);
                const float maxAnnW = (std::max)(availW * 0.45f, availW - minCandReserve - annGapPx);
                const float drawnAnnW = (std::min)(annW + 2.0f * scale, maxAnnW);
                if (drawnAnnW > 8.0f * scale && (availW - drawnAnnW - annGapPx) >= candFontDip * 0.9f) {
                    const float annLeft = textRightMax - drawnAnnW;
                    candRight = annLeft - annGapPx;
                    D2D1_RECT_F ar = D2D1::RectF(annLeft, rf.top, textRightMax, rf.bottom);
                    ID2D1SolidColorBrush* aBr = (isHighlighted && hiAnnBrush) ? hiAnnBrush : secondaryBrush;
                    rt->DrawTextW(annTextPtr->c_str(), static_cast<UINT32>(annTextPtr->size()), annFmt, ar, aBr);
                }
            }
            D2D1_RECT_F tr = D2D1::RectF(textLeft, rf.top, candRight, rf.bottom);
            rt->DrawTextW(m_data.candidates[i].c_str(),
                          static_cast<UINT32>(m_data.candidates[i].size()),
                          candFmt, tr, (isHighlighted && hiTextBrush) ? hiTextBrush : textBrush);
        }
    }

    if (m_data.pageCount > 1 && footerFmt && secondaryBrush) {
        std::wstring pageText = m_data.horizontal
            ? (std::to_wstring(m_data.currentPage + 1) + L"/" + std::to_wstring(m_data.pageCount))
            : (L"(" + std::to_wstring(m_data.currentPage + 1) + L"/" + std::to_wstring(m_data.pageCount) + L")");
        if (m_data.horizontal) {
            D2D1_RECT_F pr = D2D1::RectF(static_cast<float>(m_prevPageRect.right), static_cast<float>(m_prevPageRect.top),
                                         static_cast<float>(m_nextPageRect.left), static_cast<float>(m_prevPageRect.bottom));
            footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            rt->DrawTextW(pageText.c_str(), static_cast<UINT32>(pageText.size()), footerFmt, pr, secondaryBrush);
        } else {
            D2D1_RECT_F pr = D2D1::RectF(10.0f * scale, static_cast<float>(m_prevPageRect.top),
                                         static_cast<float>(m_prevPageRect.left) - 4.0f * scale, static_cast<float>(m_prevPageRect.bottom));
            footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            rt->DrawTextW(pageText.c_str(), static_cast<UINT32>(pageText.size()), footerFmt, pr, secondaryBrush);
        }

        footerFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        D2D1_RECT_F prevR = D2D1::RectF(static_cast<float>(m_prevPageRect.left), static_cast<float>(m_prevPageRect.top),
                                        static_cast<float>(m_prevPageRect.right), static_cast<float>(m_prevPageRect.bottom));
        D2D1_RECT_F nextR = D2D1::RectF(static_cast<float>(m_nextPageRect.left), static_cast<float>(m_nextPageRect.top),
                                        static_cast<float>(m_nextPageRect.right), static_cast<float>(m_nextPageRect.bottom));
        const wchar_t* prevGlyph = m_data.horizontal ? L"\u25C0" : L"\u25B2";
        const wchar_t* nextGlyph = m_data.horizontal ? L"\u25B6" : L"\u25BC";
        rt->DrawTextW(prevGlyph, 1, footerFmt, prevR, secondaryBrush);
        rt->DrawTextW(nextGlyph, 1, footerFmt, nextR, secondaryBrush);
    }

    if (candFmt) candFmt->Release();
    if (annFmt) annFmt->Release();
    if (keyFmt) keyFmt->Release();
    if (footerFmt) footerFmt->Release();
    if (borderBrush) borderBrush->Release();
    if (highlightBrush) highlightBrush->Release();
    if (liveHighlightBrush) liveHighlightBrush->Release();
    if (accentBrush) accentBrush->Release();
    if (keycapBgBrush) keycapBgBrush->Release();
    if (keycapHiBgBrush) keycapHiBgBrush->Release();
    if (keycapBorderBrush) keycapBorderBrush->Release();
    if (textBrush) textBrush->Release();
    if (hiTextBrush) hiTextBrush->Release();
    if (hiAnnBrush) hiAnnBrush->Release();
    if (keycapHiTextBrush) keycapHiTextBrush->Release();
    if (secondaryBrush) secondaryBrush->Release();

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

} // namespace KeyKeyWin
