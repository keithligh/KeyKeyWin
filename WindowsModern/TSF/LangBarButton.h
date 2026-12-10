//
// LangBarButton.h
// Windows 11 taskbar system tray input mode indicator (GUID_LBI_INPUTMODE) & context menu.
//

#pragma once

#include <msctf.h>
#include <string>

namespace KeyKeyWin {

class KeyKeyTextService;

class KeyKeyLangBarButton final : public ITfLangBarItemButton, public ITfSource {
public:
    explicit KeyKeyLangBarButton(KeyKeyTextService* owner);
    ~KeyKeyLangBarButton();

    void notifyUpdate();
    void detachOwner();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfLangBarItem
    STDMETHODIMP GetInfo(TF_LANGBARITEMINFO* pInfo) override;
    STDMETHODIMP GetStatus(DWORD* pdwStatus) override;
    STDMETHODIMP Show(BOOL fShow) override;
    STDMETHODIMP GetTooltipString(BSTR* pbstrToolTip) override;

    // ITfLangBarItemButton
    STDMETHODIMP OnClick(TfLBIClick click, POINT pt, const RECT* prcArea) override;
    STDMETHODIMP InitMenu(ITfMenu* pMenu) override;
    STDMETHODIMP OnMenuSelect(UINT wID) override;
    STDMETHODIMP GetIcon(HICON* phIcon) override;
    STDMETHODIMP GetText(BSTR* pbstrText) override;

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) override;
    STDMETHODIMP UnadviseSink(DWORD dwCookie) override;

    static HICON CreateModeGlyphIcon(const std::wstring& glyph, bool lightTaskbar);

private:
    volatile LONG m_refCount;
    KeyKeyTextService* m_owner;
    ITfLangBarItemSink* m_sink = nullptr;
    DWORD m_sinkCookie = 1;
};

} // namespace KeyKeyWin
