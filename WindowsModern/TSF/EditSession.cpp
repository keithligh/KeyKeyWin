//
// EditSession.cpp
//

#include "EditSession.h"
#include "ComServer.h"

#include <new>

namespace KeyKeyWin {

KeyKeyEditSession::KeyKeyEditSession(Callback cb)
    : m_refCount(1)
    , m_callback(std::move(cb)) {
    DllAddRef();
}

KeyKeyEditSession::~KeyKeyEditSession() {
    DllRelease();
}

STDMETHODIMP KeyKeyEditSession::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession)) {
        *ppvObj = static_cast<ITfEditSession*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyEditSession::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyEditSession::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyEditSession::DoEditSession(TfEditCookie ec) {
    if (!m_callback) {
        return S_OK;
    }
    try {
        return m_callback(ec);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}

} // namespace KeyKeyWin
