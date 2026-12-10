//
// EditSession.h
// Synchronous/asynchronous ITfEditSession helper for composition updates and caret bounds.
//

#pragma once

#include <msctf.h>
#include <functional>

namespace KeyKeyWin {

class KeyKeyEditSession final : public ITfEditSession {
public:
    using Callback = std::function<HRESULT(TfEditCookie ec)>;

    explicit KeyKeyEditSession(Callback cb);
    ~KeyKeyEditSession();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfEditSession
    STDMETHODIMP DoEditSession(TfEditCookie ec) override;

private:
    volatile LONG m_refCount;
    Callback m_callback;
};

} // namespace KeyKeyWin
