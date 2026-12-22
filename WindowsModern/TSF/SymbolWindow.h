//
// SymbolWindow.h
// Non-activating Per-Monitor DPI V2 Direct2D/DirectWrite persistent Symbol & Canned-Message tool window
// (`BISymbolForm` + `BISmileyPanel` parity: full-width 18-category dropdown, 10x4 symbol grid,
// scrollable Emoji/User Defined list with Send & Edit, and multi-click persistence).
//

#pragma once

#include "ThemeHelper.h"
#include "UiTypes.h"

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
    using CategoryChangedCallback = std::function<void(size_t categoryIndex)>;
    using SimpleCallback = std::function<void()>;
    using DropdownMenuRunner = std::function<UINT(HMENU hMenu, POINT screenAnchor)>;

    SymbolWindow();
    ~SymbolWindow();

    SymbolWindow(const SymbolWindow&) = delete;
    SymbolWindow& operator=(const SymbolWindow&) = delete;

    bool ensureCreated(HINSTANCE hInst, HWND ownerHwnd = nullptr);
    void destroy();

    void setOnSymbolSelected(SymbolSelectedCallback cb);
    void setOnCategoryChanged(CategoryChangedCallback cb);
    void setOnEditSnippets(SimpleCallback cb);
    void setOnCloseRequested(SimpleCallback cb);
    void setDropdownMenuRunner(DropdownMenuRunner runner);
    void setInDropdownMenu(bool inMenu) { m_inDropdownMenu = inMenu; }
    bool isInDropdownMenu() const { return m_inDropdownMenu; }
    void forceRecreateTargetOnceForTest() { m_forceRecreateTargetOnceForTest = true; }
    bool hasRenderTargetForTest() const { return m_presenter.hasTarget(); }
    UINT layoutDpiForTest() const { return m_layoutDpi; }
    void triggerCategoryDropdownForTest() { showCategoryDropdownMenu(); }

    void show(const std::vector<KeyKeySymbolCategory>& categories,
              const RECT& anchorRect,
              const std::string& themeMode,
              const std::string& uiLanguage = "zh_HK",
              size_t initialCategory = 0);
    void hide();
    bool isVisible() const;
    void moveByDelta(int dx, int dy);
    bool isDockedToBar() const { return !m_userDragged; }

    static bool isNavigationKey(UINT vk, bool ctrlDown, bool altDown, bool winDown);
    bool handleNavigationKey(UINT vk, bool shiftDown, std::wstring& outSelectedSymbol, bool altDown = false);

    HMENU buildCategoryPopupMenu() const;
    void selectCategory(size_t index, bool notify);

    HWND hwnd() const { return m_hwnd; }
    bool getRenderTargetDpi(float& dpiX, float& dpiY) const;
    size_t selectedCategory() const { return m_selectedCategory; }
    int selectedSlot() const { return m_selectedSlot; }
    size_t itemPageOffset() const { return m_itemPageOffset; }
    size_t itemsPerPage() const { return m_itemsPerPage; }
    const std::vector<size_t>& visibleItemIndices() const { return m_visibleItemIndices; }
    const std::vector<RECT>& itemRects() const { return m_itemRects; }
    RECT categoryDropdownRect() const { return m_dropdownRect; }
    RECT prevItemPageRect() const { return m_prevItemPageRect; }
    RECT nextItemPageRect() const { return m_nextItemPageRect; }
    RECT sendButtonRect() const { return m_sendBtnRect; }
    RECT editButtonRect() const { return m_editBtnRect; }
    RECT closeRect() const { return m_closeRect; }

    void configureForRenderAudit(const std::vector<KeyKeySymbolCategory>& categories,
                                 size_t selectedCategory,
                                 int selectedSlot,
                                 const std::string& themeMode,
                                 UINT dpi,
                                 int& outWidthPx,
                                 int& outHeightPx,
                                 const std::string& uiLanguage = "zh_HK");
    void renderToTarget(ID2D1RenderTarget* rt,
                        float widthPx,
                        float heightPx,
                        UINT dpi,
                        bool drawFallbackBorder);

private:
    enum class HoverControl {
        None,
        Dropdown,
        Close,
        PrevItem,
        NextItem,
        SendBtn,
        EditBtn,
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void computePreferredSize(UINT dpi, int& outW, int& outH) const;
    void computeLayout(UINT dpi);
    void computeLayoutForSize(int clientW, int clientH, UINT dpi);
    void showCategoryDropdownMenu();
    void hitTestPoint(POINT pt, HoverControl& outCtrl, int& outItem) const;
    void beginPointerPress(HWND hwnd, POINT pt);
    void cancelPointerPress();
    void emitSelectedSymbol(size_t itemIdx);
    void render(HDC paintDc = nullptr);
    void ensureD2DResources();
    void discardD2DResources();

    HWND m_hwnd = nullptr;
    bool m_creatingHwnd = false;
    std::vector<KeyKeySymbolCategory> m_categories;
    size_t m_selectedCategory = 0;
    size_t m_itemPageOffset = 0;
    size_t m_itemsPerPage = 40;
    std::string m_themeMode = "Auto";
    std::string m_uiLanguage = "zh_HK";

    std::vector<RECT> m_itemRects;
    std::vector<size_t> m_visibleItemIndices;
    RECT m_dropdownRect = {};
    RECT m_prevItemPageRect = {};
    RECT m_nextItemPageRect = {};
    RECT m_itemPageLabelRect = {};
    RECT m_sendBtnRect = {};
    RECT m_editBtnRect = {};
    RECT m_closeRect = {};

    int m_hoverItem = -1;
    HoverControl m_hoverControl = HoverControl::None;
    int m_selectedSlot = 0;
    UINT m_layoutDpi = 96;
    bool m_hasNativeDwmBorder = false;
    bool m_mouseDown = false;
    HoverControl m_pressedControl = HoverControl::None;
    int m_pressedItem = -1;
    bool m_dragging = false;
    bool m_userDragged = false;
    bool m_inDropdownMenu = false;
    bool m_trackingMouseLeave = false;
    bool m_deviceLostDuringRender = false;
    bool m_forceRecreateTargetOnceForTest = false;
    POINT m_dragStartScreen = {};
    POINT m_dragWinStart = {};

    SymbolSelectedCallback m_onSelected;
    CategoryChangedCallback m_onCategoryChanged;
    SimpleCallback m_onEditSnippets;
    SimpleCallback m_onCloseRequested;
    DropdownMenuRunner m_dropdownRunner;

    ID2D1Factory* m_d2dFactory = nullptr;
    IDWriteFactory* m_dwriteFactory = nullptr;
    PopupD2DPresenter m_presenter;
};

} // namespace KeyKeyWin
