//
// LangBarButton.cpp
// Windows 11 taskbar system tray input mode indicator (GUID_LBI_INPUTMODE) & context menu.
//

#include "LangBarButton.h"
#include "ComServer.h"
#include "Guids.h"
#include "TextService.h"
#include "ThemeHelper.h"

#include <oleauto.h>
#include <olectl.h>
#include <strsafe.h>

#include <vector>

namespace KeyKeyWin {

namespace {

constexpr UINT kMenuIdToggleAlpha = 1001;
constexpr UINT kMenuIdToggleFullWidth = 1002;
constexpr UINT kMenuIdToggleSimplified = 1003;
constexpr UINT kMenuIdOpenSymbols = 1004;
constexpr UINT kMenuIdOpenPhraseEditor = 1005;
constexpr UINT kMenuIdOpenPreferences = 1006;
constexpr UINT kMenuIdInputMethodBase = 2000;

} // namespace

KeyKeyLangBarButton::KeyKeyLangBarButton(KeyKeyTextService* owner)
    : m_refCount(1)
    , m_owner(owner) {
    DllAddRef();
}

KeyKeyLangBarButton::~KeyKeyLangBarButton() {
    if (m_sink) {
        m_sink->Release();
        m_sink = nullptr;
    }
    DllRelease();
}

void KeyKeyLangBarButton::detachOwner() {
    m_owner = nullptr;
}

void KeyKeyLangBarButton::notifyUpdate() {
    if (m_sink) {
        m_sink->OnUpdate(TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP | TF_LBI_STATUS);
    }
}

STDMETHODIMP KeyKeyLangBarButton::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfLangBarItem) ||
        IsEqualIID(riid, IID_ITfLangBarItemButton)) {
        *ppvObj = static_cast<ITfLangBarItemButton*>(this);
        AddRef();
        return S_OK;
    }
    if (IsEqualIID(riid, IID_ITfSource)) {
        *ppvObj = static_cast<ITfSource*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyLangBarButton::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyLangBarButton::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyLangBarButton::GetInfo(TF_LANGBARITEMINFO* pInfo) {
    if (!pInfo) {
        return E_INVALIDARG;
    }
    ZeroMemory(pInfo, sizeof(*pInfo));
    pInfo->clsidService = CLSID_KeyKeyTextService;
    pInfo->guidItem = kGUID_LBI_INPUTMODE;
    pInfo->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_BTN_MENU | TF_LBI_STYLE_SHOWNINTRAY;
    pInfo->ulSort = 0;
    StringCchCopyW(pInfo->szDescription, ARRAYSIZE(pInfo->szDescription), L"KeyKey Mode");
    return S_OK;
}

STDMETHODIMP KeyKeyLangBarButton::GetStatus(DWORD* pdwStatus) {
    if (!pdwStatus) {
        return E_INVALIDARG;
    }
    *pdwStatus = 0;
    return S_OK;
}

STDMETHODIMP KeyKeyLangBarButton::Show(BOOL /*fShow*/) {
    return E_NOTIMPL;
}

STDMETHODIMP KeyKeyLangBarButton::GetTooltipString(BSTR* pbstrToolTip) {
    if (!pbstrToolTip) {
        return E_INVALIDARG;
    }
    std::wstring tip = m_owner ? m_owner->currentModeTooltip() : L"KeyKey";
    *pbstrToolTip = SysAllocString(tip.c_str());
    return *pbstrToolTip ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyLangBarButton::OnClick(TfLBIClick click, POINT /*pt*/, const RECT* /*prcArea*/) {
    if (m_owner && click == TF_LBI_CLK_LEFT) {
        m_owner->toggleAlphanumericFromLangBar();
    }
    return S_OK;
}

STDMETHODIMP KeyKeyLangBarButton::InitMenu(ITfMenu* pMenu) {
    if (!pMenu || !m_owner) {
        return E_INVALIDARG;
    }

    auto ims = m_owner->availableInputMethods();
    std::string primary = m_owner->primaryInputMethod();
    UINT idx = 0;
    for (const auto& im : ims) {
        if (im.suppressed && im.identifier != primary) {
            ++idx;
            continue;
        }
        DWORD flags = (im.identifier == primary) ? TF_LBMENUF_RADIOCHECKED : 0;
        pMenu->AddMenuItem(kMenuIdInputMethodBase + idx, flags, nullptr, nullptr,
                           im.localizedName.c_str(), static_cast<ULONG>(im.localizedName.size()), nullptr);
        ++idx;
    }

    pMenu->AddMenuItem(0, TF_LBMENUF_SEPARATOR, nullptr, nullptr, nullptr, 0, nullptr);

    std::wstring alphaLabel = m_owner->isAlphanumericMode() ? L"\u5207\u63DB\u81F3\u4E2D\u6587\u6A21\u5F0F (Shift)"
                                                            : L"\u5207\u63DB\u81F3\u82F1\u6587\u6A21\u5F0F (Shift)";
    pMenu->AddMenuItem(kMenuIdToggleAlpha, 0, nullptr, nullptr,
                       alphaLabel.c_str(), static_cast<ULONG>(alphaLabel.size()), nullptr);

    std::wstring fwLabel = L"\u5168\u5F62\u6A21\u5F0F (Shift+Space)";
    pMenu->AddMenuItem(kMenuIdToggleFullWidth, m_owner->isFullWidthMode() ? TF_LBMENUF_CHECKED : 0,
                       nullptr, nullptr, fwLabel.c_str(), static_cast<ULONG>(fwLabel.size()), nullptr);

    std::wstring scLabel = L"\u7C21\u9AD4\u4E2D\u6587\u8F38\u51FA (Ctrl+Alt+S)";
    pMenu->AddMenuItem(kMenuIdToggleSimplified, m_owner->isSimplifiedChineseEnabled() ? TF_LBMENUF_CHECKED : 0,
                       nullptr, nullptr, scLabel.c_str(), static_cast<ULONG>(scLabel.size()), nullptr);

    pMenu->AddMenuItem(0, TF_LBMENUF_SEPARATOR, nullptr, nullptr, nullptr, 0, nullptr);

    std::wstring symLabel = L"\u7B26\u865F\u8868 / \u7F50\u982D\u8A0A\u606F (Ctrl+Alt+,)";
    DWORD symFlags = m_owner->isSymbolPickerAvailable() ? 0 : TF_LBMENUF_GRAYED;
    pMenu->AddMenuItem(kMenuIdOpenSymbols, symFlags, nullptr, nullptr,
                       symLabel.c_str(), static_cast<ULONG>(symLabel.size()), nullptr);

    std::wstring phraseLabel = L"\u8A5E\u5F59\u7DE8\u8F2F\u5668...";
    pMenu->AddMenuItem(kMenuIdOpenPhraseEditor, 0, nullptr, nullptr,
                       phraseLabel.c_str(), static_cast<ULONG>(phraseLabel.size()), nullptr);

    std::wstring prefLabel = L"\u504F\u597D\u8A2D\u5B9A...";
    pMenu->AddMenuItem(kMenuIdOpenPreferences, 0, nullptr, nullptr,
                       prefLabel.c_str(), static_cast<ULONG>(prefLabel.size()), nullptr);

    return S_OK;
}

STDMETHODIMP KeyKeyLangBarButton::OnMenuSelect(UINT wID) {
    if (!m_owner) {
        return S_OK;
    }
    if (wID >= kMenuIdInputMethodBase) {
        size_t idx = wID - kMenuIdInputMethodBase;
        auto ims = m_owner->availableInputMethods();
        if (idx < ims.size()) {
            m_owner->selectInputMethodFromLangBar(ims[idx].identifier);
        }
        return S_OK;
    }
    switch (wID) {
        case kMenuIdToggleAlpha:      m_owner->toggleAlphanumericFromLangBar(); break;
        case kMenuIdToggleFullWidth:  m_owner->toggleFullWidthFromLangBar(); break;
        case kMenuIdToggleSimplified: m_owner->toggleSimplifiedFromLangBar(); break;
        case kMenuIdOpenSymbols:
            if (m_owner->isSymbolPickerAvailable()) {
                m_owner->openSymbolPopupFromLangBar();
            }
            break;
        case kMenuIdOpenPhraseEditor: m_owner->launchPreferencesApp(L"/phrases"); break;
        case kMenuIdOpenPreferences:  m_owner->launchPreferencesApp(L""); break;
        default: break;
    }
    return S_OK;
}

HICON KeyKeyLangBarButton::CreateModeGlyphIcon(const std::wstring& glyph, bool lightTaskbar) {
    const int size = 32;
    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC memDc = CreateCompatibleDC(screenDc);
    HGDIOBJ oldBmp = SelectObject(memDc, colorBmp);

    // Clear transparent pixels
    if (bits) {
        ZeroMemory(bits, static_cast<size_t>(size) * size * 4);
    }

    // Draw crisp glyph into alpha-aware DIB
    HFONT font = CreateFontW(
        -24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft JhengHei UI");
    HGDIOBJ oldFont = SelectObject(memDc, font);
    SetBkMode(memDc, TRANSPARENT);
    // Draw in pure white on black so luminance maps cleanly to alpha channel
    SetTextColor(memDc, RGB(255, 255, 255));
    RECT rc = {0, 0, size, size};
    DrawTextW(memDc, glyph.c_str(), static_cast<int>(glyph.size()), &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    GdiFlush();
    if (bits) {
        auto* pixels = static_cast<DWORD*>(bits);
        BYTE r = lightTaskbar ? 24 : 248;
        BYTE g = lightTaskbar ? 24 : 248;
        BYTE b = lightTaskbar ? 28 : 252;
        for (int i = 0; i < size * size; ++i) {
            DWORD px = pixels[i];
            BYTE lum = static_cast<BYTE>((px & 0xFF));
            if (lum == 0) {
                pixels[i] = 0;
            } else {
                BYTE pr = static_cast<BYTE>((r * lum) / 255);
                BYTE pg = static_cast<BYTE>((g * lum) / 255);
                BYTE pb = static_cast<BYTE>((b * lum) / 255);
                pixels[i] = (static_cast<DWORD>(lum) << 24) |
                            (static_cast<DWORD>(pr) << 16) |
                            (static_cast<DWORD>(pg) << 8) |
                            static_cast<DWORD>(pb);
            }
        }
    }

    SelectObject(memDc, oldFont);
    DeleteObject(font);
    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);

    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(maskBmp);
    DeleteObject(colorBmp);
    ReleaseDC(nullptr, screenDc);
    return icon;
}

STDMETHODIMP KeyKeyLangBarButton::GetIcon(HICON* phIcon) {
    if (!phIcon) {
        return E_INVALIDARG;
    }
    std::wstring glyph = m_owner ? m_owner->currentModeBadgeGlyph() : L"\u6CE8";
    *phIcon = CreateModeGlyphIcon(glyph, IsSystemTaskbarLightTheme());
    return (*phIcon != nullptr) ? S_OK : E_FAIL;
}

STDMETHODIMP KeyKeyLangBarButton::GetText(BSTR* pbstrText) {
    if (!pbstrText) {
        return E_INVALIDARG;
    }
    std::wstring glyph = m_owner ? m_owner->currentModeBadgeGlyph() : L"\u6CE8";
    *pbstrText = SysAllocString(glyph.c_str());
    return *pbstrText ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyLangBarButton::AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) {
    if (!punk || !pdwCookie) {
        return E_INVALIDARG;
    }
    if (!IsEqualIID(riid, IID_ITfLangBarItemSink)) {
        return CONNECT_E_CANNOTCONNECT;
    }
    if (m_sink) {
        return CONNECT_E_ADVISELIMIT;
    }
    HRESULT hr = punk->QueryInterface(IID_ITfLangBarItemSink, reinterpret_cast<void**>(&m_sink));
    if (SUCCEEDED(hr)) {
        *pdwCookie = m_sinkCookie;
    }
    return hr;
}

STDMETHODIMP KeyKeyLangBarButton::UnadviseSink(DWORD dwCookie) {
    if (dwCookie != m_sinkCookie || !m_sink) {
        return CONNECT_E_NOCONNECTION;
    }
    m_sink->Release();
    m_sink = nullptr;
    return S_OK;
}

} // namespace KeyKeyWin
