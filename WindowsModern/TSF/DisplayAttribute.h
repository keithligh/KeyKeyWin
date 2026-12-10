//
// DisplayAttribute.h
// Dual TSF inline composition display attributes (dotted composing + solid target clause).
//

#pragma once

#include <msctf.h>
#include <string>

namespace KeyKeyWin {

class KeyKeyDisplayAttributeInfo final : public ITfDisplayAttributeInfo {
public:
    KeyKeyDisplayAttributeInfo(const GUID& guid,
                               const std::wstring& description,
                               const TF_DISPLAYATTRIBUTE& defaultAttr);
    ~KeyKeyDisplayAttributeInfo();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfDisplayAttributeInfo
    STDMETHODIMP GetGUID(GUID* pguid) override;
    STDMETHODIMP GetDescription(BSTR* pbstrDesc) override;
    STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) override;
    STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) override;
    STDMETHODIMP Reset() override;

    static TF_DISPLAYATTRIBUTE InputDefaultAttribute();
    static TF_DISPLAYATTRIBUTE TargetDefaultAttribute();

private:
    volatile LONG m_refCount;
    GUID m_guid;
    std::wstring m_description;
    TF_DISPLAYATTRIBUTE m_defaultAttr;
    TF_DISPLAYATTRIBUTE m_currentAttr;
};

class KeyKeyEnumDisplayAttributeInfo final : public IEnumTfDisplayAttributeInfo {
public:
    KeyKeyEnumDisplayAttributeInfo();
    ~KeyKeyEnumDisplayAttributeInfo();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IEnumTfDisplayAttributeInfo
    STDMETHODIMP Clone(IEnumTfDisplayAttributeInfo** ppEnum) override;
    STDMETHODIMP Next(ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) override;
    STDMETHODIMP Reset() override;
    STDMETHODIMP Skip(ULONG ulCount) override;

private:
    volatile LONG m_refCount;
    ULONG m_index;
};

} // namespace KeyKeyWin
