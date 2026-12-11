//
// SymbolWindow.h
// Non-activating Windows 11 symbol, punctuation, and canned-message picker popup.
//

#pragma once

#include "../Core/KeyKeyEngine.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <string>
#include <vector>

namespace KeyKeyWin {

class SymbolWindow {
public:
    using SymbolSelectedCallback = std::function<void(const std::wstring& symbol)>;

    SymbolWindow();
    ~SymbolWindow();

    bool ensureCreated(HINSTANCE hInst);
    void destroy();

    void setOnSymbolSelected(SymbolSelectedCallback cb);
    void show(const std::vector<KeyKeySymbolCategory>& categories,
              const RECT& anchorRect,
              const std::string& themeMode);
    void hide();
    bool isVisible() const;
    HWND hwnd() const { return m_hwnd; }
    bool getRenderTargetDpi(float& dpiX, float& dpiY) const;
    size_t selectedCategory() const { return m_selectedCategory; }
    size_t tabPageOffset() const { return m_tabPageOffset; }
    const std::vector<size_t>& visibleTabCategories() const { return m_visibleTabCategories; }
    const std::vector<RECT>& tabRects() const { return m_tabRects; }
    const std::vector<RECT>& itemRects() const { return m_itemRects; }
    RECT prevTabPageRect() const { return m_prevTabPageRect; }
    RECT nextTabPageRect() const { return m_nextTabPageRect; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void computeLayout(UINT dpi, bool ensureSelectedTabVisible = false);
    void render();
    void ensureD2DResources();
    void discardD2DResources();

    HWND m_hwnd = nullptr;
    std::vector<KeyKeySymbolCategory> m_categories;
    size_t m_selectedCategory = 0;
    size_t m_tabPageOffset = 0;
    size_t m_tabsPerPage = 1;
    std::string m_themeMode = "Auto";
    std::vector<RECT> m_tabRects;
    std::vector<size_t> m_visibleTabCategories;
    std::vector<RECT> m_itemRects;
    RECT m_prevTabPageRect = {};
    RECT m_nextTabPageRect = {};
    RECT m_closeRect = {};
    int m_hoverItem = -1;
    SymbolSelectedCallback m_onSelected;

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    ID2D1HwndRenderTarget* m_renderTarget = nullptr;
};

} // namespace KeyKeyWin
