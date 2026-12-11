//
// CandidateWindow.h
// Per-Monitor DPI-aware Windows 11 Direct2D/DirectWrite candidate list popup (Vertical & Horizontal).
//

#pragma once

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
};

class CandidateWindow {
public:
    using CandidateClickCallback = std::function<void(size_t pageLocalIndex)>;
    using PageChangeCallback = std::function<void(bool nextPage)>;

    CandidateWindow();
    ~CandidateWindow();

    bool ensureCreated(HINSTANCE hInst);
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

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void computeLayout(UINT dpi, int maxWorkWidth, int& outWidth, int& outHeight);
    void render();
    void ensureD2DResources();
    void discardD2DResources();

    HWND m_hwnd = nullptr;
    CandidateWindowData m_data;
    std::vector<RECT> m_itemRects;
    RECT m_prevPageRect = {};
    RECT m_nextPageRect = {};
    int m_hoverIndex = -1;

    CandidateClickCallback m_onClick;
    PageChangeCallback m_onPage;

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    ID2D1HwndRenderTarget* m_renderTarget = nullptr;
};

} // namespace KeyKeyWin
