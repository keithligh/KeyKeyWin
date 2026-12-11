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

#include <algorithm>
#include <string>
#include <vector>

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kTipDescription = L"KeyKey";
constexpr const wchar_t* kClsidName = L"KeyKey (Windows 11 TSF)";
constexpr const wchar_t* kThreadingModel = L"Apartment";

std::wstring GuidToStringW(REFGUID guid) {
    wchar_t buf[64] = {};
    StringFromGUID2(guid, buf, ARRAYSIZE(buf));
    return std::wstring(buf);
}

void RecordFirstFailure(HRESULT& firstFailure, HRESULT candidate) {
    if (FAILED(candidate) && SUCCEEDED(firstFailure)) {
        firstFailure = candidate;
    }
}

bool IsAbsentRegistrationHr(HRESULT hr) {
    return hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
           hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
}

HRESULT WriteRegSzValue(HKEY hKey, const wchar_t* valueName, const std::wstring& value) {
    const size_t cbSize = (value.size() + 1) * sizeof(wchar_t);
    if (cbSize > MAXDWORD) {
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    }
    LONG rc = RegSetValueExW(hKey, valueName, 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(value.c_str()),
                             static_cast<DWORD>(cbSize));
    return HRESULT_FROM_WIN32(rc);
}

bool ReadRegSzValue(HKEY hKey, const wchar_t* valueName, std::wstring& outValue) {
    outValue.clear();
    DWORD type = 0;
    DWORD cbData = 0;
    LONG rc = RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &cbData);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        return false;
    }
    if (cbData == 0) {
        return true;
    }
    std::vector<wchar_t> buf((cbData / sizeof(wchar_t)) + 2, L'\0');
    DWORD cbRead = static_cast<DWORD>((buf.size() - 1) * sizeof(wchar_t));
    rc = RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cbRead);
    if (rc != ERROR_SUCCESS) {
        return false;
    }
    outValue.assign(buf.data());
    return true;
}

struct ComRegistrationSnapshot {
    bool clsidExisted = false;
    bool clsidDefaultExisted = false;
    std::wstring prevClsidDefault;

    bool inprocExisted = false;
    bool inprocDefaultExisted = false;
    std::wstring prevInprocDefault;
    bool threadingModelExisted = false;
    std::wstring prevThreadingModel;
};

ComRegistrationSnapshot CaptureComSnapshot(HKEY classesRoot) {
    ComRegistrationSnapshot snap;
    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    HKEY hClsid = nullptr;
    if (RegOpenKeyExW(classesRoot, clsidKeyPath.c_str(), 0, KEY_READ, &hClsid) != ERROR_SUCCESS) {
        return snap;
    }
    snap.clsidExisted = true;
    snap.clsidDefaultExisted = ReadRegSzValue(hClsid, nullptr, snap.prevClsidDefault);

    HKEY hInproc = nullptr;
    if (RegOpenKeyExW(hClsid, L"InprocServer32", 0, KEY_READ, &hInproc) == ERROR_SUCCESS) {
        snap.inprocExisted = true;
        snap.inprocDefaultExisted = ReadRegSzValue(hInproc, nullptr, snap.prevInprocDefault);
        snap.threadingModelExisted = ReadRegSzValue(hInproc, L"ThreadingModel", snap.prevThreadingModel);
        RegCloseKey(hInproc);
    }
    RegCloseKey(hClsid);
    return snap;
}

void RestoreComSnapshot(HKEY classesRoot, const ComRegistrationSnapshot& snap) {
    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    if (!snap.clsidExisted) {
        RegDeleteTreeW(classesRoot, clsidKeyPath.c_str());
        return;
    }

    HKEY hClsid = nullptr;
    if (RegCreateKeyExW(classesRoot, clsidKeyPath.c_str(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hClsid, nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (snap.clsidDefaultExisted) {
        WriteRegSzValue(hClsid, nullptr, snap.prevClsidDefault);
    } else {
        RegDeleteValueW(hClsid, nullptr);
    }

    if (!snap.inprocExisted) {
        RegDeleteTreeW(hClsid, L"InprocServer32");
    } else {
        HKEY hInproc = nullptr;
        if (RegCreateKeyExW(hClsid, L"InprocServer32", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hInproc, nullptr) == ERROR_SUCCESS) {
            if (snap.inprocDefaultExisted) {
                WriteRegSzValue(hInproc, nullptr, snap.prevInprocDefault);
            } else {
                RegDeleteValueW(hInproc, nullptr);
            }
            if (snap.threadingModelExisted) {
                WriteRegSzValue(hInproc, L"ThreadingModel", snap.prevThreadingModel);
            } else {
                RegDeleteValueW(hInproc, L"ThreadingModel");
            }
            RegCloseKey(hInproc);
        }
    }
    RegCloseKey(hClsid);
}

HRESULT RegisterComServer(HKEY classesRoot, const std::wstring& modulePath) {
    if (modulePath.empty()) {
        return E_INVALIDARG;
    }

    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    HKEY hClsid = nullptr;
    LONG rc = RegCreateKeyExW(classesRoot, clsidKeyPath.c_str(), 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hClsid, nullptr);
    if (rc != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(rc);
    }

    HRESULT firstError = S_OK;
    RecordFirstFailure(firstError, WriteRegSzValue(hClsid, nullptr, kClsidName));

    HKEY hInproc = nullptr;
    rc = RegCreateKeyExW(hClsid, L"InprocServer32", 0, nullptr,
                         REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hInproc, nullptr);
    if (rc != ERROR_SUCCESS) {
        RecordFirstFailure(firstError, HRESULT_FROM_WIN32(rc));
    } else {
        RecordFirstFailure(firstError, WriteRegSzValue(hInproc, nullptr, modulePath));
        RecordFirstFailure(firstError, WriteRegSzValue(hInproc, L"ThreadingModel", kThreadingModel));
        RegCloseKey(hInproc);
    }

    RegCloseKey(hClsid);
    return firstError;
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

// Retired PR #1 typo categories cleaned up best-effort on upgrade/uninstall.
const GUID* kRetiredLegacyCategories[] = {
    &GUID_TFCAT_TIPCAP_SECUREMODE,
    &GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION,
};

std::vector<GUID> QueryRegisteredCategories(ITfCategoryMgr* catMgr) {
    std::vector<GUID> existing;
    if (!catMgr) {
        return existing;
    }
    IEnumGUID* enumGuid = nullptr;
    if (SUCCEEDED(catMgr->EnumCategoriesInItem(CLSID_KeyKeyTextService, &enumGuid)) && enumGuid) {
        GUID g = {};
        ULONG fetched = 0;
        while (enumGuid->Next(1, &g, &fetched) == S_OK && fetched == 1) {
            existing.push_back(g);
        }
        enumGuid->Release();
    }
    return existing;
}

bool ContainsGuid(const std::vector<GUID>& list, REFGUID target) {
    for (const auto& g : list) {
        if (IsEqualGUID(g, target)) {
            return true;
        }
    }
    return false;
}

bool IsTsfProfileKeyPresentInRegistry() {
    wchar_t langSubkey[32] = {};
    StringCchPrintfW(langSubkey, ARRAYSIZE(langSubkey), L"0x%08x", static_cast<unsigned int>(kKeyKeyLangId));
    std::wstring path = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" +
                        GuidToStringW(CLSID_KeyKeyTextService) +
                        L"\\LanguageProfile\\" + langSubkey + L"\\" +
                        GuidToStringW(GUID_KeyKeyProfile);
    HKEY hKey = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &hKey);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return true;
    }
    return rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND;
}

HRESULT RegisterTsfProfileAndCategories(const std::wstring& modulePath, const ComRegistrationSnapshot& comSnap) {
    HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool shouldUninit = SUCCEEDED(initHr);
    if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) {
        return initHr;
    }

    ITfInputProcessorProfileMgr* profileMgr = nullptr;
    ITfCategoryMgr* catMgr = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&profileMgr));
    if (SUCCEEDED(hr) && !profileMgr) {
        hr = E_FAIL;
    }
    if (SUCCEEDED(hr)) {
        hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                              IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr));
        if (SUCCEEDED(hr) && !catMgr) {
            hr = E_FAIL;
        }
    }

    if (SUCCEEDED(hr)) {
        TF_INPUTPROCESSORPROFILE existingProfile = {};
        const bool profileExisted = SUCCEEDED(profileMgr->GetProfile(
            TF_PROFILETYPE_INPUTPROCESSOR,
            kKeyKeyLangId,
            CLSID_KeyKeyTextService,
            GUID_KeyKeyProfile,
            nullptr,
            &existingProfile));
        const BOOL prevEnabled = (!profileExisted || (existingProfile.dwFlags & TF_IPP_FLAG_ENABLED) != 0) ? TRUE : FALSE;
        const std::vector<GUID> preExistingCats = QueryRegisteredCategories(catMgr);

        bool profileRegisteredNow = false;
        std::vector<const GUID*> newlyAddedCats;

        hr = profileMgr->RegisterProfile(
            CLSID_KeyKeyTextService,
            kKeyKeyLangId,
            GUID_KeyKeyProfile,
            kTipDescription,
            static_cast<ULONG>(wcslen(kTipDescription)),
            modulePath.c_str(),
            static_cast<ULONG>(modulePath.size()),
            static_cast<ULONG>(-IDI_KEYKEY_MAIN),
            nullptr,
            0,
            TRUE,
            0);
        if (SUCCEEDED(hr)) {
            profileRegisteredNow = true;
            for (const GUID* cat : kRegisteredCategories) {
                const bool alreadyHadCat = ContainsGuid(preExistingCats, *cat);
                HRESULT catHr = catMgr->RegisterCategory(CLSID_KeyKeyTextService, *cat, CLSID_KeyKeyTextService);
                if (FAILED(catHr)) {
                    hr = catHr;
                    break;
                }
                if (!alreadyHadCat) {
                    newlyAddedCats.push_back(cat);
                }
            }
        }

        if (FAILED(hr)) {
            for (const GUID* addedCat : newlyAddedCats) {
                catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *addedCat, CLSID_KeyKeyTextService);
            }
            if (profileRegisteredNow) {
                if (!profileExisted) {
                    profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, kKeyKeyLangId, GUID_KeyKeyProfile, 0);
                } else if (comSnap.inprocDefaultExisted && !comSnap.prevInprocDefault.empty()) {
                    profileMgr->RegisterProfile(
                        CLSID_KeyKeyTextService,
                        kKeyKeyLangId,
                        GUID_KeyKeyProfile,
                        kTipDescription,
                        static_cast<ULONG>(wcslen(kTipDescription)),
                        comSnap.prevInprocDefault.c_str(),
                        static_cast<ULONG>(comSnap.prevInprocDefault.size()),
                        static_cast<ULONG>(-IDI_KEYKEY_MAIN),
                        nullptr,
                        0,
                        prevEnabled,
                        0);
                }
            }
        } else {
            for (const GUID* legacyCat : kRetiredLegacyCategories) {
                if (ContainsGuid(preExistingCats, *legacyCat)) {
                    catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *legacyCat, CLSID_KeyKeyTextService);
                }
            }
        }
    }

    if (catMgr) {
        catMgr->Release();
    }
    if (profileMgr) {
        profileMgr->Release();
    }
    if (shouldUninit) {
        CoUninitialize();
    }
    return hr;
}

HRESULT UnregisterTsfProfileAndCategories() {
    HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool shouldUninit = SUCCEEDED(initHr);
    if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) {
        return initHr;
    }

    HRESULT firstError = S_OK;

    ITfCategoryMgr* catMgr = nullptr;
    HRESULT hrCatMgr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr));
    if (FAILED(hrCatMgr) || !catMgr) {
        RecordFirstFailure(firstError, FAILED(hrCatMgr) ? hrCatMgr : E_FAIL);
    } else {
        const std::vector<GUID> existingCats = QueryRegisteredCategories(catMgr);
        for (const GUID* cat : kRegisteredCategories) {
            const bool wasPresent = ContainsGuid(existingCats, *cat);
            HRESULT catHr = catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *cat, CLSID_KeyKeyTextService);
            if (FAILED(catHr) && !IsAbsentRegistrationHr(catHr) &&
                !(!wasPresent && (catHr == E_INVALIDARG || catHr == E_FAIL))) {
                RecordFirstFailure(firstError, catHr);
            }
        }
        for (const GUID* legacyCat : kRetiredLegacyCategories) {
            if (ContainsGuid(existingCats, *legacyCat)) {
                catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *legacyCat, CLSID_KeyKeyTextService);
            }
        }
        catMgr->Release();
    }

    ITfInputProcessorProfileMgr* profileMgr = nullptr;
    HRESULT hrProfMgr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&profileMgr));
    if (FAILED(hrProfMgr) || !profileMgr) {
        RecordFirstFailure(firstError, FAILED(hrProfMgr) ? hrProfMgr : E_FAIL);
    } else {
        TF_INPUTPROCESSORPROFILE existingProfile = {};
        const bool profilePresent =
            SUCCEEDED(profileMgr->GetProfile(
                TF_PROFILETYPE_INPUTPROCESSOR,
                kKeyKeyLangId,
                CLSID_KeyKeyTextService,
                GUID_KeyKeyProfile,
                nullptr,
                &existingProfile)) ||
            IsTsfProfileKeyPresentInRegistry();

        HRESULT profHr = profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, kKeyKeyLangId, GUID_KeyKeyProfile, 0);
        if (FAILED(profHr) && !IsAbsentRegistrationHr(profHr) &&
            !(!profilePresent && (profHr == E_INVALIDARG || profHr == E_FAIL))) {
            RecordFirstFailure(firstError, profHr);
        }
        profileMgr->Release();
    }

    if (shouldUninit) {
        CoUninitialize();
    }
    return firstError;
}

} // namespace

HRESULT GetModuleFullPath(HINSTANCE hInst, std::wstring& outPath) {
    outPath.clear();
    size_t cap = MAX_PATH;
    constexpr size_t kMaxCap = 32768;
    while (cap <= kMaxCap) {
        std::wstring buf(cap, L'\0');
        SetLastError(ERROR_SUCCESS);
        DWORD len = GetModuleFileNameW(hInst, &buf[0], static_cast<DWORD>(buf.size()));
        DWORD err = GetLastError();
        if (len == 0) {
            return (err != ERROR_SUCCESS) ? HRESULT_FROM_WIN32(err) : E_FAIL;
        }
        if (len < buf.size() && err != ERROR_INSUFFICIENT_BUFFER) {
            buf.resize(len);
            outPath = std::move(buf);
            return S_OK;
        }
        if (cap == kMaxCap) {
            return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        }
        cap = (std::min)(kMaxCap, cap * 2);
    }
    return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
}

HRESULT RegisterTextServiceAtRoot(HKEY classesRoot,
                                  const std::wstring& modulePath,
                                  const std::function<HRESULT(const std::wstring&)>& registerTsfFn) {
    if (modulePath.empty()) {
        return E_INVALIDARG;
    }
    const ComRegistrationSnapshot comSnap = CaptureComSnapshot(classesRoot);
    HRESULT hr = RegisterComServer(classesRoot, modulePath);
    if (FAILED(hr)) {
        RestoreComSnapshot(classesRoot, comSnap);
        return hr;
    }
    if (registerTsfFn) {
        hr = registerTsfFn(modulePath);
        if (FAILED(hr)) {
            RestoreComSnapshot(classesRoot, comSnap);
            return hr;
        }
    }
    return S_OK;
}

HRESULT UnregisterComServerAtRoot(HKEY classesRoot) {
    std::wstring clsidKeyPath = L"CLSID\\" + GuidToStringW(CLSID_KeyKeyTextService);
    LONG rc = RegDeleteTreeW(classesRoot, clsidKeyPath.c_str());
    if (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) {
        return S_OK;
    }
    return HRESULT_FROM_WIN32(rc);
}

HRESULT RegisterTextServiceServer(HINSTANCE hInst) {
    std::wstring modulePath;
    HRESULT hr = GetModuleFullPath(hInst, modulePath);
    if (FAILED(hr)) {
        return hr;
    }
    const ComRegistrationSnapshot comSnap = CaptureComSnapshot(HKEY_CLASSES_ROOT);
    hr = RegisterComServer(HKEY_CLASSES_ROOT, modulePath);
    if (FAILED(hr)) {
        RestoreComSnapshot(HKEY_CLASSES_ROOT, comSnap);
        return hr;
    }
    hr = RegisterTsfProfileAndCategories(modulePath, comSnap);
    if (FAILED(hr)) {
        RestoreComSnapshot(HKEY_CLASSES_ROOT, comSnap);
        return hr;
    }
    return S_OK;
}

HRESULT UnregisterTextServiceServer() {
    HRESULT hrTsf = UnregisterTsfProfileAndCategories();
    HRESULT hrCom = UnregisterComServerAtRoot(HKEY_CLASSES_ROOT);
    if (FAILED(hrTsf)) {
        return hrTsf;
    }
    return hrCom;
}

} // namespace KeyKeyWin
