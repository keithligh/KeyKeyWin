//
// ComServer.cpp
// In-process COM server exports and IClassFactory for KeyKeyTextService.
//

#include "ComServer.h"
#include "Guids.h"
#include "TextService.h"

#include <new>

namespace KeyKeyWin {

HINSTANCE g_hInstance = nullptr;
static volatile LONG g_dllRefCount = 0;

void DllAddRef() {
    InterlockedIncrement(&g_dllRefCount);
}

void DllRelease() {
    InterlockedDecrement(&g_dllRefCount);
}

LONG DllRefCount() {
    return InterlockedCompareExchange(&g_dllRefCount, 0, 0);
}

class KeyKeyClassFactory final : public IClassFactory {
public:
    KeyKeyClassFactory() : m_refCount(1) {
        DllAddRef();
    }

    ~KeyKeyClassFactory() {
        DllRelease();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override {
        if (!ppvObj) {
            return E_INVALIDARG;
        }
        *ppvObj = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppvObj = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
    }

    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_refCount);
        if (c == 0) {
            delete this;
        }
        return static_cast<ULONG>(c);
    }

    STDMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObj) override {
        if (!ppvObj) {
            return E_INVALIDARG;
        }
        *ppvObj = nullptr;
        if (pUnkOuter != nullptr) {
            return CLASS_E_NOAGGREGATION;
        }

        auto* service = new (std::nothrow) KeyKeyTextService();
        if (!service) {
            return E_OUTOFMEMORY;
        }

        HRESULT hr = service->QueryInterface(riid, ppvObj);
        service->Release();
        return hr;
    }

    STDMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) {
            DllAddRef();
        } else {
            DllRelease();
        }
        return S_OK;
    }

private:
    volatile LONG m_refCount;
};

} // namespace KeyKeyWin

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD dwReason, LPVOID /*lpReserved*/) {
    if (dwReason == DLL_PROCESS_ATTACH) {
        KeyKeyWin::g_hInstance = hInstance;
        DisableThreadLibraryCalls(hInstance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) {
        return E_INVALIDARG;
    }
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, KeyKeyWin::CLSID_KeyKeyTextService)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    auto* factory = new (std::nothrow) KeyKeyWin::KeyKeyClassFactory();
    if (!factory) {
        return E_OUTOFMEMORY;
    }
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow(void) {
    return (KeyKeyWin::DllRefCount() == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer(void) {
    return KeyKeyWin::RegisterTextServiceServer(KeyKeyWin::g_hInstance);
}

STDAPI DllUnregisterServer(void) {
    return KeyKeyWin::UnregisterTextServiceServer();
}
