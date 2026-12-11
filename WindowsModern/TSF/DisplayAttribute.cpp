//
// DisplayAttribute.cpp
// Dual TSF inline composition display attributes (TF_LS_DOT + TF_LS_SOLID).
//

#include "DisplayAttribute.h"
#include "ComServer.h"
#include "Guids.h"

#include <oleauto.h>
#include <algorithm>
#include <mutex>
#include <new>
#include <vector>

namespace KeyKeyWin {

namespace {

struct SharedAttributeEntry {
    GUID guid;
    TF_DISPLAYATTRIBUTE attr;
};

std::mutex& AttributeOverrideMutex() {
    static std::mutex s_mutex;
    return s_mutex;
}

std::vector<SharedAttributeEntry>& AttributeOverrides() {
    static std::vector<SharedAttributeEntry> s_overrides;
    return s_overrides;
}

TF_DISPLAYATTRIBUTE LoadCurrentAttribute(const GUID& guid, const TF_DISPLAYATTRIBUTE& defaultAttr) {
    std::lock_guard<std::mutex> lock(AttributeOverrideMutex());
    for (const auto& entry : AttributeOverrides()) {
        if (IsEqualGUID(entry.guid, guid)) {
            return entry.attr;
        }
    }
    return defaultAttr;
}

void SaveAttributeOverride(const GUID& guid, const TF_DISPLAYATTRIBUTE& attr) {
    std::lock_guard<std::mutex> lock(AttributeOverrideMutex());
    for (auto& entry : AttributeOverrides()) {
        if (IsEqualGUID(entry.guid, guid)) {
            entry.attr = attr;
            return;
        }
    }
    AttributeOverrides().push_back(SharedAttributeEntry{guid, attr});
}

void ClearAttributeOverride(const GUID& guid) {
    std::lock_guard<std::mutex> lock(AttributeOverrideMutex());
    auto& vec = AttributeOverrides();
    vec.erase(
        std::remove_if(vec.begin(), vec.end(), [&](const SharedAttributeEntry& entry) {
            return IsEqualGUID(entry.guid, guid) != FALSE;
        }),
        vec.end());
}

} // namespace

TF_DISPLAYATTRIBUTE KeyKeyDisplayAttributeInfo::InputDefaultAttribute() {
    TF_DISPLAYATTRIBUTE da = {};
    da.crText.type = TF_CT_NONE;
    da.crBk.type = TF_CT_NONE;
    da.lsStyle = TF_LS_DOT;
    da.fBoldLine = FALSE;
    da.crLine.type = TF_CT_NONE;
    da.bAttr = TF_ATTR_INPUT;
    return da;
}

TF_DISPLAYATTRIBUTE KeyKeyDisplayAttributeInfo::TargetDefaultAttribute() {
    TF_DISPLAYATTRIBUTE da = {};
    da.crText.type = TF_CT_NONE;
    da.crBk.type = TF_CT_NONE;
    da.lsStyle = TF_LS_SOLID;
    da.fBoldLine = TRUE;
    da.crLine.type = TF_CT_NONE;
    da.bAttr = TF_ATTR_TARGET_CONVERTED;
    return da;
}

KeyKeyDisplayAttributeInfo::KeyKeyDisplayAttributeInfo(const GUID& guid,
                                                       const std::wstring& description,
                                                       const TF_DISPLAYATTRIBUTE& defaultAttr)
    : m_refCount(1)
    , m_guid(guid)
    , m_description(description)
    , m_defaultAttr(defaultAttr) {
    DllAddRef();
}

KeyKeyDisplayAttributeInfo::~KeyKeyDisplayAttributeInfo() {
    DllRelease();
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDisplayAttributeInfo)) {
        *ppvObj = static_cast<ITfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyDisplayAttributeInfo::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyDisplayAttributeInfo::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::GetGUID(GUID* pguid) {
    if (!pguid) {
        return E_INVALIDARG;
    }
    *pguid = m_guid;
    return S_OK;
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::GetDescription(BSTR* pbstrDesc) {
    if (!pbstrDesc) {
        return E_INVALIDARG;
    }
    *pbstrDesc = SysAllocString(m_description.c_str());
    return *pbstrDesc ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) {
    if (!pda) {
        return E_INVALIDARG;
    }
    *pda = LoadCurrentAttribute(m_guid, m_defaultAttr);
    return S_OK;
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) {
    if (!pda) {
        return E_INVALIDARG;
    }
    SaveAttributeOverride(m_guid, *pda);
    return S_OK;
}

STDMETHODIMP KeyKeyDisplayAttributeInfo::Reset() {
    ClearAttributeOverride(m_guid);
    return S_OK;
}

// ---------------------------------------------------------------------------
// KeyKeyEnumDisplayAttributeInfo
// ---------------------------------------------------------------------------

KeyKeyEnumDisplayAttributeInfo::KeyKeyEnumDisplayAttributeInfo()
    : m_refCount(1)
    , m_index(0) {
    DllAddRef();
}

KeyKeyEnumDisplayAttributeInfo::~KeyKeyEnumDisplayAttributeInfo() {
    DllRelease();
}

STDMETHODIMP KeyKeyEnumDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IEnumTfDisplayAttributeInfo)) {
        *ppvObj = static_cast<IEnumTfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyEnumDisplayAttributeInfo::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyEnumDisplayAttributeInfo::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyEnumDisplayAttributeInfo::Clone(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) {
        return E_INVALIDARG;
    }
    *ppEnum = nullptr;
    auto* clone = new (std::nothrow) KeyKeyEnumDisplayAttributeInfo();
    if (!clone) {
        return E_OUTOFMEMORY;
    }
    clone->m_index = m_index;
    *ppEnum = clone;
    return S_OK;
}

STDMETHODIMP KeyKeyEnumDisplayAttributeInfo::Next(ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) {
    if (pcFetched) {
        *pcFetched = 0;
    }
    if (!rgInfo && ulCount > 0) {
        return E_INVALIDARG;
    }

    ULONG fetched = 0;
    while (fetched < ulCount && m_index < 2) {
        ITfDisplayAttributeInfo* info = nullptr;
        if (m_index == 0) {
            info = new (std::nothrow) KeyKeyDisplayAttributeInfo(
                GUID_KeyKeyDisplayAttrInput,
                L"KeyKey Composing Input",
                KeyKeyDisplayAttributeInfo::InputDefaultAttribute());
        } else {
            info = new (std::nothrow) KeyKeyDisplayAttributeInfo(
                GUID_KeyKeyDisplayAttrTarget,
                L"KeyKey Active Target Clause",
                KeyKeyDisplayAttributeInfo::TargetDefaultAttribute());
        }
        if (!info) {
            for (ULONG i = 0; i < fetched; ++i) {
                rgInfo[i]->Release();
                rgInfo[i] = nullptr;
            }
            return E_OUTOFMEMORY;
        }
        rgInfo[fetched++] = info;
        ++m_index;
    }

    if (pcFetched) {
        *pcFetched = fetched;
    }
    return (fetched == ulCount) ? S_OK : S_FALSE;
}

STDMETHODIMP KeyKeyEnumDisplayAttributeInfo::Reset() {
    m_index = 0;
    return S_OK;
}

STDMETHODIMP KeyKeyEnumDisplayAttributeInfo::Skip(ULONG ulCount) {
    const ULONG remaining = (m_index < 2) ? (2 - m_index) : 0;
    if (ulCount > remaining) {
        m_index = 2;
        return S_FALSE;
    }
    m_index += ulCount;
    return S_OK;
}

} // namespace KeyKeyWin
