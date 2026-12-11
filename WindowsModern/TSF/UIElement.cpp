//
// UIElement.cpp
// ITfCandidateListUIElement implementation for fullscreen UILess TSF games.
//

#include "UIElement.h"
#include "ComServer.h"
#include "Guids.h"

#include <oleauto.h>
#include <algorithm>

namespace KeyKeyWin {

KeyKeyCandidateUIElement::KeyKeyCandidateUIElement()
    : m_refCount(1) {
    DllAddRef();
}

KeyKeyCandidateUIElement::~KeyKeyCandidateUIElement() {
    if (m_docMgr) {
        m_docMgr->Release();
        m_docMgr = nullptr;
    }
    DllRelease();
}

void KeyKeyCandidateUIElement::updateCandidates(const std::vector<std::wstring>& allCandidates,
                                                UINT currentPage,
                                                UINT pageSize,
                                                UINT pageLocalHighlight) {
    m_candidates = allCandidates;
    m_pageSize = (pageSize > 0) ? pageSize : 8;
    m_currentPage = currentPage;
    m_selection = currentPage * m_pageSize + pageLocalHighlight;
    if (m_selection >= m_candidates.size() && !m_candidates.empty()) {
        m_selection = static_cast<UINT>(m_candidates.size() - 1);
    }
}

void KeyKeyCandidateUIElement::setShownState(bool shown) {
    m_shown = shown ? TRUE : FALSE;
}

void KeyKeyCandidateUIElement::setShowCallback(ShowCallback cb) {
    m_onShowChanged = std::move(cb);
}

void KeyKeyCandidateUIElement::setDocumentMgr(ITfDocumentMgr* docMgr) {
    if (m_docMgr == docMgr) {
        return;
    }
    if (m_docMgr) {
        m_docMgr->Release();
    }
    m_docMgr = docMgr;
    if (m_docMgr) {
        m_docMgr->AddRef();
    }
}

STDMETHODIMP KeyKeyCandidateUIElement::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfUIElement) ||
        IsEqualIID(riid, IID_ITfCandidateListUIElement)) {
        *ppvObj = static_cast<ITfCandidateListUIElement*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyCandidateUIElement::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyCandidateUIElement::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyCandidateUIElement::GetDescription(BSTR* pbstrDescription) {
    if (!pbstrDescription) {
        return E_INVALIDARG;
    }
    *pbstrDescription = SysAllocString(L"KeyKey Candidate List");
    return *pbstrDescription ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetGUID(GUID* pguid) {
    if (!pguid) {
        return E_INVALIDARG;
    }
    *pguid = GUID_KeyKeyCandidateUIElement;
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::Show(BOOL bShow) {
    const bool wantShow = (bShow != FALSE);
    m_shown = wantShow ? TRUE : FALSE;
    if (m_onShowChanged) {
        m_onShowChanged(wantShow);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::IsShown(BOOL* pbShow) {
    if (!pbShow) {
        return E_INVALIDARG;
    }
    *pbShow = m_shown;
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetUpdatedFlags(DWORD* pdwFlags) {
    if (!pdwFlags) {
        return E_INVALIDARG;
    }
    *pdwFlags = TF_CLUIE_DOCUMENTMGR | TF_CLUIE_COUNT | TF_CLUIE_SELECTION |
                TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX | TF_CLUIE_CURRENTPAGE;
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetDocumentMgr(ITfDocumentMgr** ppdim) {
    if (!ppdim) {
        return E_INVALIDARG;
    }
    *ppdim = m_docMgr;
    if (m_docMgr) {
        m_docMgr->AddRef();
        return S_OK;
    }
    return S_FALSE;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetCount(UINT* puCount) {
    if (!puCount) {
        return E_INVALIDARG;
    }
    *puCount = static_cast<UINT>(m_candidates.size());
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetSelection(UINT* puIndex) {
    if (!puIndex) {
        return E_INVALIDARG;
    }
    *puIndex = m_selection;
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetString(UINT uIndex, BSTR* pstr) {
    if (!pstr) {
        return E_INVALIDARG;
    }
    if (uIndex >= m_candidates.size()) {
        *pstr = nullptr;
        return E_INVALIDARG;
    }
    *pstr = SysAllocString(m_candidates[uIndex].c_str());
    return *pstr ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetPageIndex(UINT* pIndex, UINT uSize, UINT* puPageCnt) {
    if (!puPageCnt) {
        return E_INVALIDARG;
    }
    UINT total = static_cast<UINT>(m_candidates.size());
    UINT pageCount = (total == 0) ? 0 : ((total + m_pageSize - 1) / m_pageSize);
    *puPageCnt = pageCount;
    if (pIndex && uSize > 0) {
        UINT toWrite = (std::min)(uSize, pageCount);
        for (UINT i = 0; i < toWrite; ++i) {
            pIndex[i] = i * m_pageSize;
        }
    }
    return S_OK;
}

STDMETHODIMP KeyKeyCandidateUIElement::SetPageIndex(UINT* /*pIndex*/, UINT /*uPageCnt*/) {
    return E_NOTIMPL;
}

STDMETHODIMP KeyKeyCandidateUIElement::GetCurrentPage(UINT* puPage) {
    if (!puPage) {
        return E_INVALIDARG;
    }
    *puPage = m_currentPage;
    return S_OK;
}

} // namespace KeyKeyWin
