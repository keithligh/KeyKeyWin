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

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void computeLayout(UINT dpi);
    void render();
    void ensureD2DResources();
    void discardD2DResources();

    HWND m_hwnd = nullptr;
    std::vector<KeyKeySymbolCategory> m_categories;
    size_t m_selectedCategory = 0;
    std::string m_themeMode = "Auto";
    std::vector<RECT> m_tabRects;
    std::vector<RECT> m_itemRects;
    RECT m_closeRect = {};
    int m_hoverItem = -1;
    SymbolSelectedCallback m_onSelected;

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    ID2D1HwndRenderTarget* m_renderTarget = nullptr;
};

} // namespace KeyKeyWin
