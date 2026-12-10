//
// Registrar.cpp
// COM InprocServer32 and Windows 11 TSF profile & category registration.
//

#include "ComServer.h"
#include "Guids.h"
#include "Resource.h"

#include <msctf.h>
#include <objbase.h>
#include <strsafe.h>

#include <string>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kTipDescription = L"Yahoo! KeyKey (\u5947\u6469\u8F38\u5165\u6CD5)";
constexpr const wchar_t* kClsidName = L"Yahoo! KeyKey (Windows 11 TSF)";

std::wstring GuidToStringW(REFGUID guid) {
    wchar_t buf[64] = {};
    StringFromGUID2(guid, buf, ARRAYSIZE(buf));
    return std::wstring(buf);
}

HRESULT RegisterComServer(HINSTANCE hInst) {
    wchar_t modulePath[MAX_PATH] = {};
    if (GetModuleFileNameW(hInst, modulePath, MAX_PATH) == 0) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    HKEY hClsid = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CLASSES_ROOT, clsidKeyPath.c_str(), 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hClsid, nullptr);
    if (rc != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(rc);
    }

    RegSetValueExW(hClsid, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(kClsidName),
                   static_cast<DWORD>((wcslen(kClsidName) + 1) * sizeof(wchar_t)));

    HKEY hInproc = nullptr;
    rc = RegCreateKeyExW(hClsid, L"InprocServer32", 0, nullptr,
                         REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hInproc, nullptr);
    if (rc == ERROR_SUCCESS) {
        RegSetValueExW(hInproc, nullptr, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(modulePath),
                       static_cast<DWORD>((wcslen(modulePath) + 1) * sizeof(wchar_t)));
        const wchar_t* model = L"Apartment";
        RegSetValueExW(hInproc, L"ThreadingModel", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(model),
                       static_cast<DWORD>((wcslen(model) + 1) * sizeof(wchar_t)));
        RegCloseKey(hInproc);
    }
    RegCloseKey(hClsid);
    return HRESULT_FROM_WIN32(rc);
}

void UnregisterComServer() {
    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, clsidKeyPath.c_str());
}

const GUID* kRegisteredCategories[] = {
    &kGUID_TFCAT_TIP_KEYBOARD,
    &kGUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
    &kGUID_TFCAT_TIPCAP_SYSTRAYSUPPORT,
    &kGUID_TFCAT_TIPCAP_UIELEMENTENABLED,
    &kGUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT,
    &kGUID_TFCAT_TIPCAP_COMLESS,
    &kGUID_TFCAT_DISPLAYATTRIBUTEPROVIDER,
};

HRESULT RegisterTsfProfileAndCategories(HINSTANCE hInst) {
    HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool shouldUninit = SUCCEEDED(initHr);

    wchar_t modulePath[MAX_PATH] = {};
    GetModuleFileNameW(hInst, modulePath, MAX_PATH);

    ITfInputProcessorProfileMgr* profileMgr = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&profileMgr));
    if (SUCCEEDED(hr) && profileMgr) {
        hr = profileMgr->RegisterProfile(
            CLSID_KeyKeyTextService,
            kKeyKeyLangId,
            GUID_KeyKeyProfile,
            kTipDescription,
            static_cast<ULONG>(wcslen(kTipDescription)),
            modulePath,
            static_cast<ULONG>(wcslen(modulePath)),
            static_cast<ULONG>(-IDI_KEYKEY_MAIN),
            nullptr,
            0,
            TRUE,
            0);
        profileMgr->Release();
    }

    if (SUCCEEDED(hr)) {
        ITfCategoryMgr* catMgr = nullptr;
        hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                              IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr));
        if (SUCCEEDED(hr) && catMgr) {
            for (const GUID* cat : kRegisteredCategories) {
                HRESULT catHr = catMgr->RegisterCategory(CLSID_KeyKeyTextService, *cat, CLSID_KeyKeyTextService);
                if (FAILED(catHr) && SUCCEEDED(hr)) {
                    hr = catHr;
                }
            }
            catMgr->Release();
        }
    }

    if (shouldUninit) {
        CoUninitialize();
    }
    return hr;
}

HRESULT UnregisterTsfProfileAndCategories() {
    HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool shouldUninit = SUCCEEDED(initHr);

    ITfCategoryMgr* catMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr))) && catMgr) {
        for (const GUID* cat : kRegisteredCategories) {
            catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *cat, CLSID_KeyKeyTextService);
        }
        catMgr->Release();
    }

    ITfInputProcessorProfileMgr* profileMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&profileMgr))) && profileMgr) {
        profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, kKeyKeyLangId, GUID_KeyKeyProfile, 0);
        profileMgr->Release();
    }

    if (shouldUninit) {
        CoUninitialize();
    }
    return S_OK;
}

} // namespace

HRESULT RegisterTextServiceServer(HINSTANCE hInst) {
    HRESULT hr = RegisterComServer(hInst);
    if (FAILED(hr)) {
        return hr;
    }
    hr = RegisterTsfProfileAndCategories(hInst);
    if (FAILED(hr)) {
        UnregisterTsfProfileAndCategories();
        UnregisterComServer();
    }
    return hr;
}

HRESULT UnregisterTextServiceServer() {
    UnregisterTsfProfileAndCategories();
    UnregisterComServer();
    return S_OK;
}

} // namespace KeyKeyWin
