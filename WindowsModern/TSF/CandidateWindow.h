//
// CandidateWindow.h
// Per-Monitor DPI-aware Windows 11 Direct2D/DirectWrite candidate list popup (Vertical & Horizontal).
//

#pragma once

#include "ThemeHelper.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <string>
#include <vector>

namespace KeyKeyWin {

struct CandidateWindowData {
    std::vector<std::wstring> candidates;
    std::vector<wchar_t> selectionKeys;
    size_t highlightedIndex = 0;
    size_t currentPage = 0;
    size_t pageCount = 1;
    bool horizontal = false;
    int fontSizePt = 14;
    int maxWorkWidthPx = 0; // 0 = use monitor work-area width
    std::string themeMode = "Auto";
    bool inControl = true;
    std::string highlightColor;
    std::string backgroundColor;
    std::string textColor;
    std::wstring headerText;
    std::vector<std::wstring> candidateAnnotations;
};

class CandidateWindow {
public:
    using CandidateClickCallback = std::function<void(size_t pageLocalIndex)>;
    using PageChangeCallback = std::function<void(bool nextPage)>;

    CandidateWindow();
    ~CandidateWindow();

    bool ensureCreated(HINSTANCE hInst, HWND ownerHwnd = nullptr);
    void destroy();

    void setCallbacks(CandidateClickCallback onClick, PageChangeCallback onPage);
    void updateAndShow(const CandidateWindowData& data, const RECT& caretRect);
    void hide();
    bool isVisible() const;
    HWND hwnd() const { return m_hwnd; }
    bool getRenderTargetDpi(float& dpiX, float& dpiY) const;
    const std::vector<RECT>& itemRects() const { return m_itemRects; }
    RECT prevPageRect() const { return m_prevPageRect; }
    RECT nextPageRect() const { return m_nextPageRect; }
    RECT headerRect() const { return m_headerRect; }
    int hoverIndex() const { return m_hoverIndex; }
    void forceRecreateTargetOnceForTest() { m_forceRecreateTargetOnceForTest = true; }
    bool hasRenderTargetForTest() const { return m_presenter.hasTarget(); }
    UINT layoutDpiForTest() const { return m_layoutDpi; }
    size_t cachedItemMetricsCountForTest() const { return m_itemMetrics.size(); }
    std::wstring cachedFormattedAnnotationForTest(size_t idx) const {
        return (idx < m_itemMetrics.size()) ? m_itemMetrics[idx].formattedAnn : L"";
    }
    size_t lastRenderLayoutAllocCountForTest() const { return m_lastRenderLayoutAllocCount; }
    void clearCachedItemMetricsForTest() { m_itemMetrics.clear(); }
    void configureForRenderAudit(const CandidateWindowData& data,
                                 UINT dpi,
                                 int maxWorkWidthPx,
                                 int& outWidthPx,
                                 int& outHeightPx);
    void renderToTarget(ID2D1RenderTarget* rt,
                        float widthPx,
                        float heightPx,
                        UINT dpi,
                        bool drawFallbackBorder);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void computeLayout(UINT dpi, int maxWorkWidth, int& outWidth, int& outHeight);
    void render(HDC paintDc = nullptr);
    void ensureD2DResources();
    void discardD2DResources();

    struct CachedItemMetrics {
        float candWidthPx = 0.0f;
        float annWidthPx = 0.0f;
        std::wstring formattedAnn;
    };

    HWND m_hwnd = nullptr;
    bool m_creatingHwnd = false;
    CandidateWindowData m_data;
    std::vector<RECT> m_itemRects;
    std::vector<CachedItemMetrics> m_itemMetrics;
    size_t m_lastRenderLayoutAllocCount = 0;
    RECT m_prevPageRect = {};
    RECT m_nextPageRect = {};
    RECT m_headerRect = {};
    int m_hoverIndex = -1;
    UINT m_layoutDpi = 96;
    bool m_hasNativeDwmBorder = false;
    bool m_mouseDown = false;
    bool m_dragging = false;
    bool m_trackingMouseLeave = false;
    bool m_deviceLostDuringRender = false;
    bool m_forceRecreateTargetOnceForTest = false;
    POINT m_dragStartScreen = {};
    POINT m_dragWinStart = {};

    CandidateClickCallback m_onClick;
    PageChangeCallback m_onPage;

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    PopupD2DPresenter m_presenter;
};

} // namespace KeyKeyWin
