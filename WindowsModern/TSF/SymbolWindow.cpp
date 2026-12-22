//
// SymbolWindow.cpp
// Non-activating Per-Monitor DPI V2 Direct2D/DirectWrite persistent Symbol & Canned-Message tool window
// (`BISymbolForm` + `BISmileyPanel` parity).
//

#include "SymbolWindow.h"
#include "ThemeHelper.h"

#include <windowsx.h>
#include <algorithm>
#include <cstdlib>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kSymbolClassName = L"KeyKeyWinSymbolWindowClass";
constexpr int kGridCols = 10;
constexpr int kGridRows = 4;
constexpr int kGridPageSize = kGridCols * kGridRows; // 40 items per page (10x4 matching Screenshot 7)
constexpr int kListRows = 7;

std::wstring PickLoc(const std::string& lang, const wchar_t* hk, const wchar_t* cn, const wchar_t* en) {
    if (IsEnglishUiLocaleTagInline(lang)) return en;
    if (IsSimplifiedChineseUiLocaleTagInline(lang)) return cn;
    return hk;
}

} // namespace

SymbolWindow::SymbolWindow() = default;

SymbolWindow::~SymbolWindow() {
    destroy();
}

bool SymbolWindow::ensureCreated(HINSTANCE hInst, HWND ownerHwnd) {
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
        m_pressedInteractive = false;
        m_dragging = false;
        m_trackingMouseLeave = false;
        m_inDropdownMenu = false;
        m_hoverItem = -1;
        m_hoverControl = HoverControl::None;
    }
    if (!hInst) {
        hInst = GetModuleHandleW(nullptr);
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    if (!GetClassInfoExW(hInst, kSymbolClassName, &wc)) {
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS | CS_DROPSHADOW;
        wc.lpfnWndProc = &SymbolWindow::WndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kSymbolClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    HWND createdHwnd = CreateOwnedTopmostPopupWindow(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kSymbolClassName,
        L"",
        WS_POPUP,
        0, 0, 1, 1,
        ownerHwnd, hInst, this);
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
        HWND hwnd = m_hwnd;
        m_hwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }
        DestroyWindow(hwnd);
    }
    m_mouseDown = false;
    m_pressedInteractive = false;
    m_dragging = false;
    m_trackingMouseLeave = false;
    m_inDropdownMenu = false;
}

void SymbolWindow::setOnSymbolSelected(SymbolSelectedCallback cb) {
    m_onSelected = std::move(cb);
}

void SymbolWindow::setOnCategoryChanged(CategoryChangedCallback cb) {
    m_onCategoryChanged = std::move(cb);
}

void SymbolWindow::setOnEditSnippets(SimpleCallback cb) {
    m_onEditSnippets = std::move(cb);
}

void SymbolWindow::setOnCloseRequested(SimpleCallback cb) {
    m_onCloseRequested = std::move(cb);
}

void SymbolWindow::setDropdownMenuRunner(DropdownMenuRunner runner) {
    m_dropdownRunner = std::move(runner);
}

void SymbolWindow::ensureD2DResources() {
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

void SymbolWindow::discardD2DResources() {
    m_presenter.discard();
}

bool SymbolWindow::getRenderTargetDpi(float& dpiX, float& dpiY) const {
    return m_presenter.getDpi(dpiX, dpiY);
}

void SymbolWindow::computePreferredSize(UINT dpi, int& outW, int& outH) const {
    const UINT d = (dpi >= 72) ? dpi : 96;
    const bool isButtonCat = (m_selectedCategory < m_categories.size())
        ? m_categories[m_selectedCategory].isButtonList
        : true;
    const size_t totalItems = (m_selectedCategory < m_categories.size())
        ? m_categories[m_selectedCategory].items.size()
        : 0;

    outW = ScaleByDpi(296, d);
    if (isButtonCat) {
        const bool hasPager = (totalItems > static_cast<size_t>(kGridPageSize));
        outH = ScaleByDpi(hasPager ? 222 : 196, d);
    } else {
        outH = ScaleByDpi(278, d);
    }
}

void SymbolWindow::computeLayout(UINT dpi) {
    if (!m_hwnd) return;
    RECT rc = {};
    GetClientRect(m_hwnd, &rc);
    computeLayoutForSize(rc.right - rc.left, rc.bottom - rc.top, dpi);
}

void SymbolWindow::computeLayoutForSize(int clientW, int clientH, UINT dpi) {
    m_layoutDpi = (dpi >= 72) ? dpi : 96;
    m_itemRects.clear();
    m_visibleItemIndices.clear();
    m_prevItemPageRect = {};
    m_nextItemPageRect = {};
    m_itemPageLabelRect = {};
    m_sendBtnRect = {};
    m_editBtnRect = {};

    const int pad = ScaleByDpi(8, m_layoutDpi);
    const int headerH = ScaleByDpi(22, m_layoutDpi);
    const int closeSz = ScaleByDpi(20, m_layoutDpi);
    const int dropH = ScaleByDpi(26, m_layoutDpi);
    const int gap = ScaleByDpi(4, m_layoutDpi);

    m_closeRect = RECT{
        clientW - pad - closeSz,
        pad + (headerH - closeSz) / 2,
        clientW - pad,
        pad + (headerH - closeSz) / 2 + closeSz
    };

    const int dropTop = pad + headerH + ScaleByDpi(3, m_layoutDpi);
    m_dropdownRect = RECT{pad, dropTop, clientW - pad, dropTop + dropH};

    if (m_selectedCategory >= m_categories.size()) {
        m_selectedCategory = 0;
    }
    if (m_categories.empty()) {
        m_itemsPerPage = 1;
        m_itemPageOffset = 0;
        m_selectedSlot = -1;
        return;
    }

    const auto& cat = m_categories[m_selectedCategory];
    const int contentTop = m_dropdownRect.bottom + ScaleByDpi(6, m_layoutDpi);
    const int availW = (std::max)(ScaleByDpi(120, m_layoutDpi), clientW - pad * 2);

    if (cat.isButtonList) {
        m_itemsPerPage = static_cast<size_t>(kGridPageSize);
        const bool hasPager = cat.items.size() > m_itemsPerPage;
        const int footerH = hasPager ? ScaleByDpi(24, m_layoutDpi) : 0;
        const int gridBottom = clientH - pad - footerH;
        const int cellGap = ScaleByDpi(3, m_layoutDpi);
        const int cellW = (std::max)(ScaleByDpi(20, m_layoutDpi), (availW - cellGap * (kGridCols - 1)) / kGridCols);
        const int availGridH = (std::max)(ScaleByDpi(80, m_layoutDpi), gridBottom - contentTop);
        const int cellH = (std::max)(ScaleByDpi(22, m_layoutDpi), (availGridH - cellGap * (kGridRows - 1)) / kGridRows);

        if (m_itemPageOffset >= cat.items.size()) {
            m_itemPageOffset = 0;
        }
        m_itemPageOffset = (m_itemPageOffset / m_itemsPerPage) * m_itemsPerPage;

        const size_t endIdx = (std::min)(cat.items.size(), m_itemPageOffset + m_itemsPerPage);
        for (size_t idx = m_itemPageOffset; idx < endIdx; ++idx) {
            size_t slot = idx - m_itemPageOffset;
            int row = static_cast<int>(slot) / kGridCols;
            int col = static_cast<int>(slot) % kGridCols;
            int x = pad + col * (cellW + cellGap);
            int y = contentTop + row * (cellH + cellGap);
            m_itemRects.push_back(RECT{x, y, x + cellW, y + cellH});
            m_visibleItemIndices.push_back(idx);
        }

        if (hasPager) {
            int fTop = clientH - pad - footerH + ScaleByDpi(2, m_layoutDpi);
            int fBot = clientH - pad;
            int navW = ScaleByDpi(24, m_layoutDpi);
            int lblW = ScaleByDpi(54, m_layoutDpi);
            int totalW = navW * 2 + lblW + gap * 2;
            int sx = (clientW - totalW) / 2;
            m_prevItemPageRect = RECT{sx, fTop, sx + navW, fBot};
            m_itemPageLabelRect = RECT{sx + navW + gap, fTop, sx + navW + gap + lblW, fBot};
            m_nextItemPageRect = RECT{m_itemPageLabelRect.right + gap, fTop, m_itemPageLabelRect.right + gap + navW, fBot};
        }
    } else {
        m_itemsPerPage = static_cast<size_t>(kListRows);
        const int actionH = ScaleByDpi(26, m_layoutDpi);
        const int listBottom = clientH - pad - actionH - ScaleByDpi(6, m_layoutDpi);
        const int availListH = (std::max)(ScaleByDpi(100, m_layoutDpi), listBottom - contentTop);
        const int rowH = (std::max)(ScaleByDpi(22, m_layoutDpi), availListH / kListRows);

        if (cat.items.empty()) {
            m_itemPageOffset = 0;
        } else {
            size_t maxOffset = (cat.items.size() > m_itemsPerPage) ? (cat.items.size() - m_itemsPerPage) : 0;
            if (m_itemPageOffset > maxOffset) {
                m_itemPageOffset = maxOffset;
            }
        }

        const size_t endIdx = (std::min)(cat.items.size(), m_itemPageOffset + m_itemsPerPage);
        for (size_t idx = m_itemPageOffset; idx < endIdx; ++idx) {
            int row = static_cast<int>(idx - m_itemPageOffset);
            int y = contentTop + row * rowH;
            m_itemRects.push_back(RECT{pad, y, clientW - pad, y + rowH - ScaleByDpi(1, m_layoutDpi)});
            m_visibleItemIndices.push_back(idx);
        }

        // Bottom bar: [<] (1/N) [>] on left + [Send] [Edit...] on right
        int aTop = clientH - pad - actionH;
        int aBot = clientH - pad;
        int editW = ScaleByDpi(68, m_layoutDpi);
        int sendW = ScaleByDpi(60, m_layoutDpi);
        m_editBtnRect = RECT{clientW - pad - editW, aTop, clientW - pad, aBot};
        m_sendBtnRect = RECT{m_editBtnRect.left - gap - sendW, aTop, m_editBtnRect.left - gap, aBot};

        if (cat.items.size() > m_itemsPerPage) {
            int navW = ScaleByDpi(22, m_layoutDpi);
            int lblW = ScaleByDpi(44, m_layoutDpi);
            m_prevItemPageRect = RECT{pad, aTop, pad + navW, aBot};
            m_itemPageLabelRect = RECT{m_prevItemPageRect.right + ScaleByDpi(2, m_layoutDpi), aTop,
                                       m_prevItemPageRect.right + ScaleByDpi(2, m_layoutDpi) + lblW, aBot};
            m_nextItemPageRect = RECT{m_itemPageLabelRect.right + ScaleByDpi(2, m_layoutDpi), aTop,
                                      m_itemPageLabelRect.right + ScaleByDpi(2, m_layoutDpi) + navW, aBot};
        }
    }

    if (m_visibleItemIndices.empty()) {
        m_selectedSlot = -1;
    } else if (m_selectedSlot < 0 || m_selectedSlot >= static_cast<int>(m_visibleItemIndices.size())) {
        m_selectedSlot = 0;
    }
}

void SymbolWindow::show(const std::vector<KeyKeySymbolCategory>& categories,
                        const RECT& anchorRect,
                        const std::string& themeMode,
                        const std::string& uiLanguage,
                        size_t initialCategory) {
    if (!m_hwnd) {
        ensureCreated(GetModuleHandleW(nullptr));
    }
    if (!m_hwnd || categories.empty()) {
        return;
    }

    m_categories = categories;
    m_themeMode = themeMode;
    m_uiLanguage = uiLanguage;
    m_selectedCategory = (initialCategory < m_categories.size()) ? initialCategory : 0;
    m_itemPageOffset = 0;
    m_selectedSlot = 0;
    m_hoverItem = -1;
    m_hoverControl = HoverControl::None;
    m_userDragged = false;

    POINT probe = {anchorRect.left, anchorRect.top};
    UINT dpi = GetWindowDpiSafe(m_hwnd, probe, true);
    int w = 0, h = 0;
    computePreferredSize(dpi, w, h);

    // Anchor right above the FloatingBarWindow (or caret), clamped inside monitor work area (Screenshot 7).
    HMONITOR mon = MonitorFromPoint(probe, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }
    const int gapY = ScaleByDpi(6, dpi);
    int x = anchorRect.right - w;
    if (x < work.left) {
        x = anchorRect.left;
    }
    if (x + w > work.right) {
        x = (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - w);
    }
    if (x < work.left) {
        x = work.left;
    }
    int y = anchorRect.top - h - gapY;
    if (y < work.top) {
        y = anchorRect.bottom + gapY;
    }
    if (y + h > work.bottom) {
        y = (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - h);
    }

    UiPalette pal = ResolveUiPalette(m_themeMode);
    m_hasNativeDwmBorder = ApplyWin11WindowChrome(m_hwnd, pal.isDark, &pal.border);

    computeLayoutForSize(w, h, dpi);
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    render();
}

void SymbolWindow::hide() {
    if (m_hwnd) {
        if (GetCapture() == m_hwnd) {
            ReleaseCapture();
        }
        if (IsWindowVisible(m_hwnd)) {
            ShowWindow(m_hwnd, SW_HIDE);
        }
    }
    m_mouseDown = false;
    m_pressedInteractive = false;
    m_dragging = false;
    m_trackingMouseLeave = false;
    m_hoverItem = -1;
    m_hoverControl = HoverControl::None;
}

bool SymbolWindow::isVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd);
}

void SymbolWindow::moveByDelta(int dx, int dy) {
    if (!isVisible() || m_userDragged || (dx == 0 && dy == 0)) {
        return;
    }
    RECT wr = {};
    if (!GetWindowRect(m_hwnd, &wr)) {
        return;
    }
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;
    POINT nextPt = {wr.left + dx, wr.top + dy};
    HMONITOR mon = MonitorFromPoint(nextPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        nextPt.x = (std::clamp)(static_cast<int>(nextPt.x), static_cast<int>(mi.rcWork.left),
                                (std::max)(static_cast<int>(mi.rcWork.left), static_cast<int>(mi.rcWork.right) - w));
        nextPt.y = (std::clamp)(static_cast<int>(nextPt.y), static_cast<int>(mi.rcWork.top),
                                (std::max)(static_cast<int>(mi.rcWork.top), static_cast<int>(mi.rcWork.bottom) - h));
    }
    SetWindowPos(m_hwnd, HWND_TOPMOST, nextPt.x, nextPt.y, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE);
}

HMENU SymbolWindow::buildCategoryPopupMenu() const {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) {
        return nullptr;
    }
    for (size_t i = 0; i < m_categories.size(); ++i) {
        UINT flags = MF_STRING | ((i == m_selectedCategory) ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(hMenu, flags, static_cast<UINT_PTR>(100 + i), m_categories[i].name.c_str());
    }
    return hMenu;
}

void SymbolWindow::selectCategory(size_t index, bool notify) {
    if (m_categories.empty() || index >= m_categories.size()) {
        return;
    }
    m_selectedCategory = index;
    m_itemPageOffset = 0;
    m_selectedSlot = 0;
    m_hoverItem = -1;

    if (m_hwnd && IsWindow(m_hwnd)) {
        RECT wr = {};
        GetWindowRect(m_hwnd, &wr);
        int newW = 0, newH = 0;
        computePreferredSize(m_layoutDpi, newW, newH);
        // Keep bottom edge anchored cleanly when resizing between grid and list modes.
        int newY = wr.bottom - newH;
        HMONITOR mon = MonitorFromPoint(POINT{wr.left, wr.bottom}, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            if (newY < mi.rcWork.top) {
                newY = mi.rcWork.top;
            }
        }
        computeLayoutForSize(newW, newH, m_layoutDpi);
        SetWindowPos(m_hwnd, HWND_TOPMOST, wr.left, newY, newW, newH, SWP_NOACTIVATE);
        render();
    }
    if (notify && m_onCategoryChanged) {
        m_onCategoryChanged(m_selectedCategory);
    }
}

void SymbolWindow::showCategoryDropdownMenu() {
    if (!m_hwnd || m_categories.empty() || m_inDropdownMenu) {
        return;
    }
    HMENU hMenu = buildCategoryPopupMenu();
    if (!hMenu) {
        return;
    }
    POINT anchor = {m_dropdownRect.left, m_dropdownRect.bottom};
    ClientToScreen(m_hwnd, &anchor);
    HWND savedHwnd = m_hwnd;
    UINT cmd = 0;
    if (m_dropdownRunner) {
        cmd = m_dropdownRunner(hMenu, anchor);
    } else {
        m_inDropdownMenu = true;
        HWND hostOwner = GetWindow(m_hwnd, GW_OWNER);
        cmd = RunKeyKeyModalPopupMenu(
            GetModuleHandleW(nullptr),
            hMenu,
            TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTBUTTON,
            anchor,
            true,
            nullptr,
            hostOwner);
        if (!IsWindow(savedHwnd)) {
            return;
        }
        m_inDropdownMenu = false;
    }
    if (IsWindow(savedHwnd) && m_hwnd == savedHwnd && cmd >= 100 && (cmd - 100) < m_categories.size()) {
        selectCategory(static_cast<size_t>(cmd - 100), true);
        if (!IsWindowVisible(savedHwnd)) {
            ShowWindow(savedHwnd, SW_SHOWNOACTIVATE);
            render();
        }
    }
}

bool SymbolWindow::isInteractivePoint(POINT pt) const {
    if (PtInRect(&m_closeRect, pt) || PtInRect(&m_dropdownRect, pt)) {
        return true;
    }
    if (m_prevItemPageRect.right > m_prevItemPageRect.left && PtInRect(&m_prevItemPageRect, pt)) {
        return true;
    }
    if (m_nextItemPageRect.right > m_nextItemPageRect.left && PtInRect(&m_nextItemPageRect, pt)) {
        return true;
    }
    if (m_sendBtnRect.right > m_sendBtnRect.left && PtInRect(&m_sendBtnRect, pt)) {
        return true;
    }
    if (m_editBtnRect.right > m_editBtnRect.left && PtInRect(&m_editBtnRect, pt)) {
        return true;
    }
    for (size_t i = 0; i < m_itemRects.size() && i < m_visibleItemIndices.size(); ++i) {
        if (PtInRect(&m_itemRects[i], pt)) {
            return true;
        }
    }
    return false;
}

void SymbolWindow::emitSelectedSymbol(size_t itemIdx) {
    if (m_selectedCategory >= m_categories.size()) {
        return;
    }
    const auto& cat = m_categories[m_selectedCategory];
    if (itemIdx >= cat.items.size()) {
        return;
    }
    // Persistent tool window: emit symbol WITHOUT hiding SymbolWindow (Screenshot 7 / BISymbolForm parity)!
    if (m_onSelected) {
        m_onSelected(cat.items[itemIdx]);
    }
}

bool SymbolWindow::isNavigationKey(UINT vk, bool ctrlDown, bool altDown, bool winDown) {
    if (ctrlDown || winDown) return false;
    if (altDown) return vk == VK_DOWN;
    switch (vk) {
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_HOME:
    case VK_END:
    case VK_TAB:
    case VK_RETURN:
    case VK_SPACE:
    case VK_ESCAPE:
    case VK_F4:
        return true;
    default:
        return false;
    }
}

bool SymbolWindow::handleNavigationKey(UINT vk, bool shiftDown, std::wstring& outSelectedSymbol, bool altDown) {
    outSelectedSymbol.clear();
    if (!isVisible() || m_categories.empty()) {
        return false;
    }
    const auto& cat = m_categories[m_selectedCategory];
    const size_t total = cat.items.size();
    const int cols = cat.isButtonList ? kGridCols : 1;

    if (vk == VK_ESCAPE) {
        hide();
        if (m_onCloseRequested) {
            m_onCloseRequested();
        }
        return true;
    }
    if (vk == VK_F4 || (altDown && vk == VK_DOWN)) {
        showCategoryDropdownMenu();
        return true;
    }
    if (vk == VK_TAB) {
        size_t nextCat = shiftDown
            ? ((m_selectedCategory == 0) ? (m_categories.size() - 1) : (m_selectedCategory - 1))
            : ((m_selectedCategory + 1) % m_categories.size());
        selectCategory(nextCat, true);
        return true;
    }
    if (total == 0) {
        return true;
    }
    if (vk == VK_RETURN || vk == VK_SPACE) {
        if (m_selectedSlot >= 0 && m_selectedSlot < static_cast<int>(m_visibleItemIndices.size())) {
            size_t idx = m_visibleItemIndices[static_cast<size_t>(m_selectedSlot)];
            if (idx < total) {
                outSelectedSymbol = cat.items[idx];
            }
        }
        return true;
    }

    size_t curGlobal = (m_selectedSlot >= 0 && m_selectedSlot < static_cast<int>(m_visibleItemIndices.size()))
        ? m_visibleItemIndices[static_cast<size_t>(m_selectedSlot)]
        : 0;

    switch (vk) {
    case VK_LEFT:
        curGlobal = (curGlobal > 0) ? (curGlobal - 1) : (total - 1);
        break;
    case VK_RIGHT:
        curGlobal = (curGlobal + 1) % total;
        break;
    case VK_UP:
        if (curGlobal >= static_cast<size_t>(cols)) curGlobal -= static_cast<size_t>(cols);
        else curGlobal = 0;
        break;
    case VK_DOWN:
        if (curGlobal + static_cast<size_t>(cols) < total) curGlobal += static_cast<size_t>(cols);
        else curGlobal = total - 1;
        break;
    case VK_PRIOR:
        if (curGlobal >= m_itemsPerPage) curGlobal -= m_itemsPerPage;
        else curGlobal = 0;
        break;
    case VK_NEXT:
        if (curGlobal + m_itemsPerPage < total) curGlobal += m_itemsPerPage;
        else curGlobal = total - 1;
        break;
    case VK_HOME:
        curGlobal = 0;
        break;
    case VK_END:
        curGlobal = total - 1;
        break;
    default:
        return false;
    }

    if (cat.isButtonList) {
        m_itemPageOffset = (curGlobal / m_itemsPerPage) * m_itemsPerPage;
    } else {
        if (curGlobal < m_itemPageOffset) {
            m_itemPageOffset = curGlobal;
        } else if (curGlobal >= m_itemPageOffset + m_itemsPerPage) {
            m_itemPageOffset = curGlobal - m_itemsPerPage + 1;
        }
    }
    computeLayout(m_layoutDpi);
    m_selectedSlot = static_cast<int>(curGlobal - m_itemPageOffset);
    render();
    return true;
}

void SymbolWindow::configureForRenderAudit(const std::vector<KeyKeySymbolCategory>& categories,
                                           size_t selectedCategory,
                                           int selectedSlot,
                                           const std::string& themeMode,
                                           UINT dpi,
                                           int& outWidthPx,
                                           int& outHeightPx,
                                           const std::string& uiLanguage) {
    m_categories = categories;
    m_selectedCategory = (selectedCategory < categories.size()) ? selectedCategory : 0;
    m_itemPageOffset = 0;
    m_selectedSlot = selectedSlot;
    m_hoverItem = -1;
    m_hoverControl = HoverControl::None;
    m_themeMode = themeMode;
    m_uiLanguage = uiLanguage;
    UINT effDpi = (dpi >= 72) ? dpi : 96;
    computePreferredSize(effDpi, outWidthPx, outHeightPx);
    computeLayoutForSize(outWidthPx, outHeightPx, effDpi);
    if (selectedSlot >= 0 && selectedSlot < static_cast<int>(m_visibleItemIndices.size())) {
        m_selectedSlot = selectedSlot;
    }
}

void SymbolWindow::renderToTarget(ID2D1RenderTarget* rt,
                                  float widthPx,
                                  float heightPx,
                                  UINT dpi,
                                  bool drawFallbackBorder) {
    if (!rt) return;
    ensureD2DResources();
    if (!m_dwriteFactory) return;

    const UINT effDpi = (dpi >= 72) ? dpi : 96;
    const UiPalette pal = ResolveUiPalette(m_themeMode);
    const int pad = ScaleByDpi(8, effDpi);
    const int headerH = ScaleByDpi(22, effDpi);

    rt->BeginDraw();
    rt->SetDpi(96.0f, 96.0f);
    rt->Clear(pal.background);

    ID2D1SolidColorBrush* brBorder = nullptr;
    ID2D1SolidColorBrush* brSurface = nullptr;
    ID2D1SolidColorBrush* brHover = nullptr;
    ID2D1SolidColorBrush* brAccent = nullptr;
    ID2D1SolidColorBrush* brBtnBorder = nullptr;
    ID2D1SolidColorBrush* brText = nullptr;
    ID2D1SolidColorBrush* brSecondary = nullptr;

    rt->CreateSolidColorBrush(pal.border, &brBorder);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.21f, 0.21f, 0.24f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f),
        &brSurface);
    rt->CreateSolidColorBrush(pal.highlightBg, &brHover);
    rt->CreateSolidColorBrush(pal.accent, &brAccent);
    rt->CreateSolidColorBrush(
        pal.isDark ? D2D1::ColorF(0.34f, 0.34f, 0.40f, 1.0f) : D2D1::ColorF(0.80f, 0.81f, 0.85f, 1.0f),
        &brBtnBorder);
    rt->CreateSolidColorBrush(pal.textPrimary, &brText);
    rt->CreateSolidColorBrush(pal.textSecondary, &brSecondary);

    IDWriteTextFormat* titleFmt = nullptr;
    IDWriteTextFormat* dropFmt = nullptr;
    IDWriteTextFormat* symFmt = nullptr;
    IDWriteTextFormat* listFmt = nullptr;
    IDWriteTextFormat* smallFmt = nullptr;

    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(ScaleByDpi(12, effDpi)), L"zh-HK", &titleFmt);
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(ScaleByDpi(12, effDpi)), L"zh-HK", &dropFmt);
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(ScaleByDpi(13, effDpi)), L"zh-HK", &symFmt);
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(ScaleByDpi(11, effDpi)), L"zh-HK", &listFmt);
    m_dwriteFactory->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(ScaleByDpi(11, effDpi)), L"zh-HK", &smallFmt);

    auto configureEllipsis = [&](IDWriteTextFormat* fmt) {
        if (!fmt) return;
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        IDWriteInlineObject* ell = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(fmt, &ell)) && ell) {
            fmt->SetTrimming(&trim, ell);
            ell->Release();
        }
    };

    // 1. Header title + [x]
    if (titleFmt && brText) {
        titleFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        titleFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        configureEllipsis(titleFmt);
        std::wstring title = PickLoc(m_uiLanguage, L"\u7B26\u865F", L"\u7B26\u53F7", L"Symbols");
        rt->DrawTextW(
            title.c_str(), static_cast<UINT32>(title.size()), titleFmt,
            D2D1::RectF(static_cast<float>(pad), static_cast<float>(pad),
                        static_cast<float>(m_closeRect.left - ScaleByDpi(6, effDpi)),
                        static_cast<float>(pad + headerH)),
            brSecondary ? brSecondary : brText);

        if (m_hoverControl == HoverControl::Close && brHover) {
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(
                    static_cast<float>(m_closeRect.left), static_cast<float>(m_closeRect.top),
                    static_cast<float>(m_closeRect.right), static_cast<float>(m_closeRect.bottom)), 3.0f, 3.0f),
                brHover);
        }
        titleFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        rt->DrawTextW(
            L"\u00D7", 1, titleFmt,
            D2D1::RectF(static_cast<float>(m_closeRect.left), static_cast<float>(m_closeRect.top),
                        static_cast<float>(m_closeRect.right), static_cast<float>(m_closeRect.bottom)),
            brText);
    }

    // 2. Full-width Category Dropdown ComboBox ([ Common ▾ ])
    {
        D2D1_RECT_F dr = D2D1::RectF(
            static_cast<float>(m_dropdownRect.left), static_cast<float>(m_dropdownRect.top),
            static_cast<float>(m_dropdownRect.right), static_cast<float>(m_dropdownRect.bottom));
        D2D1_ROUNDED_RECT drr = D2D1::RoundedRect(dr, 4.0f, 4.0f);
        if (m_hoverControl == HoverControl::Dropdown && brHover) {
            rt->FillRoundedRectangle(drr, brHover);
        } else if (brSurface) {
            rt->FillRoundedRectangle(drr, brSurface);
        }
        if (brBtnBorder) {
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(dr.left + 0.5f, dr.top + 0.5f, dr.right - 0.5f, dr.bottom - 0.5f), 4.0f, 4.0f),
                brBtnBorder, 1.0f);
        }
        if (dropFmt && brText && m_selectedCategory < m_categories.size()) {
            dropFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            dropFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            configureEllipsis(dropFmt);
            const std::wstring& catName = m_categories[m_selectedCategory].name;
            float chevW = static_cast<float>(ScaleByDpi(20, effDpi));
            rt->DrawTextW(
                catName.c_str(), static_cast<UINT32>(catName.size()), dropFmt,
                D2D1::RectF(dr.left + static_cast<float>(ScaleByDpi(8, effDpi)), dr.top,
                            dr.right - chevW, dr.bottom),
                brText, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            rt->DrawTextW(
                L"\u25BE", 1, dropFmt,
                D2D1::RectF(dr.right - chevW, dr.top, dr.right - 2.0f, dr.bottom),
                brSecondary ? brSecondary : brText);
        }
    }

    // 3. Body: 10x4 Symbol Button Grid OR Scrollable Single-Column List (Emoji / User Defined)
    if (m_selectedCategory < m_categories.size()) {
        const auto& cat = m_categories[m_selectedCategory];
        const float rad = static_cast<float>(ScaleByDpi(4, effDpi));

        if (cat.isButtonList) {
            if (symFmt) {
                symFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                symFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                symFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
            for (size_t s = 0; s < m_itemRects.size() && s < m_visibleItemIndices.size(); ++s) {
                size_t idx = m_visibleItemIndices[s];
                const RECT& r = m_itemRects[s];
                D2D1_RECT_F rf = D2D1::RectF(
                    static_cast<float>(r.left), static_cast<float>(r.top),
                    static_cast<float>(r.right), static_cast<float>(r.bottom));
                bool isSel = (static_cast<int>(s) == m_selectedSlot);
                bool isHov = (static_cast<int>(s) == m_hoverItem);
                if ((isHov || isSel) && brHover) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rf, rad, rad), brHover);
                } else if (brSurface) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rf, rad, rad), brSurface);
                }
                ID2D1SolidColorBrush* bBr = isSel ? brAccent : brBtnBorder;
                if (bBr) {
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(rf.left + 0.5f, rf.top + 0.5f, rf.right - 0.5f, rf.bottom - 0.5f), rad, rad),
                        bBr, isSel ? 1.5f : 1.0f);
                }
                if (symFmt && brText && idx < cat.items.size()) {
                    rt->DrawTextW(cat.items[idx].c_str(), static_cast<UINT32>(cat.items[idx].size()),
                                  symFmt, rf, brText, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
        } else {
            // Scrollable list container border
            if (!m_itemRects.empty()) {
                RECT listBox = {
                    pad,
                    m_dropdownRect.bottom + ScaleByDpi(5, effDpi),
                    static_cast<int>(widthPx) - pad,
                    m_editBtnRect.top - ScaleByDpi(5, effDpi)
                };
                D2D1_RECT_F lbf = D2D1::RectF(
                    static_cast<float>(listBox.left), static_cast<float>(listBox.top),
                    static_cast<float>(listBox.right), static_cast<float>(listBox.bottom));
                if (brSurface) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(lbf, rad, rad), brSurface);
                }
                if (brBtnBorder) {
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(lbf.left + 0.5f, lbf.top + 0.5f, lbf.right - 0.5f, lbf.bottom - 0.5f), rad, rad),
                        brBtnBorder, 1.0f);
                }
            }

            if (listFmt) {
                listFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                listFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                configureEllipsis(listFmt);
            }
            if (cat.items.empty() && listFmt && brSecondary) {
                std::wstring emptyHint = PickLoc(
                    m_uiLanguage,
                    L"\u5C1A\u7121\u81EA\u8A02\u6587\u5B57\uFF0C\u9EDE\u64CA\u300C\u7DE8\u8F2F...\u300D\u65B0\u589E",
                    L"\u5C1A\u65E0\u81EA\u5B9A\u4E49\u6587\u5B57\uFF0C\u70B9\u51FB\u201C\u7F16\u8F91...\u201D\u6DFB\u52A0",
                    L"No custom snippets yet. Click Edit...");
                listFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                rt->DrawTextW(
                    emptyHint.c_str(), static_cast<UINT32>(emptyHint.size()), listFmt,
                    D2D1::RectF(static_cast<float>(pad + 8),
                                static_cast<float>(m_dropdownRect.bottom + ScaleByDpi(12, effDpi)),
                                widthPx - static_cast<float>(pad + 8),
                                static_cast<float>(m_editBtnRect.top - ScaleByDpi(8, effDpi))),
                    brSecondary);
            } else {
                for (size_t s = 0; s < m_itemRects.size() && s < m_visibleItemIndices.size(); ++s) {
                    size_t idx = m_visibleItemIndices[s];
                    const RECT& r = m_itemRects[s];
                    D2D1_RECT_F rf = D2D1::RectF(
                        static_cast<float>(r.left + 2), static_cast<float>(r.top + 1),
                        static_cast<float>(r.right - 2), static_cast<float>(r.bottom - 1));
                    bool isSel = (static_cast<int>(s) == m_selectedSlot);
                    bool isHov = (static_cast<int>(s) == m_hoverItem);
                    if ((isSel || isHov) && brHover) {
                        rt->FillRoundedRectangle(D2D1::RoundedRect(rf, 3.0f, 3.0f), brHover);
                    }
                    if (listFmt && brText && idx < cat.items.size()) {
                        const std::wstring& disp = (idx < cat.itemLabels.size() && !cat.itemLabels[idx].empty())
                            ? cat.itemLabels[idx]
                            : cat.items[idx];
                        D2D1_RECT_F tr = D2D1::RectF(rf.left + static_cast<float>(ScaleByDpi(6, effDpi)), rf.top,
                                                     rf.right - static_cast<float>(ScaleByDpi(6, effDpi)), rf.bottom);
                        rt->DrawTextW(disp.c_str(), static_cast<UINT32>(disp.size()), listFmt, tr, brText,
                                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                }
            }

            // [Send] and [Edit...] buttons
            auto drawActionBtn = [&](const RECT& rcBtn, const std::wstring& label, HoverControl hc, bool enabled) {
                D2D1_RECT_F bf = D2D1::RectF(
                    static_cast<float>(rcBtn.left), static_cast<float>(rcBtn.top),
                    static_cast<float>(rcBtn.right), static_cast<float>(rcBtn.bottom));
                D2D1_ROUNDED_RECT brr = D2D1::RoundedRect(bf, 4.0f, 4.0f);
                if (enabled && m_hoverControl == hc && brHover) {
                    rt->FillRoundedRectangle(brr, brHover);
                } else if (brSurface) {
                    rt->FillRoundedRectangle(brr, brSurface);
                }
                if (brBtnBorder) {
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(bf.left + 0.5f, bf.top + 0.5f, bf.right - 0.5f, bf.bottom - 0.5f), 4.0f, 4.0f),
                        brBtnBorder, 1.0f);
                }
                if (smallFmt) {
                    smallFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    smallFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    rt->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), smallFmt, bf,
                                  enabled ? brText : brSecondary);
                }
            };
            drawActionBtn(m_sendBtnRect, PickLoc(m_uiLanguage, L"\u50B3\u9001", L"\u53D1\u9001", L"Send"),
                          HoverControl::SendBtn, !cat.items.empty());
            drawActionBtn(m_editBtnRect, PickLoc(m_uiLanguage, L"\u7DE8\u8F2F...", L"\u7F16\u8F91...", L"Edit..."),
                          HoverControl::EditBtn, true);
        }

        // Pagination footer when category exceeds 1 page
        if (m_prevItemPageRect.right > m_prevItemPageRect.left && smallFmt && brSecondary) {
            smallFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            smallFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto drawNav = [&](const RECT& nr, const wchar_t* glyph, HoverControl hc) {
                D2D1_RECT_F nf = D2D1::RectF(
                    static_cast<float>(nr.left), static_cast<float>(nr.top),
                    static_cast<float>(nr.right), static_cast<float>(nr.bottom));
                if (m_hoverControl == hc && brHover) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(nf, 3.0f, 3.0f), brHover);
                }
                rt->DrawTextW(glyph, 1, smallFmt, nf, brText);
            };
            drawNav(m_prevItemPageRect, L"\u2039", HoverControl::PrevItem);
            drawNav(m_nextItemPageRect, L"\u203A", HoverControl::NextItem);

            size_t totalPages = (cat.items.size() + m_itemsPerPage - 1) / (std::max)(static_cast<size_t>(1), m_itemsPerPage);
            size_t curPage = (m_itemPageOffset / (std::max)(static_cast<size_t>(1), m_itemsPerPage)) + 1;
            std::wstring pLbl = L"(" + std::to_wstring(curPage) + L"/" + std::to_wstring(totalPages) + L")";
            D2D1_RECT_F pf = D2D1::RectF(
                static_cast<float>(m_itemPageLabelRect.left), static_cast<float>(m_itemPageLabelRect.top),
                static_cast<float>(m_itemPageLabelRect.right), static_cast<float>(m_itemPageLabelRect.bottom));
            rt->DrawTextW(pLbl.c_str(), static_cast<UINT32>(pLbl.size()), smallFmt, pf, brSecondary);
        }
    }

    if (drawFallbackBorder && brBorder) {
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, widthPx - 0.5f, heightPx - 0.5f), 6.0f, 6.0f),
            brBorder, 1.0f);
    }

    if (smallFmt) smallFmt->Release();
    if (listFmt) listFmt->Release();
    if (symFmt) symFmt->Release();
    if (dropFmt) dropFmt->Release();
    if (titleFmt) titleFmt->Release();
    if (brSecondary) brSecondary->Release();
    if (brText) brText->Release();
    if (brBtnBorder) brBtnBorder->Release();
    if (brAccent) brAccent->Release();
    if (brHover) brHover->Release();
    if (brSurface) brSurface->Release();
    if (brBorder) brBorder->Release();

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

void SymbolWindow::render(HDC paintDc) {
    if (!m_hwnd) return;
    ensureD2DResources();
    if (!m_d2dFactory || !m_dwriteFactory) return;
    m_presenter.present(
        m_hwnd,
        paintDc,
        m_d2dFactory,
        m_deviceLostDuringRender,
        [&](ID2D1RenderTarget* rt, float w, float h) {
            renderToTarget(rt, w, h, m_layoutDpi, !m_hasNativeDwmBorder);
        });
}

LRESULT CALLBACK SymbolWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SymbolWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<SymbolWindow*>(cs->lpCreateParams);
        if (self) {
            if (self->m_hwnd && self->m_hwnd != hwnd && IsWindow(self->m_hwnd)) {
                HWND oldHwnd = self->m_hwnd;
                self->m_hwnd = nullptr;
                SetWindowLongPtrW(oldHwnd, GWLP_USERDATA, 0);
                DestroyWindow(oldHwnd);
            }
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
    } else {
        self = reinterpret_cast<SymbolWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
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

LRESULT SymbolWindow::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
    case WM_MOUSEWHEEL: {
        if (m_selectedCategory < m_categories.size()) {
            const auto& cat = m_categories[m_selectedCategory];
            if (cat.items.size() > m_itemsPerPage) {
                short delta = GET_WHEEL_DELTA_WPARAM(wp);
                if (delta < 0) {
                    if (cat.isButtonList) {
                        if (m_itemPageOffset + m_itemsPerPage < cat.items.size()) {
                            m_itemPageOffset += m_itemsPerPage;
                        }
                    } else {
                        size_t maxOff = cat.items.size() - m_itemsPerPage;
                        m_itemPageOffset = (std::min)(maxOff, m_itemPageOffset + 3);
                    }
                } else if (delta > 0 && m_itemPageOffset > 0) {
                    size_t step = cat.isButtonList ? m_itemsPerPage : 3;
                    m_itemPageOffset = (m_itemPageOffset > step) ? (m_itemPageOffset - step) : 0;
                }
                computeLayout(m_layoutDpi);
                render();
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (m_mouseDown && !m_pressedInteractive) {
            POINT scr = pt;
            ClientToScreen(hwnd, &scr);
            int dx = scr.x - m_dragStartScreen.x;
            int dy = scr.y - m_dragStartScreen.y;
            if (!m_dragging && (std::abs(dx) >= 4 || std::abs(dy) >= 4)) {
                m_dragging = true;
                m_userDragged = true;
            }
            if (m_dragging) {
                RECT wr = {};
                GetWindowRect(hwnd, &wr);
                int winW = (std::max)(1, static_cast<int>(wr.right - wr.left));
                int winH = (std::max)(1, static_cast<int>(wr.bottom - wr.top));
                HMONITOR mon = MonitorFromPoint(scr, MONITOR_DEFAULTTONEAREST);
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
                SetWindowPos(hwnd, HWND_TOPMOST, nx, ny,
                             0, 0, SWP_NOACTIVATE | SWP_NOSIZE);
                return 0;
            }
        }
        if (!m_trackingMouseLeave) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            if (TrackMouseEvent(&tme)) {
                m_trackingMouseLeave = true;
            }
        }
        int nextItem = -1;
        HoverControl nextCtrl = HoverControl::None;
        if (PtInRect(&m_closeRect, pt)) nextCtrl = HoverControl::Close;
        else if (PtInRect(&m_dropdownRect, pt)) nextCtrl = HoverControl::Dropdown;
        else if (m_prevItemPageRect.right > m_prevItemPageRect.left && PtInRect(&m_prevItemPageRect, pt)) nextCtrl = HoverControl::PrevItem;
        else if (m_nextItemPageRect.right > m_nextItemPageRect.left && PtInRect(&m_nextItemPageRect, pt)) nextCtrl = HoverControl::NextItem;
        else if (m_sendBtnRect.right > m_sendBtnRect.left && PtInRect(&m_sendBtnRect, pt)) nextCtrl = HoverControl::SendBtn;
        else if (m_editBtnRect.right > m_editBtnRect.left && PtInRect(&m_editBtnRect, pt)) nextCtrl = HoverControl::EditBtn;
        else {
            for (size_t i = 0; i < m_itemRects.size(); ++i) {
                if (PtInRect(&m_itemRects[i], pt)) {
                    nextItem = static_cast<int>(i);
                    break;
                }
            }
        }
        if (nextItem != m_hoverItem || nextCtrl != m_hoverControl) {
            m_hoverItem = nextItem;
            m_hoverControl = nextCtrl;
            render();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        m_trackingMouseLeave = false;
        if (m_hoverItem != -1 || m_hoverControl != HoverControl::None) {
            m_hoverItem = -1;
            m_hoverControl = HoverControl::None;
            render();
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        m_mouseDown = true;
        m_pressedInteractive = isInteractivePoint(pt);
        m_dragging = false;
        m_dragStartScreen = pt;
        ClientToScreen(hwnd, &m_dragStartScreen);
        RECT wr = {};
        GetWindowRect(hwnd, &wr);
        m_dragWinStart = POINT{wr.left, wr.top};
        SetCapture(hwnd);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (m_selectedCategory < m_categories.size() && !m_categories[m_selectedCategory].isButtonList) {
            for (size_t i = 0; i < m_itemRects.size() && i < m_visibleItemIndices.size(); ++i) {
                if (PtInRect(&m_itemRects[i], pt)) {
                    m_selectedSlot = static_cast<int>(i);
                    render();
                    emitSelectedSymbol(m_visibleItemIndices[i]);
                    return 0;
                }
            }
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const bool hadMouseDown = m_mouseDown;
        bool wasDragging = m_dragging;
        m_mouseDown = false;
        m_pressedInteractive = false;
        m_dragging = false;
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }
        if (!hadMouseDown || wasDragging) {
            return 0;
        }
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (PtInRect(&m_closeRect, pt)) {
            hide();
            if (m_onCloseRequested) {
                m_onCloseRequested();
            }
            return 0;
        }
        if (PtInRect(&m_dropdownRect, pt)) {
            showCategoryDropdownMenu();
            return 0;
        }
        if (m_selectedCategory < m_categories.size()) {
            const auto& cat = m_categories[m_selectedCategory];
            if (m_prevItemPageRect.right > m_prevItemPageRect.left && PtInRect(&m_prevItemPageRect, pt)) {
                if (m_itemPageOffset > 0) {
                    m_itemPageOffset = (m_itemPageOffset > m_itemsPerPage) ? (m_itemPageOffset - m_itemsPerPage) : 0;
                    computeLayout(m_layoutDpi);
                    render();
                }
                return 0;
            }
            if (m_nextItemPageRect.right > m_nextItemPageRect.left && PtInRect(&m_nextItemPageRect, pt)) {
                if (m_itemPageOffset + m_itemsPerPage < cat.items.size()) {
                    m_itemPageOffset += m_itemsPerPage;
                    computeLayout(m_layoutDpi);
                    render();
                }
                return 0;
            }
            if (m_sendBtnRect.right > m_sendBtnRect.left && PtInRect(&m_sendBtnRect, pt)) {
                if (m_selectedSlot >= 0 && m_selectedSlot < static_cast<int>(m_visibleItemIndices.size())) {
                    emitSelectedSymbol(m_visibleItemIndices[static_cast<size_t>(m_selectedSlot)]);
                }
                return 0;
            }
            if (m_editBtnRect.right > m_editBtnRect.left && PtInRect(&m_editBtnRect, pt)) {
                if (m_onEditSnippets) {
                    m_onEditSnippets();
                }
                return 0;
            }
            for (size_t i = 0; i < m_itemRects.size() && i < m_visibleItemIndices.size(); ++i) {
                if (PtInRect(&m_itemRects[i], pt)) {
                    m_selectedSlot = static_cast<int>(i);
                    render();
                    if (cat.isButtonList) {
                        emitSelectedSymbol(m_visibleItemIndices[i]);
                    }
                    return 0;
                }
            }
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        m_mouseDown = false;
        m_pressedInteractive = false;
        m_dragging = false;
        return 0;
    case WM_DPICHANGED: {
        UINT newDpi = HIWORD(wp);
        if (newDpi >= 72 && newDpi != m_layoutDpi) {
            int newW = 0, newH = 0;
            computePreferredSize(newDpi, newW, newH);
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            int x = suggested ? suggested->left : 0;
            int y = suggested ? suggested->top : 0;
            computeLayoutForSize(newW, newH, newDpi);
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, newW, newH, SWP_NOACTIVATE | SWP_NOZORDER);
            render();
        }
        return 0;
    }
    case WM_NCDESTROY:
        discardD2DResources();
        m_mouseDown = false;
        m_pressedInteractive = false;
        m_dragging = false;
        m_trackingMouseLeave = false;
        m_inDropdownMenu = false;
        m_hoverItem = -1;
        m_hoverControl = HoverControl::None;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (m_hwnd == hwnd) {
            m_hwnd = nullptr;
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace KeyKeyWin
