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

bool IsTsfProfileKeyPresentInRegistry(LANGID langId) {
    wchar_t langSubkey[32] = {};
    StringCchPrintfW(langSubkey, ARRAYSIZE(langSubkey), L"0x%08x", static_cast<unsigned int>(langId));
    std::wstring path = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" +
                        GuidToStringW(CLSID_KeyKeyTextService) +
                        L"\\LanguageProfile\\" + langSubkey + L"\\" +
                        GuidToStringW(GUID_KeyKeyProfile);
    // TSF stores machine TIP profiles in the 64-bit HKLM view; probe KEY_WOW64_64KEY first
    // (plus KEY_WOW64_32KEY fallback) so 32-bit KeyKeyTSF32.dll never misses 64-bit CTF\TIP keys.
    for (REGSAM view : {static_cast<REGSAM>(KEY_WOW64_64KEY), static_cast<REGSAM>(KEY_WOW64_32KEY)}) {
        HKEY hKey = nullptr;
        LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ | view, &hKey);
        if (rc == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return true;
        }
        if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) {
            return true;
        }
    }
    return false;
}

bool IsTsfTipTreeAbsentInRegistry(HKEY root) {
    const std::wstring tipClsidPath = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" + GuidToStringW(CLSID_KeyKeyTextService);
    for (REGSAM view : {static_cast<REGSAM>(KEY_WOW64_64KEY), static_cast<REGSAM>(KEY_WOW64_32KEY)}) {
        HKEY hKey = nullptr;
        LONG rc = RegOpenKeyExW(root, tipClsidPath.c_str(), 0, KEY_READ | view, &hKey);
        if (rc == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return false;
        }
        if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) {
            return false;
        }
    }
    return true;
}

HRESULT OpenMachineClassesRoot(REGSAM samDesired, HKEY& outKey) {
    outKey = nullptr;
    // Open HKLM\SOFTWARE\Classes explicitly (never merged HKEY_CLASSES_ROOT) so a stale
    // HKCU\Software\Classes\CLSID shadow key cannot hijack reads or writes. Deliberately omit
    // KEY_WOW64_64KEY so 64-bit KeyKeyTSF64.dll targets 64-bit CLSID and 32-bit KeyKeyTSF32.dll
    // targets Wow6432Node\CLSID via native WOW64 redirection.
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes", 0, samDesired, &outKey);
    return HRESULT_FROM_WIN32(rc);
}

HRESULT DeleteTipSubtreeForView(HKEY root, const std::wstring& clsidStr, REGSAM wow64Flag) {
    // Never request DELETE or KEY_SET_VALUE on Windows' TrustedInstaller-owned parent key
    // HKLM\SOFTWARE\Microsoft\CTF\TIP. Open only our own {CLSID} subkey, wipe its children
    // via RegDeleteTreeW, close it, and remove the empty {CLSID} key with RegDeleteKeyExW.
    const std::wstring tipClsidPath = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" + clsidStr;
    HKEY hTipClsid = nullptr;
    LONG openRc = RegOpenKeyExW(
        root,
        tipClsidPath.c_str(),
        0,
        DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | wow64Flag,
        &hTipClsid);
    if (openRc == ERROR_FILE_NOT_FOUND || openRc == ERROR_PATH_NOT_FOUND) {
        return S_OK;
    }
    if (openRc != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(openRc);
    }
    LONG treeRc = RegDeleteTreeW(hTipClsid, nullptr);
    RegCloseKey(hTipClsid);
    if (treeRc != ERROR_SUCCESS && treeRc != ERROR_FILE_NOT_FOUND && treeRc != ERROR_PATH_NOT_FOUND) {
        return HRESULT_FROM_WIN32(treeRc);
    }
    LONG delRc = RegDeleteKeyExW(root, tipClsidPath.c_str(), wow64Flag, 0);
    if (delRc == ERROR_SUCCESS || delRc == ERROR_FILE_NOT_FOUND || delRc == ERROR_PATH_NOT_FOUND) {
        return S_OK;
    }
    return HRESULT_FROM_WIN32(delRc);
}

HRESULT DeleteRetiredLangProfileSubtree(LANGID langId) {
    wchar_t langSubkey[32] = {};
    StringCchPrintfW(langSubkey, ARRAYSIZE(langSubkey), L"0x%08x", static_cast<unsigned int>(langId));
    const std::wstring lpParentPath = L"SOFTWARE\\Microsoft\\CTF\\TIP\\" +
                                      GuidToStringW(CLSID_KeyKeyTextService) +
                                      L"\\LanguageProfile";
    HRESULT firstError = S_OK;
    for (REGSAM view : {static_cast<REGSAM>(KEY_WOW64_64KEY), static_cast<REGSAM>(KEY_WOW64_32KEY)}) {
        HKEY hParent = nullptr;
        LONG openRc = RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            lpParentPath.c_str(),
            0,
            DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | view,
            &hParent);
        if (openRc == ERROR_FILE_NOT_FOUND || openRc == ERROR_PATH_NOT_FOUND) {
            continue;
        }
        if (openRc != ERROR_SUCCESS) {
            RecordFirstFailure(firstError, HRESULT_FROM_WIN32(openRc));
            continue;
        }
        LONG delRc = RegDeleteTreeW(hParent, langSubkey);
        RegCloseKey(hParent);
        if (delRc != ERROR_SUCCESS && delRc != ERROR_FILE_NOT_FOUND && delRc != ERROR_PATH_NOT_FOUND) {
            RecordFirstFailure(firstError, HRESULT_FROM_WIN32(delRc));
        }
    }
    return firstError;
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
        struct ProfileBackup {
            LANGID langId;
            bool existed;
            BOOL prevEnabled;
            bool registeredNow;
        };
        std::vector<ProfileBackup> profileBackups;
        const std::vector<GUID> preExistingCats = QueryRegisteredCategories(catMgr);
        std::vector<const GUID*> newlyAddedCats;

        for (LANGID langId : kKeyKeyRegisteredLangIds) {
            TF_INPUTPROCESSORPROFILE existingProfile = {};
            const bool profileExisted = SUCCEEDED(profileMgr->GetProfile(
                TF_PROFILETYPE_INPUTPROCESSOR,
                langId,
                CLSID_KeyKeyTextService,
                GUID_KeyKeyProfile,
                nullptr,
                &existingProfile));
            const BOOL prevEnabled = (profileExisted && (existingProfile.dwFlags & TF_IPP_FLAG_ENABLED) != 0) ? TRUE : FALSE;

            // Match Windows 11 inbox Traditional Chinese TIPs (Microsoft Quick / Changjie / Bopomofo):
            // register with bEnabledByDefault = FALSE so regsvr32 never force-enables duplicate profiles
            // across unrelated user profiles; interactive enablement happens additively via InstallLayoutOrTip.
            hr = profileMgr->RegisterProfile(
                CLSID_KeyKeyTextService,
                langId,
                GUID_KeyKeyProfile,
                kTipDescription,
                static_cast<ULONG>(wcslen(kTipDescription)),
                modulePath.c_str(),
                static_cast<ULONG>(modulePath.size()),
                static_cast<ULONG>(-IDI_KEYKEY_MAIN),
                nullptr,
                0,
                FALSE,
                0);
            if (FAILED(hr)) {
                break;
            }
            profileBackups.push_back({langId, profileExisted, prevEnabled, true});
        }

        if (SUCCEEDED(hr)) {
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
            for (const auto& pb : profileBackups) {
                if (!pb.registeredNow) {
                    continue;
                }
                if (!pb.existed) {
                    profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, pb.langId, GUID_KeyKeyProfile, 0);
                } else if (comSnap.inprocDefaultExisted && !comSnap.prevInprocDefault.empty()) {
                    profileMgr->RegisterProfile(
                        CLSID_KeyKeyTextService,
                        pb.langId,
                        GUID_KeyKeyProfile,
                        kTipDescription,
                        static_cast<ULONG>(wcslen(kTipDescription)),
                        comSnap.prevInprocDefault.c_str(),
                        static_cast<ULONG>(comSnap.prevInprocDefault.size()),
                        static_cast<ULONG>(-IDI_KEYKEY_MAIN),
                        nullptr,
                        0,
                        pb.prevEnabled,
                        0);
                }
            }
        } else {
            for (const GUID* legacyCat : kRetiredLegacyCategories) {
                if (ContainsGuid(preExistingCats, *legacyCat)) {
                    catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *legacyCat, CLSID_KeyKeyTextService);
                }
            }
            // Retire legacy 0x0C04 TSF profile from v1.0.0 - v1.0.3 so zh-Hant-HK stays bound to
            // Windows 11's universal 0x0404 Traditional Chinese bucket alongside MS Quick & XP Quick.
            for (LANGID retiredLang : kKeyKeyRetiredLangIds) {
                (void)profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, retiredLang, GUID_KeyKeyProfile, 0);
                (void)DeleteRetiredLangProfileSubtree(retiredLang);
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
    bool sawAccessDenied = false;

    ITfCategoryMgr* catMgr = nullptr;
    HRESULT hrCatMgr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr));
    if (FAILED(hrCatMgr) || !catMgr) {
        if (hrCatMgr == E_ACCESSDENIED) {
            sawAccessDenied = true;
        }
        RecordFirstFailure(firstError, FAILED(hrCatMgr) ? hrCatMgr : E_FAIL);
    } else {
        const std::vector<GUID> existingCats = QueryRegisteredCategories(catMgr);
        for (const GUID* cat : kRegisteredCategories) {
            const bool wasPresent = ContainsGuid(existingCats, *cat);
            if (!wasPresent && IsTsfTipTreeAbsentInRegistry(HKEY_LOCAL_MACHINE)) {
                continue;
            }
            HRESULT catHr = catMgr->UnregisterCategory(CLSID_KeyKeyTextService, *cat, CLSID_KeyKeyTextService);
            if (FAILED(catHr) && !IsAbsentRegistrationHr(catHr) &&
                !(!wasPresent && (catHr == E_INVALIDARG || catHr == E_FAIL))) {
                if (catHr == E_ACCESSDENIED) {
                    sawAccessDenied = true;
                }
                if (catHr == E_ACCESSDENIED || !IsTsfTipTreeAbsentInRegistry(HKEY_LOCAL_MACHINE)) {
                    RecordFirstFailure(firstError, catHr);
                }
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
        if (hrProfMgr == E_ACCESSDENIED) {
            sawAccessDenied = true;
        }
        RecordFirstFailure(firstError, FAILED(hrProfMgr) ? hrProfMgr : E_FAIL);
    } else {
        auto unregisterLang = [&](LANGID langId) {
            TF_INPUTPROCESSORPROFILE existingProfile = {};
            const bool profilePresent =
                SUCCEEDED(profileMgr->GetProfile(
                    TF_PROFILETYPE_INPUTPROCESSOR,
                    langId,
                    CLSID_KeyKeyTextService,
                    GUID_KeyKeyProfile,
                    nullptr,
                    &existingProfile)) ||
                IsTsfProfileKeyPresentInRegistry(langId);

            HRESULT profHr = profileMgr->UnregisterProfile(CLSID_KeyKeyTextService, langId, GUID_KeyKeyProfile, 0);
            if (FAILED(profHr) && !IsAbsentRegistrationHr(profHr)) {
                // On consecutive 64-bit -> 32-bit regsvr32 /u, msctf's GetProfile cache can briefly report
                // the just-deleted TIP before UnregisterProfile returns E_FAIL/E_INVALIDARG; confirm actual
                // HKLM registry presence before failing unless the error is E_ACCESSDENIED.
                if (profHr == E_ACCESSDENIED) {
                    sawAccessDenied = true;
                }
                const bool stillPresentAfter = IsTsfProfileKeyPresentInRegistry(langId);
                if (profHr == E_ACCESSDENIED || stillPresentAfter ||
                    (profilePresent && profHr != E_INVALIDARG && profHr != E_FAIL)) {
                    RecordFirstFailure(firstError, profHr);
                }
            }
        };
        for (LANGID langId : kKeyKeyRegisteredLangIds) {
            unregisterLang(langId);
        }
        for (LANGID retiredLang : kKeyKeyRetiredLangIds) {
            unregisterLang(retiredLang);
        }
        profileMgr->Release();
    }

    if (shouldUninit) {
        CoUninitialize();
    }
    return sawAccessDenied ? E_ACCESSDENIED : firstError;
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

HRESULT UnregisterTsfTipTreeAtRoot(HKEY machineOrUserRoot) {
    if (!machineOrUserRoot) {
        return E_INVALIDARG;
    }
    const std::wstring clsidStr = GuidToStringW(CLSID_KeyKeyTextService);
    HRESULT firstError = S_OK;
    // Sweep both 64-bit and 32-bit WOW64 registry views so 32-bit SysWOW64 regsvr32 /u removes
    // the 64-bit HKLM\SOFTWARE\Microsoft\CTF\TIP\{CLSID} skeleton as well as any 32-bit copy.
    RecordFirstFailure(firstError, DeleteTipSubtreeForView(machineOrUserRoot, clsidStr, KEY_WOW64_64KEY));
    RecordFirstFailure(firstError, DeleteTipSubtreeForView(machineOrUserRoot, clsidStr, KEY_WOW64_32KEY));
    return firstError;
}

std::wstring ResolveCanonicalRegistrationModulePath(const std::wstring& modulePath) {
    if (modulePath.empty()) {
        return modulePath;
    }
    const size_t sepPos = modulePath.find_last_of(L"\\/");
    if (sepPos == std::wstring::npos) {
        return modulePath;
    }
    const std::wstring leaf = modulePath.substr(sepPos + 1);
    if (_wcsicmp(leaf.c_str(), L"KeyKeyTSF_arm64.dll") != 0 &&
        _wcsicmp(leaf.c_str(), L"KeyKeyTSF_x64.dll") != 0) {
        return modulePath;
    }
    const std::wstring canonicalPath = modulePath.substr(0, sepPos + 1) + L"KeyKeyTSF64.dll";
    const DWORD attrs = GetFileAttributesW(canonicalPath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return canonicalPath;
    }
    return modulePath;
}

HRESULT RegisterTextServiceServer(HINSTANCE hInst) {
    std::wstring modulePath;
    HRESULT hr = GetModuleFullPath(hInst, modulePath);
    if (FAILED(hr)) {
        return hr;
    }
    modulePath = ResolveCanonicalRegistrationModulePath(modulePath);
    HKEY hMachineClasses = nullptr;
    // Least privilege: open HKLM\SOFTWARE\Classes with KEY_READ only (never DELETE/KEY_WRITE
    // on the TrustedInstaller-owned parent key); subkey create/delete checks occur on CLSID\{CLSID}.
    hr = OpenMachineClassesRoot(KEY_READ, hMachineClasses);
    if (FAILED(hr) || !hMachineClasses) {
        return FAILED(hr) ? hr : E_FAIL;
    }
    const ComRegistrationSnapshot comSnap = CaptureComSnapshot(hMachineClasses);
    hr = RegisterComServer(hMachineClasses, modulePath);
    if (FAILED(hr)) {
        RestoreComSnapshot(hMachineClasses, comSnap);
        RegCloseKey(hMachineClasses);
        return hr;
    }
    hr = RegisterTsfProfileAndCategories(modulePath, comSnap);
    if (FAILED(hr)) {
        RestoreComSnapshot(hMachineClasses, comSnap);
        RegCloseKey(hMachineClasses);
        return hr;
    }
    RegCloseKey(hMachineClasses);
    return S_OK;
}

HRESULT UnregisterTextServiceServer() {
    HRESULT hrTsf = UnregisterTsfProfileAndCategories();
    HRESULT hrTip = UnregisterTsfTipTreeAtRoot(HKEY_LOCAL_MACHINE);
    (void)UnregisterTsfTipTreeAtRoot(HKEY_CURRENT_USER);
    if (SUCCEEDED(hrTsf)) {
        hrTsf = hrTip;
    } else if (hrTsf != E_ACCESSDENIED && SUCCEEDED(hrTip) && IsTsfTipTreeAbsentInRegistry(HKEY_LOCAL_MACHINE)) {
        // Consecutive 64-bit -> 32-bit unregistration can see transient msctf.dll errors after the 64-bit
        // pass already removed HKLM\SOFTWARE\Microsoft\CTF\TIP\{CLSID}. When direct HKLM cleanup succeeded
        // and both 64/32 views confirm the TIP subtree is absent, reconcile to S_OK while preserving hrCom.
        hrTsf = S_OK;
    }
    HKEY hMachineClasses = nullptr;
    HRESULT hrCom = OpenMachineClassesRoot(KEY_READ, hMachineClasses);
    if (SUCCEEDED(hrCom) && hMachineClasses) {
        hrCom = UnregisterComServerAtRoot(hMachineClasses);
        RegCloseKey(hMachineClasses);
    }
    if (FAILED(hrTsf)) {
        return hrTsf;
    }
    return hrCom;
}

} // namespace KeyKeyWin
