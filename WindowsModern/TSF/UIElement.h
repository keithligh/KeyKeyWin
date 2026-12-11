//
// UIElement.h
// ITfCandidateListUIElement implementation for fullscreen DirectX/UILess TSF hosts.
//

#pragma once

#include <msctf.h>
#include <functional>
#include <string>
#include <vector>

namespace KeyKeyWin {

class KeyKeyCandidateUIElement final : public ITfCandidateListUIElement {
public:
    using ShowCallback = std::function<void(bool show)>;

    KeyKeyCandidateUIElement();
    ~KeyKeyCandidateUIElement();

    void updateCandidates(const std::vector<std::wstring>& allCandidates,
                          UINT currentPage,
                          UINT pageSize,
                          UINT pageLocalHighlight);
    void setShownState(bool shown);
    void setShowCallback(ShowCallback cb);

    void setDocumentMgr(ITfDocumentMgr* docMgr);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfUIElement
    STDMETHODIMP GetDescription(BSTR* pbstrDescription) override;
    STDMETHODIMP GetGUID(GUID* pguid) override;
    STDMETHODIMP Show(BOOL bShow) override;
    STDMETHODIMP IsShown(BOOL* pbShow) override;

    // ITfCandidateListUIElement
    STDMETHODIMP GetUpdatedFlags(DWORD* pdwFlags) override;
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr** ppdim) override;
    STDMETHODIMP GetCount(UINT* puCount) override;
    STDMETHODIMP GetSelection(UINT* puIndex) override;
    STDMETHODIMP GetString(UINT uIndex, BSTR* pstr) override;
    STDMETHODIMP GetPageIndex(UINT* pIndex, UINT uSize, UINT* puPageCnt) override;
    STDMETHODIMP SetPageIndex(UINT* pIndex, UINT uPageCnt) override;
    STDMETHODIMP GetCurrentPage(UINT* puPage) override;

private:
    volatile LONG m_refCount;
    ITfDocumentMgr* m_docMgr = nullptr;
    std::vector<std::wstring> m_candidates;
    UINT m_currentPage = 0;
    UINT m_pageSize = 8;
    UINT m_selection = 0;
    BOOL m_shown = FALSE;
    ShowCallback m_onShowChanged;
};

} // namespace KeyKeyWin
