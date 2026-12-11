//
// KeyKeyEngine.cpp
// Modernized Windows 11 in-process OpenVanilla / KeyKey runtime & session facade.
// Copyright (c) 2026 KeyKeyWin contributors. Derived from Yahoo! KeyKey (BSD-3-Clause).
//

#include "KeyKeyEngine.h"

#include <OpenVanilla.h>
#include <PlainVanilla.h>
#include <StaticPack.h>
#include <OVLoaderUserPersistence.h>
#include <Mandarin.h>

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <set>

using namespace OpenVanilla;

namespace KeyKeyWin {

namespace {

constexpr const wchar_t* kConfigReloadEventName = L"Local\\KeyKeyWinConfigReloadEvent";
constexpr const char* kLoaderIdentifier = "com.keykeywin.KeyKey";
constexpr const char* kLoaderName = "KeyKey";
constexpr const char* kDefaultDatabaseName = "KeyKey.db";
constexpr const char* kSimplifiedFilterId = "ChineseCharacterConvertor-TC2SC";
constexpr const char* kFullWidthFilterId = "FullWidthCharacter";
constexpr ULONGLONG kShiftTapTimeoutMs = 300;
constexpr ULONGLONG kConfigPollIntervalMs = 1000;

class KeyKeyLogEmitter : public OVLogEmitter {
public:
    const std::string sectionName() const override { return m_section; }
    void setSectionName(const std::string& sectionName) override { m_section = sectionName; }
    void emitLog(const std::string& logEntry) override {
        std::wstring msg = KeyKeyEngineRuntime::Utf8ToWide("[KeyKeyWin:" + m_section + "] " + logEntry);
        OutputDebugStringW(msg.c_str());
    }
private:
    std::string m_section;
};

class KeyKeyLoaderPolicy : public PVLoaderPolicy {
public:
    KeyKeyLoaderPolicy(const std::vector<std::string>& loadPaths, const std::string& userDataDirUtf8)
        : PVLoaderPolicy(loadPaths)
        , m_userDataDir(userDataDirUtf8) {}

    const std::string loaderIdentifier() override { return kLoaderIdentifier; }
    const std::string loaderName() override { return kLoaderName; }
    const std::string defaultDatabaseFileName() override { return kDefaultDatabaseName; }

    const OVPathInfo modulePackagePathInfoFromPath(const std::string& path) override {
        OVPathInfo info;
        std::string id = modulePackageIdentifierFromPath(path);
        info.loadedPath = OVPathHelper::DirectoryFromPath(path);
        info.resourcePath = info.loadedPath;
        if (id.empty()) {
            info.writablePath = m_userDataDir;
        } else {
            info.writablePath = OVPathHelper::PathCat(m_userDataDir, id);
        }
        return info;
    }

    const std::string propertyListPathFromIdentifier(const std::string& identifier) override {
        return OVPathHelper::PathCat(m_userDataDir, moduleIdentifierPrefix(identifier) + ".plist");
    }

    const std::string propertyListPathForLoader() override {
        return OVPathHelper::PathCat(m_userDataDir, loaderIdentifier() + ".plist");
    }

private:
    std::string m_userDataDir;
};

class KeyKeyLoaderCallback : public PVLoaderCallback {
public:
    void loaderConfigChanged(PVLoader* loader) override {
        updateSkippedAroundFilters(loader);
    }

    void loaderConfigSaved(PVLoader* loader) override {
        updateSkippedAroundFilters(loader);
    }

private:
    static void updateSkippedAroundFilters(PVLoader* loader) {
        if (!loader) {
            return;
        }
        std::set<std::string> skipAFSet;
        OVWildcard exp("ReverseLookup-*");
        const size_t strBegin = std::strlen("ReverseLookup-");
        std::string imId = loader->primaryInputMethod();
        std::vector<std::pair<std::string, std::string>> afs = loader->allAroundFilterIdentifiersAndNames();
        for (const auto& entry : afs) {
            const std::string& modId = entry.first;
            if (!loader->isAroundFilterActivated(modId)) {
                continue;
            }
            if (exp.match(modId)) {
                std::string target = modId.substr(strBegin);
                if (OVWildcard::Match(imId, target)) {
                    skipAFSet.insert(modId);
                } else if (OVWildcard::Match(imId, "*Mandarin*") && target == "Mandarin-bpmf-cin") {
                    skipAFSet.insert(modId);
                }
            }
        }
        loader->setSkippedAroundFilterIdentifiers(skipAFSet);
    }
};

std::string DetectSystemLocale() {
    wchar_t localeName[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetUserDefaultLocaleName(localeName, LOCALE_NAME_MAX_LENGTH) > 0) {
        std::string loc = KeyKeyEngineRuntime::WideToUtf8(localeName);
        if (loc == "zh-TW" || loc == "zh-HK" || loc == "zh-MO" || loc == "zh-Hant" || loc == "zh-Hant-TW") {
            return "zh_TW";
        }
        if (loc == "zh-CN" || loc == "zh-SG" || loc == "zh-Hans" || loc == "zh-Hans-CN") {
            return "zh_CN";
        }
    }
    return "zh_TW";
}

bool DirectoryIsWritable(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return false;
    }
    CreateDirectoryW(dirPath.c_str(), nullptr);
    DWORD attrs = GetFileAttributesW(dirPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    std::wstring probe = dirPath + L"\\.keykey_probe_" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(h);
    return true;
}

bool FileExistsW(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsProcessAppContainer() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD isAppContainer = 0;
    DWORD returnLen = 0;
    BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &isAppContainer, sizeof(isAppContainer), &returnLen);
    CloseHandle(token);
    return ok && isAppContainer != 0;
}

std::wstring GetEnvVarW(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return L"";
    }
    std::wstring buf(needed, L'\0');
    DWORD got = GetEnvironmentVariableW(name, &buf[0], needed);
    buf.resize(got);
    return buf;
}

std::wstring ParentDirW(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L"";
    }
    return path.substr(0, pos);
}

std::wstring JoinPathW(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) {
        return b;
    }
    if (a.back() == L'\\' || a.back() == L'/') {
        return a + b;
    }
    return a + L"\\" + b;
}

void EnsureDirectoryTreeW(const std::wstring& path) {
    if (path.empty()) {
        return;
    }
    std::wstring current;
    for (size_t i = 0; i < path.size(); ++i) {
        wchar_t ch = path[i];
        current.push_back(ch);
        if ((ch == L'\\' || ch == L'/') && current.size() > 3) {
            CreateDirectoryW(current.c_str(), nullptr);
        }
    }
    CreateDirectoryW(path.c_str(), nullptr);
}

std::vector<std::string> ReadStringArrayFromDict(PVPlistValue* dict, const std::string& key) {
    std::vector<std::string> out;
    if (!dict || dict->type() != PVPlistValue::Dictionary) {
        return out;
    }
    PVPlistValue* arr = dict->valueForKey(key);
    if (!arr || arr->type() != PVPlistValue::Array) {
        return out;
    }
    for (size_t i = 0; i < arr->arraySize(); ++i) {
        PVPlistValue* elem = arr->arrayElementAtIndex(i);
        if (elem && elem->type() == PVPlistValue::String) {
            out.push_back(elem->stringValue());
        }
    }
    return out;
}

PSID ExtractSidFromStandardAce(void* pAce, BYTE aceType) {
    if (!pAce) {
        return nullptr;
    }
    if (aceType == ACCESS_ALLOWED_ACE_TYPE ||
        aceType == ACCESS_DENIED_ACE_TYPE ||
        aceType == SYSTEM_AUDIT_ACE_TYPE) {
        return reinterpret_cast<PSID>(&reinterpret_cast<ACCESS_ALLOWED_ACE*>(pAce)->SidStart);
    }
    return nullptr;
}

bool ApplyAppContainerExplicitAces(const std::wstring& path,
                                   PSID appPackagesSid,
                                   const std::vector<std::pair<BYTE, DWORD>>& allowSpecs,
                                   bool forceUnprotect) {
    if (path.empty() || !appPackagesSid) {
        return false;
    }
    PACL oldDacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                              nullptr, nullptr, &oldDacl, nullptr, &sd) != ERROR_SUCCESS) {
        return false;
    }

    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    GetSecurityDescriptorControl(sd, &control, &revision);
    const bool keepProtected = !forceUnprotect && ((control & SE_DACL_PROTECTED) != 0);

    std::vector<ACE_HEADER*> keptDenyAces;
    std::vector<ACE_HEADER*> keptOtherAces;
    DWORD newAclBytes = sizeof(ACL);

    if (oldDacl) {
        ACL_SIZE_INFORMATION aclInfo = {};
        if (GetAclInformation(oldDacl, &aclInfo, sizeof(aclInfo), AclSizeInformation)) {
            for (DWORD i = 0; i < aclInfo.AceCount; ++i) {
                void* pAce = nullptr;
                if (!GetAce(oldDacl, i, &pAce) || !pAce) {
                    continue;
                }
                auto* header = reinterpret_cast<ACE_HEADER*>(pAce);
                if (!keepProtected && (header->AceFlags & INHERITED_ACE) != 0) {
                    continue;
                }
                PSID aceSid = ExtractSidFromStandardAce(pAce, header->AceType);
                if (aceSid && IsValidSid(aceSid) && EqualSid(aceSid, appPackagesSid)) {
                    continue;
                }
                newAclBytes += header->AceSize;
                if (header->AceType == ACCESS_DENIED_ACE_TYPE ||
                    header->AceType == ACCESS_DENIED_OBJECT_ACE_TYPE) {
                    keptDenyAces.push_back(header);
                } else {
                    keptOtherAces.push_back(header);
                }
            }
        }
    }

    const DWORD sidLen = GetLengthSid(appPackagesSid);
    for (size_t i = 0; i < allowSpecs.size(); ++i) {
        newAclBytes += static_cast<DWORD>(sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + sidLen);
    }
    newAclBytes = (newAclBytes + 3u) & ~3u;

    PACL newDacl = reinterpret_cast<PACL>(LocalAlloc(LPTR, newAclBytes));
    if (!newDacl) {
        LocalFree(sd);
        return false;
    }

    bool ok = InitializeAcl(newDacl, newAclBytes, ACL_REVISION) != FALSE;
    for (ACE_HEADER* ace : keptDenyAces) {
        if (ok && !AddAce(newDacl, ACL_REVISION, MAXDWORD, ace, ace->AceSize)) {
            ok = false;
        }
    }
    for (const auto& spec : allowSpecs) {
        if (ok && !AddAccessAllowedAceEx(newDacl, ACL_REVISION, spec.first, spec.second, appPackagesSid)) {
            ok = false;
        }
    }
    for (ACE_HEADER* ace : keptOtherAces) {
        if (ok && !AddAce(newDacl, ACL_REVISION, MAXDWORD, ace, ace->AceSize)) {
            ok = false;
        }
    }

    if (ok) {
        SECURITY_INFORMATION secInfo = DACL_SECURITY_INFORMATION |
            (keepProtected ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION);
        ok = (SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                                    secInfo, nullptr, nullptr, newDacl, nullptr) == ERROR_SUCCESS);
    }

    LocalFree(newDacl);
    LocalFree(sd);
    return ok;
}

bool ApplyMandatoryLabelSddl(const std::wstring& path, const wchar_t* sddl) {
    if (path.empty() || !sddl) {
        return false;
    }
    PSECURITY_DESCRIPTOR saclSd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &saclSd, nullptr)) {
        return false;
    }
    BOOL saclPresent = FALSE;
    BOOL saclDefaulted = FALSE;
    PACL sacl = nullptr;
    bool ok = false;
    if (GetSecurityDescriptorSacl(saclSd, &saclPresent, &sacl, &saclDefaulted) && saclPresent) {
        ok = (SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                                    LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, sacl) == ERROR_SUCCESS);
    }
    LocalFree(saclSd);
    return ok;
}

} // namespace

std::wstring KeyKeyEngineRuntime::Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return L"";
    }
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return L"";
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &wide[0], needed);
    return wide;
}

std::string KeyKeyEngineRuntime::WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return "";
    }
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return "";
    }
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &utf8[0], needed, nullptr, nullptr);
    return utf8;
}

bool KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(const std::wstring& userDir) {
    if (userDir.empty() || IsProcessAppContainer()) {
        return false;
    }

    const std::wstring dataTablesDir = JoinPathW(userDir, L"DataTables");
    const std::wstring genericDir = JoinPathW(dataTablesDir, L"Generic");
    const std::wstring mandarinDir = JoinPathW(userDir, L"OVIMMandarinPackage");

    EnsureDirectoryTreeW(userDir);
    EnsureDirectoryTreeW(dataTablesDir);
    EnsureDirectoryTreeW(genericDir);
    EnsureDirectoryTreeW(mandarinDir);

    PSID appPackagesSid = nullptr;
    if (!ConvertStringSidToSidW(L"S-1-15-2-1", &appPackagesSid)) {
        return false;
    }

    std::error_code ec;
    // Strip any legacy explicit S-1-15-2-1 ACEs from existing root files before re-applying root inheritance.
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(userDir), ec)) {
        if (!ec && !entry.is_directory(ec)) {
            ApplyAppContainerExplicitAces(entry.path().wstring(), appPackagesSid, {}, true);
        }
    }

    // On userDir root:
    // 1. Non-inheriting directory read/execute + FILE_ADD_FILE + FILE_DELETE_CHILD (no FILE_ADD_SUBDIRECTORY)
    //    so AppContainer hosts can create and atomically replace root *.plist / UserData.db files.
    // 2. Files-only (OI)(NP)(IO) Modify so root files inherit read/write/delete without propagating into subtrees.
    // 3. Subtree (OI)(CI) Read+Execute so DataTables and other subdirectories are readable/traversable only.
    const std::vector<std::pair<BYTE, DWORD>> rootAces = {
        {0, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | FILE_ADD_FILE | FILE_DELETE_CHILD},
        {static_cast<BYTE>(OBJECT_INHERIT_ACE | NO_PROPAGATE_INHERIT_ACE | INHERIT_ONLY_ACE),
         FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE},
        {static_cast<BYTE>(CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE),
         FILE_GENERIC_READ | FILE_GENERIC_EXECUTE},
    };
    bool ok = ApplyAppContainerExplicitAces(userDir, appPackagesSid, rootAces, false);
    ApplyMandatoryLabelSddl(userDir, L"S:(ML;OINP;NW;;;LW)");

    // Strip any legacy explicit S-1-15-2-1 ACEs on DataTables and all descendants, enforcing read/execute-only
    // DACL plus Medium Mandatory Integrity Level so AppContainers cannot inject or alter .cin tables.
    if (!ApplyAppContainerExplicitAces(dataTablesDir, appPackagesSid, {}, true)) {
        ok = false;
    }
    ApplyMandatoryLabelSddl(dataTablesDir, L"S:(ML;OICI;NW;;;ME)");
    for (const auto& entry : std::filesystem::recursive_directory_iterator(std::filesystem::path(dataTablesDir), ec)) {
        if (!ec) {
            std::wstring p = entry.path().wstring();
            ApplyAppContainerExplicitAces(p, appPackagesSid, {}, true);
            ApplyMandatoryLabelSddl(p, L"S:(ML;OICI;NW;;;ME)");
        }
    }

    // Grant (OI)(CI) Modify + Low Mandatory Integrity Level on OVIMMandarinPackage for SmartMandarinUserData.db.
    const std::vector<std::pair<BYTE, DWORD>> mandarinAces = {
        {static_cast<BYTE>(CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE),
         FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE},
    };
    if (!ApplyAppContainerExplicitAces(mandarinDir, appPackagesSid, mandarinAces, true)) {
        ok = false;
    }
    ApplyMandatoryLabelSddl(mandarinDir, L"S:(ML;OICI;NW;;;LW)");

    LocalFree(appPackagesSid);
    return ok;
}

bool KeyKeyEngineRuntime::EnsureDirectoryAppContainerAccessible(const std::wstring& dirPath) {
    return ConfigureUserDirectoryAppContainerAccess(dirPath);
}

std::wstring KeyKeyEngineRuntime::ResolveDefaultDataDirectory(HMODULE moduleHandle) {
    std::wstring envDir = GetEnvVarW(L"KEYKEYWIN_DATA_DIR");
    if (!envDir.empty()) {
        return envDir;
    }

    wchar_t modPath[MAX_PATH] = {};
    if (GetModuleFileNameW(moduleHandle, modPath, MAX_PATH) > 0) {
        std::wstring dir = ParentDirW(modPath);
        if (FileExistsW(JoinPathW(JoinPathW(dir, L"Databases"), L"KeyKey.db"))) {
            return dir;
        }
        std::wstring parent = ParentDirW(dir);
        if (!parent.empty() && FileExistsW(JoinPathW(JoinPathW(parent, L"Databases"), L"KeyKey.db"))) {
            return parent;
        }
        return dir;
    }

    return L"C:\\Program Files\\KeyKeyWin";
}

std::wstring KeyKeyEngineRuntime::ResolveDefaultUserDirectory(bool applyAcl) {
    std::wstring envDir = GetEnvVarW(L"KEYKEYWIN_USER_DIR");
    if (!envDir.empty()) {
        EnsureDirectoryTreeW(envDir);
        return envDir;
    }

    PWSTR roaming = nullptr;
    std::wstring candidate;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) && roaming) {
        candidate = JoinPathW(roaming, L"KeyKey");
        CoTaskMemFree(roaming);
    }

    if (!candidate.empty()) {
        if (!IsProcessAppContainer()) {
            EnsureDirectoryTreeW(candidate);
            if (applyAcl) {
                ConfigureUserDirectoryAppContainerAccess(candidate);
            }
            if (DirectoryIsWritable(candidate)) {
                return candidate;
            }
        } else if (DirectoryIsWritable(candidate)) {
            return candidate;
        }
    }

    // Fallback for uninitialized AppContainer sandboxes before desktop installer ACLs are applied.
    wchar_t tempPath[MAX_PATH] = {};
    DWORD len = GetTempPathW(MAX_PATH, tempPath);
    std::wstring fallback = (len > 0) ? JoinPathW(std::wstring(tempPath, len), L"KeyKeyAppContainer")
                                      : L"C:\\Windows\\Temp\\KeyKeyAppContainer";
    EnsureDirectoryTreeW(fallback);
    return fallback;
}

bool KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(UINT vk, bool shiftDown, bool capsLockOn, char& outChar) {
    if (vk >= 'A' && vk <= 'Z') {
        bool upper = shiftDown ^ capsLockOn;
        outChar = static_cast<char>(upper ? vk : (vk - 'A' + 'a'));
        return true;
    }
    if (vk >= '0' && vk <= '9') {
        static const char kShiftedDigits[10] = {')', '!', '@', '#', '$', '%', '^', '&', '*', '('};
        outChar = shiftDown ? kShiftedDigits[vk - '0'] : static_cast<char>(vk);
        return true;
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        outChar = static_cast<char>('0' + (vk - VK_NUMPAD0));
        return true;
    }
    switch (vk) {
        case VK_OEM_1:      outChar = shiftDown ? ':' : ';'; return true;
        case VK_OEM_PLUS:   outChar = shiftDown ? '+' : '='; return true;
        case VK_OEM_COMMA:  outChar = shiftDown ? '<' : ','; return true;
        case VK_OEM_MINUS:  outChar = shiftDown ? '_' : '-'; return true;
        case VK_OEM_PERIOD: outChar = shiftDown ? '>' : '.'; return true;
        case VK_OEM_2:      outChar = shiftDown ? '?' : '/'; return true;
        case VK_OEM_3:      outChar = shiftDown ? '~' : '`'; return true;
        case VK_OEM_4:      outChar = shiftDown ? '{' : '['; return true;
        case VK_OEM_5:      outChar = shiftDown ? '|' : '\\'; return true;
        case VK_OEM_6:      outChar = shiftDown ? '}' : ']'; return true;
        case VK_OEM_7:      outChar = shiftDown ? '"' : '\''; return true;
        case VK_MULTIPLY:   outChar = '*'; return true;
        case VK_ADD:        outChar = '+'; return true;
        case VK_SUBTRACT:   outChar = '-'; return true;
        case VK_DECIMAL:    outChar = '.'; return true;
        case VK_DIVIDE:     outChar = '/'; return true;
        default:            return false;
    }
}

void KeyKeyEngineRuntime::SignalConfigReloadEvent() {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, kConfigReloadEventName);
    if (ev) {
        SetEvent(ev);
        CloseHandle(ev);
    }
}

std::shared_ptr<KeyKeyEngineRuntime> KeyKeyEngineRuntime::SharedInstance(HMODULE moduleHandle) {
    static std::mutex s_singletonMutex;
    static std::weak_ptr<KeyKeyEngineRuntime> s_weakInstance;

    std::lock_guard<std::mutex> guard(s_singletonMutex);
    auto sp = s_weakInstance.lock();
    if (!sp) {
        std::wstring dataDir = ResolveDefaultDataDirectory(moduleHandle);
        std::wstring userDir = ResolveDefaultUserDirectory(true);
        sp = std::make_shared<KeyKeyEngineRuntime>(dataDir, userDir, "", true);
        s_weakInstance = sp;
    }
    return sp;
}

KeyKeyEngineRuntime::KeyKeyEngineRuntime(const std::wstring& dataDir,
                                         const std::wstring& userDir,
                                         const std::string& localeOverride,
                                         bool applyAppContainerAcl)
    : m_locale(localeOverride.empty() ? DetectSystemLocale() : localeOverride)
    , m_dataDir(dataDir)
    , m_userDir(userDir) {
    initPunctuationKeyboard();
    if (applyAppContainerAcl && !m_userDir.empty()) {
        ConfigureUserDirectoryAppContainerAccess(m_userDir);
    }
    m_reloadEvent = CreateEventW(nullptr, TRUE, FALSE, kConfigReloadEventName);
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_initialized = initializeLocked();
}

KeyKeyEngineRuntime::~KeyKeyEngineRuntime() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    delete m_loader;
    m_loader = nullptr;
    delete m_loaderCallback;
    m_loaderCallback = nullptr;
    delete m_staticLoadingSystem;
    m_staticLoadingSystem = nullptr;
    delete m_loaderService;
    m_loaderService = nullptr;
    delete m_loaderPolicy;
    m_loaderPolicy = nullptr;
    delete m_userPersistence;
    m_userPersistence = nullptr;
    delete m_sqliteDb;
    m_sqliteDb = nullptr;
    delete m_cinDb;
    m_cinDb = nullptr;
    if (m_reloadEvent) {
        CloseHandle(m_reloadEvent);
        m_reloadEvent = nullptr;
    }
}

bool KeyKeyEngineRuntime::validateDatabaseReadOnly(const std::string& dbPathUtf8, std::string& errorOut) const {
    sqlite3* probe = nullptr;
    int rc = sqlite3_open_v2(dbPathUtf8.c_str(), &probe, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK || !probe) {
        errorOut = probe ? sqlite3_errmsg(probe) : "sqlite3_open_v2 failed";
        if (probe) {
            sqlite3_close(probe);
        }
        return false;
    }

    auto checkTable = [&](const char* tableName) -> bool {
        sqlite3_stmt* stmt = nullptr;
        bool found = false;
        if (sqlite3_prepare_v2(probe, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=? LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, tableName, -1, SQLITE_STATIC);
            found = (sqlite3_step(stmt) == SQLITE_ROW);
            sqlite3_finalize(stmt);
        }
        return found;
    };

    bool hasUnigrams = checkTable("unigrams");
    bool hasBigrams = checkTable("bigrams");
    bool hasBpmf = checkTable("Mandarin-bpmf-cin");

    sqlite3_close(probe);
    if (!hasUnigrams || !hasBigrams || !hasBpmf) {
        errorOut = "Database missing required tables (unigrams, bigrams, Mandarin-bpmf-cin)";
        return false;
    }
    return true;
}

bool KeyKeyEngineRuntime::initializeLocked() {
    EnsureDirectoryTreeW(m_userDir);
    EnsureDirectoryTreeW(JoinPathW(m_userDir, L"DataTables"));
    EnsureDirectoryTreeW(JoinPathW(JoinPathW(m_userDir, L"DataTables"), L"Generic"));
    EnsureDirectoryTreeW(JoinPathW(m_userDir, L"OVIMMandarinPackage"));

    std::string dataDirUtf8 = WideToUtf8(m_dataDir);
    std::string userDirUtf8 = WideToUtf8(m_userDir);

    std::string cinDir = OVPathHelper::PathCat(dataDirUtf8, "DataTables");
    std::string userCinDir = OVPathHelper::PathCat(userDirUtf8, "DataTables");
    std::string dbDir = OVPathHelper::PathCat(dataDirUtf8, "Databases");
    std::string dbFile = OVPathHelper::PathCat(dbDir, kDefaultDatabaseName);

    m_cinDb = new OVCINDatabaseService(cinDir, "*.cin", "", 2);
    if (OVPathHelper::PathExists(userCinDir)) {
        m_cinDb->addDirectory(userCinDir, "*.cin", "", 2);
    }

    if (OVPathHelper::PathExists(dbFile)) {
        std::string validationError;
        if (!validateDatabaseReadOnly(dbFile, validationError)) {
            m_lastError = "KeyKey.db validation failed: " + validationError;
            return false;
        }
        OVSQLiteConnection* conn = OVSQLiteConnection::Open(dbFile);
        if (!conn) {
            m_lastError = "Failed to open KeyKey.db at " + dbFile;
            return false;
        }
        sqlite3_busy_timeout(conn->connection(), 200);
        m_sqliteDb = OVSQLiteDatabaseService::ServiceWithExistingConnection(conn, true);

        OVSQLiteStatement* verStmt = conn->prepare("SELECT value FROM cooked_information WHERE key = %Q", "version");
        if (verStmt) {
            if (verStmt->step() == SQLITE_ROW && verStmt->textOfColumn(0)) {
                m_databaseVersion = verStmt->textOfColumn(0);
            }
            delete verStmt;
        }
    } else {
        m_lastError = "KeyKey.db not found at " + dbFile;
        return false;
    }

    std::string userDataDb = OVPathHelper::PathCat(userDirUtf8, "UserData.db");
    m_userPersistence = new OVLoaderUserPersistence(userDataDb);
    m_userPersistence->setDefaultDatabaseConnection(m_sqliteDb->connection(), "prepopulated_service_data");

    std::vector<std::string> loadPaths;
    m_loaderPolicy = new KeyKeyLoaderPolicy(loadPaths, userDirUtf8);
    m_loaderService = new PVLoaderService(m_locale, m_cinDb, m_sqliteDb, new KeyKeyLogEmitter(), nullptr);

    OVPathInfo pathInfo = m_loaderPolicy->modulePackagePathInfoFromPath("OVIMMandarinPackage");
    m_staticLoadingSystem = new PVStaticModulePackageLoadingSystem(pathInfo, true);
    std::vector<std::pair<OVModulePackage*, std::string>> staticPkgs =
        StaticPack::InitializedModulePackages(&pathInfo, m_loaderService);
    for (auto& pkgPair : staticPkgs) {
        m_staticLoadingSystem->addInitializedPackage(pkgPair.second, pkgPair.first);
    }

    std::vector<PVModulePackageLoadingSystem*> loadingSystems;
    loadingSystems.push_back(m_staticLoadingSystem);

    m_loader = new PVLoader(m_loaderPolicy, m_loaderService, loadingSystems);
    m_loaderCallback = new KeyKeyLoaderCallback();
    m_loader->registerCallback(m_loaderCallback);

    // Ensure SmartMandarin is default primary IM if none configured yet.
    if (m_loader->primaryInputMethod().empty()) {
        m_loader->setPrimaryInputMethod("SmartMandarin");
    }

    loadAppearanceSettingsLocked();
    loadSymbolCategoriesLocked();
    m_userCinFiles = snapshotUserCinFilesLocked();
    m_loaderCallback->loaderConfigSaved(m_loader);
    return true;
}

std::map<std::string, ULONGLONG> KeyKeyEngineRuntime::snapshotUserCinFilesLocked() const {
    std::map<std::string, ULONGLONG> snapshot;
    if (m_userDir.empty()) {
        return snapshot;
    }
    std::string userCinDir = OVPathHelper::PathCat(WideToUtf8(m_userDir), "DataTables");
    if (!OVPathHelper::PathExists(userCinDir)) {
        return snapshot;
    }
    std::string pathPrefix = OVPathHelper::NormalizeByExpandingTilde(userCinDir) + OVPathHelper::Separator();
    std::vector<std::string> tables = OVDirectoryHelper::Glob(pathPrefix, "*.cin", "", 2);
    for (const std::string& fullPath : tables) {
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        ULONGLONG stamp = 1;
        if (GetFileAttributesExW(Utf8ToWide(fullPath).c_str(), GetFileExInfoStandard, &fad)) {
            ULARGE_INTEGER writeTime = {};
            writeTime.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            writeTime.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            ULARGE_INTEGER fileSize = {};
            fileSize.LowPart = fad.nFileSizeLow;
            fileSize.HighPart = fad.nFileSizeHigh;
            stamp = writeTime.QuadPart ^ (fileSize.QuadPart * 1315423911ULL);
            if (stamp == 0) {
                stamp = 1;
            }
        }
        snapshot[fullPath] = stamp;
    }
    return snapshot;
}

bool KeyKeyEngineRuntime::refreshUserCinPackagesIfNeededLocked() {
    if (!m_loader || !m_loaderPolicy || !m_loaderService || !m_staticLoadingSystem || !m_cinDb) {
        return false;
    }
    std::map<std::string, ULONGLONG> currentCinFiles = snapshotUserCinFilesLocked();
    if (currentCinFiles == m_userCinFiles) {
        return false;
    }

    const std::string previousPrimary = m_loader->primaryInputMethod();
    m_loader->prepareReload();
    m_staticLoadingSystem->flushModules();

    const std::string cinDir = OVPathHelper::PathCat(WideToUtf8(m_dataDir), "DataTables");
    const std::string userCinDir = OVPathHelper::PathCat(WideToUtf8(m_userDir), "DataTables");
    *m_cinDb = OVCINDatabaseService(cinDir, "*.cin", "", 2);
    if (OVPathHelper::PathExists(userCinDir)) {
        m_cinDb->addDirectory(userCinDir, "*.cin", "", 2);
    }

    OVPathInfo pathInfo = m_loaderPolicy->modulePackagePathInfoFromPath("OVIMMandarinPackage");
    std::vector<std::pair<OVModulePackage*, std::string>> staticPkgs =
        StaticPack::InitializedModulePackages(&pathInfo, m_loaderService);
    for (auto& pkgPair : staticPkgs) {
        m_staticLoadingSystem->addInitializedPackage(pkgPair.second, pkgPair.first);
    }

    m_loader->reload(false);
    if (m_loader->primaryInputMethod().empty()) {
        if (!previousPrimary.empty()) {
            m_loader->setPrimaryInputMethod(previousPrimary);
        }
        if (m_loader->primaryInputMethod().empty()) {
            m_loader->setPrimaryInputMethod("SmartMandarin");
        }
    }
    if (m_loaderCallback) {
        m_loaderCallback->loaderConfigSaved(m_loader);
    }

    m_userCinFiles = std::move(currentCinFiles);
    return true;
}

bool KeyKeyEngineRuntime::verifyLoaderPlistPersistedLocked() const {
    if (!m_loader || !m_loaderPolicy) {
        return false;
    }
    const std::string plistPath = m_loaderPolicy->propertyListPathForLoader();
    if (!OVPathHelper::PathExists(plistPath)) {
        return false;
    }
    PVPropertyList persisted(plistPath, true);
    PVPlistValue* diskDict = persisted.rootDictionary();
    PVPlistValue* memDict = m_loader->configRootDictionary();
    return diskDict && memDict && (*diskDict == *memDict);
}

void KeyKeyEngineRuntime::loadAppearanceSettingsLocked() {
    if (!m_loader) {
        return;
    }
    OVKeyValueMap cfg = m_loader->configKeyValueMap();
    m_appearance = KeyKeyAppearanceSettings();

    if (cfg.hasKey("OneDimensionalCandidatePanelStyle")) {
        std::string style = cfg.stringValueForKey("OneDimensionalCandidatePanelStyle");
        m_appearance.horizontalCandidatePanel = (style == "horizontal");
    }
    if (cfg.hasKey("Win11ThemeMode")) {
        std::string tm = cfg.stringValueForKey("Win11ThemeMode");
        if (tm == "Auto" || tm == "Dark" || tm == "Light" || tm == "Classic") {
            m_appearance.themeMode = tm;
        }
    }
    if (cfg.hasKey("CandidateListFontSize")) {
        int sz = cfg.intValueForKey("CandidateListFontSize");
        if (sz >= 11 && sz <= 28) {
            m_appearance.candidateFontSize = sz;
        }
    }
    if (cfg.hasKey("ShouldUseNotifyWindow")) {
        m_appearance.showNotifyWindow = cfg.isKeyTrue("ShouldUseNotifyWindow");
    }
    if (cfg.hasKey("IgnoreShiftAsAlphanumericModeToggleKey")) {
        m_appearance.ignoreShiftToggle = cfg.isKeyTrue("IgnoreShiftAsAlphanumericModeToggleKey");
    }
    if (cfg.hasKey("EnablesCapsLockAsAlphanumericModeToggle")) {
        m_appearance.capsLockAlphanumeric = cfg.isKeyTrue("EnablesCapsLockAsAlphanumericModeToggle");
    }
    if (cfg.hasKey("InitialInputMode")) {
        std::string mode = cfg.stringValueForKey("InitialInputMode");
        if (mode == "Chinese" || mode == "English") {
            m_appearance.initialInputMode = mode;
        }
    }
    if (cfg.hasKey("ChineseConverterToggleKey")) {
        std::string k = cfg.stringValueForKey("ChineseConverterToggleKey");
        if (!k.empty()) {
            m_appearance.chineseConverterToggleKey = k;
        }
    }
    if (cfg.hasKey("UiLanguage")) {
        m_appearance.uiLanguage = cfg.stringValueForKey("UiLanguage");
    } else {
        m_appearance.uiLanguage = m_locale;
    }
}

void KeyKeyEngineRuntime::loadSymbolCategoriesLocked() {
    m_symbolCategories.clear();

    // Always include a compact Quick Punctuation category first.
    KeyKeySymbolCategory quickPunct;
    quickPunct.name = L"常用標點";
    quickPunct.isButtonList = true;
    quickPunct.items = {
        L"，", L"。", L"、", L"；", L"：", L"？", L"！", L"「", L"」", L"『", L"』",
        L"（", L"）", L"【", L"】", L"《", L"》", L"〈", L"〉", L"……", L"——", L"・",
        L"～", L"－", L"＋", L"＝", L"※", L"★", L"☆", L"●", L"○", L"→", L"←"
    };
    m_symbolCategories.push_back(std::move(quickPunct));

    if (!m_userPersistence) {
        return;
    }
    std::string cannedXml = m_userPersistence->fetchLatestValueByKeyAndPopulateUserDB("canned_messages");
    if (cannedXml.empty()) {
        return;
    }
    PVPlistValue* root = PVPropertyList::ParsePlistFromString(cannedXml.c_str());
    if (!root) {
        return;
    }
    PVPlistValue* msgs = root->valueForKey("CannedMessages");
    if (msgs && msgs->type() == PVPlistValue::Array) {
        for (size_t i = 0; i < msgs->arraySize(); ++i) {
            PVPlistValue* catDict = msgs->arrayElementAtIndex(i);
            if (!catDict || catDict->type() != PVPlistValue::Dictionary) {
                continue;
            }
            PVPlistValue* nameVal = catDict->valueForKey("Name");
            PVPlistValue* itemsVal = catDict->valueForKey("Buttons");
            if (!itemsVal || itemsVal->type() != PVPlistValue::Array) {
                itemsVal = catDict->valueForKey("Messages");
            }
            if (!nameVal || !itemsVal || itemsVal->type() != PVPlistValue::Array) {
                continue;
            }

            std::string nameUtf8;
            if (nameVal->type() == PVPlistValue::String) {
                nameUtf8 = nameVal->stringValue();
            } else if (nameVal->type() == PVPlistValue::Dictionary) {
                PVPlistValue* locName = nameVal->valueForKey(m_locale);
                if (!locName) locName = nameVal->valueForKey("zh_TW");
                if (!locName) locName = nameVal->valueForKey("zh_CN");
                if (!locName) locName = nameVal->valueForKey("en");
                if (locName && locName->type() == PVPlistValue::String) {
                    nameUtf8 = locName->stringValue();
                }
            }
            if (nameUtf8.empty()) {
                continue;
            }

            KeyKeySymbolCategory cat;
            cat.name = Utf8ToWide(nameUtf8);
            PVPlistValue* isBtnVal = catDict->valueForKey("IsSymbolButtonList");
            if (!isBtnVal) {
                isBtnVal = catDict->valueForKey("IsButtonList");
            }
            cat.isButtonList = (isBtnVal && isBtnVal->stringValue() == "true");
            for (size_t j = 0; j < itemsVal->arraySize(); ++j) {
                PVPlistValue* itemVal = itemsVal->arrayElementAtIndex(j);
                if (!itemVal) {
                    continue;
                }
                if (itemVal->type() == PVPlistValue::String && !itemVal->stringValue().empty()) {
                    cat.items.push_back(Utf8ToWide(itemVal->stringValue()));
                } else if (itemVal->type() == PVPlistValue::Dictionary) {
                    PVPlistValue* textVal = itemVal->valueForKey("Text");
                    if (!textVal) {
                        textVal = itemVal->valueForKey("Name");
                    }
                    if (textVal && textVal->type() == PVPlistValue::String && !textVal->stringValue().empty()) {
                        cat.items.push_back(Utf8ToWide(textVal->stringValue()));
                    }
                }
            }
            if (!cat.items.empty()) {
                m_symbolCategories.push_back(std::move(cat));
            }
        }
    }
    delete root;
}

void KeyKeyEngineRuntime::initPunctuationKeyboard() {
    m_punctuationKeyboard = {
        {'1', 0x250c}, {'2', 0x252c}, {'3', 0x2510}, {'4', 0x301d}, {'5', 0x301e},
        {'6', 0x2018}, {'7', 0x2019}, {'8', 0x201c}, {'9', 0x201d}, {'0', 0x300e},
        {'-', 0x300f}, {'=', 0x300c}, {'\\', 0x300d},
        {'q', 0x251c}, {'w', 0x253c}, {'e', 0x2524}, {'r', 0x203b}, {'t', 0x3008},
        {'y', 0x3009}, {'u', 0x300a}, {'i', 0x300b}, {'o', 0x3010}, {'p', 0x3011},
        {'[', 0xfe5d}, {']', 0xfe5e},
        {'a', 0x2514}, {'s', 0x2534}, {'d', 0x2518}, {'f', 0x25cb}, {'g', 0x25cf},
        {'h', 0x2191}, {'j', 0x2193}, {'k', 0xff01}, {'l', 0xff1a}, {';', 0xff1b},
        {'\'', 0x3001},
        {'z', 0x2500}, {'x', 0x2502}, {'c', 0x25ce}, {'v', 0x00a7}, {'b', 0x2190},
        {'n', 0x2192}, {'m', 0x3002}, {',', 0xff0c}, {'.', 0x2027}, {'/', 0xff1f}
    };
}

bool KeyKeyEngineRuntime::isInitialized() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_initialized;
}

std::string KeyKeyEngineRuntime::lastError() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_lastError;
}

std::string KeyKeyEngineRuntime::locale() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_locale;
}

std::wstring KeyKeyEngineRuntime::dataDirectory() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_dataDir;
}

std::wstring KeyKeyEngineRuntime::userDirectory() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_userDir;
}

std::string KeyKeyEngineRuntime::databaseVersion() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_databaseVersion;
}

void KeyKeyEngineRuntime::checkAndReloadConfigIfNeeded(bool force) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader || !m_loaderPolicy) {
        return;
    }
    bool signaled = false;
    if (m_reloadEvent && WaitForSingleObject(m_reloadEvent, 0) == WAIT_OBJECT_0) {
        ResetEvent(m_reloadEvent);
        signaled = true;
    }

    ULONGLONG now = GetTickCount64();
    if (!force && !signaled && (now - m_lastReloadCheckTick) < kConfigPollIntervalMs) {
        return;
    }
    m_lastReloadCheckTick = now;

    auto readFileTime64 = [](const std::string& utf8Path) -> ULONGLONG {
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        if (!GetFileAttributesExW(Utf8ToWide(utf8Path).c_str(), GetFileExInfoStandard, &fad)) {
            return 0;
        }
        ULARGE_INTEGER ui = {};
        ui.LowPart = fad.ftLastWriteTime.dwLowDateTime;
        ui.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        return ui.QuadPart;
    };

    const bool cinTablesChanged = refreshUserCinPackagesIfNeededLocked();
    const ULONGLONG loaderWriteTime = readFileTime64(m_loaderPolicy->propertyListPathForLoader());
    const bool loaderFileChanged = (loaderWriteTime != 0 && loaderWriteTime != m_lastLoaderWriteTime);

    if (!cinTablesChanged) {
        m_loader->syncLoaderConfig(false);
        if (m_loader->primaryInputMethod().empty()) {
            m_loader->setPrimaryInputMethod("SmartMandarin");
        }
    }
    const std::string activeIm = m_loader->primaryInputMethod();
    const ULONGLONG moduleWriteTime = activeIm.empty()
        ? 0
        : readFileTime64(m_loaderPolicy->propertyListPathFromIdentifier(activeIm));
    const bool moduleFileChanged = (activeIm != m_lastTrackedModuleId) ||
        (moduleWriteTime != 0 && moduleWriteTime != m_lastModuleWriteTime);

    if (force || signaled || cinTablesChanged || loaderFileChanged || moduleFileChanged) {
        if (!activeIm.empty()) {
            m_loader->forceSyncModuleConfigForNextRound(activeIm);
        }
        m_loader->syncSandwichConfig();
    } else {
        m_loader->syncSandwichConfig();
    }

    m_lastLoaderWriteTime = loaderWriteTime;
    m_lastModuleWriteTime = moduleWriteTime;
    m_lastTrackedModuleId = activeIm;
    loadAppearanceSettingsLocked();
}

KeyKeyAppearanceSettings KeyKeyEngineRuntime::appearanceSettings() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_appearance;
}

std::vector<KeyKeyInputMethodInfo> KeyKeyEngineRuntime::availableInputMethods() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::vector<KeyKeyInputMethodInfo> result;
    if (!m_loader) {
        return result;
    }
    std::vector<std::string> suppressed = ReadStringArrayFromDict(m_loader->configRootDictionary(), "ModulesSuppressedFromUI");
    std::set<std::string> suppressedSet(suppressed.begin(), suppressed.end());

    auto ims = m_loader->allInputMethodIdentifiersAndNames();
    for (const auto& pair : ims) {
        KeyKeyInputMethodInfo info;
        info.identifier = pair.first;
        info.localizedName = Utf8ToWide(pair.second);
        info.suppressed = (suppressedSet.count(pair.first) > 0);
        result.push_back(std::move(info));
    }
    return result;
}

std::string KeyKeyEngineRuntime::primaryInputMethod() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_loader ? m_loader->primaryInputMethod() : "";
}

std::wstring KeyKeyEngineRuntime::primaryInputMethodLocalizedName() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return L"KeyKey";
    }
    std::string primary = m_loader->primaryInputMethod();
    auto ims = m_loader->allInputMethodIdentifiersAndNames();
    for (const auto& pair : ims) {
        if (pair.first == primary) {
            return Utf8ToWide(pair.second);
        }
    }
    return Utf8ToWide(primary);
}

bool KeyKeyEngineRuntime::setPrimaryInputMethod(const std::string& identifier) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader || identifier.empty()) {
        return false;
    }
    const std::string previous = m_loader->primaryInputMethod();
    m_loader->setPrimaryInputMethod(identifier);
    if (m_loader->primaryInputMethod() != identifier) {
        if (!previous.empty()) {
            m_loader->setPrimaryInputMethod(previous);
        }
        return false;
    }
    return verifyLoaderPlistPersistedLocked();
}

std::string KeyKeyEngineRuntime::cycleNextInputMethod() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return "";
    }
    auto all = availableInputMethods();
    std::vector<std::string> enabled;
    for (const auto& im : all) {
        if (!im.suppressed) {
            enabled.push_back(im.identifier);
        }
    }
    if (enabled.empty()) {
        for (const auto& im : all) {
            enabled.push_back(im.identifier);
        }
    }
    if (enabled.empty()) {
        return "";
    }
    std::string current = m_loader->primaryInputMethod();
    size_t nextIdx = 0;
    for (size_t i = 0; i < enabled.size(); ++i) {
        if (enabled[i] == current) {
            nextIdx = (i + 1) % enabled.size();
            break;
        }
    }
    m_loader->setPrimaryInputMethod(enabled[nextIdx]);
    return enabled[nextIdx];
}

bool KeyKeyEngineRuntime::isSimplifiedChineseEnabled() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_loader && m_loader->isOutputFilterActivated(kSimplifiedFilterId);
}

bool KeyKeyEngineRuntime::toggleSimplifiedChinese() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return false;
    }
    m_loader->toggleOutputFilter(kSimplifiedFilterId);
    return m_loader->isOutputFilterActivated(kSimplifiedFilterId);
}

bool KeyKeyEngineRuntime::setSimplifiedChineseEnabled(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return false;
    }
    if (m_loader->isOutputFilterActivated(kSimplifiedFilterId) != enabled) {
        m_loader->toggleOutputFilter(kSimplifiedFilterId);
    }
    return m_loader->isOutputFilterActivated(kSimplifiedFilterId);
}

std::string KeyKeyEngineRuntime::activeReverseLookup() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return "";
    }
    for (const auto& af : m_loader->allAroundFilterIdentifiersAndNames()) {
        if (OVWildcard::Match(af.first, "ReverseLookup-*") && m_loader->isAroundFilterActivated(af.first)) {
            return af.first;
        }
    }
    return "";
}

bool KeyKeyEngineRuntime::setReverseLookup(const std::string& identifier) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader) {
        return false;
    }
    for (const auto& af : m_loader->allAroundFilterIdentifiersAndNames()) {
        if (OVWildcard::Match(af.first, "ReverseLookup-*") && m_loader->isAroundFilterActivated(af.first)) {
            if (af.first != identifier) {
                m_loader->toggleAroundFilter(af.first);
            }
        }
    }
    if (!identifier.empty() && !m_loader->isAroundFilterActivated(identifier)) {
        m_loader->toggleAroundFilter(identifier);
    }
    return activeReverseLookup() == identifier && verifyLoaderPlistPersistedLocked();
}

std::vector<KeyKeySymbolCategory> KeyKeyEngineRuntime::symbolCategories() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_symbolCategories;
}

const std::vector<KeyKeyPunctuationKey>& KeyKeyEngineRuntime::punctuationKeyboard() const {
    return m_punctuationKeyboard;
}

std::wstring KeyKeyEngineRuntime::convertOutputFilters(const std::wstring& input) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_loader || input.empty()) {
        return input;
    }
    std::string text = WideToUtf8(input);
    if (m_loader->isOutputFilterActivated(kSimplifiedFilterId)) {
        OVModule* mod = m_loader->moduleWithName(kSimplifiedFilterId);
        if (mod) {
            OVEventHandlingContext* ctx = mod->createContext();
            if (ctx) {
                text = ctx->filterText(text, m_loaderService);
                delete ctx;
            }
        }
    }
    return Utf8ToWide(text);
}

std::unique_ptr<KeyKeyEngineSession> KeyKeyEngineRuntime::createSession() {
    return std::make_unique<KeyKeyEngineSession>(this);
}

// ---------------------------------------------------------------------------
// KeyKeyEngineSession
// ---------------------------------------------------------------------------

KeyKeyEngineSession::KeyKeyEngineSession(KeyKeyEngineRuntime* runtime)
    : m_runtime(runtime) {
    if (m_runtime) {
        std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
        if (m_runtime->m_loader) {
            m_context = m_runtime->m_loader->createContext();
            m_alphanumericMode = (m_runtime->m_appearance.initialInputMode == "English");
        }
    }
}

KeyKeyEngineSession::~KeyKeyEngineSession() {
    deactivate();
    if (m_runtime) {
        std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
        delete m_context;
        m_context = nullptr;
    }
}

void KeyKeyEngineSession::activate() {
    if (!m_runtime) {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_context || m_activated) {
        return;
    }
    m_runtime->checkAndReloadConfigIfNeeded(false);
    m_context->candidateService()->setOneDimensionalPanelVertical(!m_runtime->m_appearance.horizontalCandidatePanel);
    m_context->activate();
    m_activated = true;
}

void KeyKeyEngineSession::deactivate() {
    if (!m_runtime) {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_context || !m_activated) {
        return;
    }
    m_context->clear();
    m_context->deactivate();
    m_activated = false;
}

void KeyKeyEngineSession::clearComposition() {
    if (!m_runtime) {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (m_context) {
        m_context->clear();
    }
    m_shiftTapPending = false;
}

void KeyKeyEngineSession::cancelPendingShiftTap() {
    if (!m_runtime) {
        m_shiftTapPending = false;
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
}

bool KeyKeyEngineSession::isAlphanumericMode() const {
    return m_alphanumericMode;
}

void KeyKeyEngineSession::setAlphanumericMode(bool alphanumeric) {
    m_alphanumericMode = alphanumeric;
}

bool KeyKeyEngineSession::isFullWidthMode() const {
    return m_fullWidthMode;
}

void KeyKeyEngineSession::setFullWidthMode(bool fullWidth) {
    m_fullWidthMode = fullWidth;
}

bool KeyKeyEngineSession::isComposing() const {
    if (!m_runtime) {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_context) {
        return false;
    }
    return !m_context->composingText()->isEmpty() || !m_context->readingText()->isEmpty();
}

bool KeyKeyEngineSession::isCandidateVisible() const {
    if (!m_runtime) {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_context) {
        return false;
    }
    auto* svc = m_context->candidateService();
    return svc->accessVerticalCandidatePanel()->isVisible() ||
           svc->accessHorizontalCandidatePanel()->isVisible();
}

std::wstring KeyKeyEngineSession::toFullWidthAscii(char c) const {
    if (c == ' ') {
        return L"\u3000";
    }
    if (c >= 0x21 && c <= 0x7E) {
        return std::wstring(1, static_cast<wchar_t>(0xFF00 + (c - 0x20)));
    }
    return std::wstring(1, static_cast<wchar_t>(static_cast<unsigned char>(c)));
}

bool KeyKeyEngineSession::shouldPassThroughWhenIdle(UINT vk, bool ctrl, bool alt, bool win, bool shift) const {
    if (win) {
        return true;
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        return true;
    }
    if (vk == VK_TAB || vk == VK_RETURN || vk == VK_BACK || vk == VK_ESCAPE ||
        vk == VK_DELETE || vk == VK_INSERT || vk == VK_HOME || vk == VK_END ||
        vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
        vk == VK_PRIOR || vk == VK_NEXT) {
        return true;
    }
    if (ctrl && !alt && vk == VK_SPACE) {
        return true;
    }
    if (alt && !ctrl) {
        return true;
    }
    // Pass through standard application Ctrl shortcuts unless it's our explicit Ctrl+\, Ctrl+0, Ctrl+1.
    if (ctrl && !alt) {
        if (vk == VK_OEM_5 || vk == '0' || vk == '1') {
            return false;
        }
        return true;
    }
    if (!ctrl && !alt && !shift && vk == VK_SPACE && !m_fullWidthMode) {
        return true;
    }
    return false;
}

KeyKeyStepResult KeyKeyEngineSession::toggleAlphanumericModeWithToast() {
    KeyKeyStepResult res;
    if (!m_runtime) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
    if (m_context && isComposing()) {
        std::string residue = m_context->residueComposingTextBeforeDeactivation();
        if (!residue.empty()) {
            res.committedText = KeyKeyEngineRuntime::Utf8ToWide(residue);
        }
        m_context->clear();
    }
    m_alphanumericMode = !m_alphanumericMode;
    res.handled = true;
    res.stateChanged = true;
    if (m_runtime->m_appearance.showNotifyWindow) {
        res.statusToastTitle = L"KeyKey";
        res.statusToastBody = m_alphanumericMode
            ? (m_fullWidthMode ? L"英文 / 全形" : L"英文 / 半形")
            : (m_fullWidthMode ? L"中文 / 全形" : L"中文 / 半形");
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::toggleFullWidthModeWithToast() {
    KeyKeyStepResult res;
    if (!m_runtime) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
    if (m_runtime->m_loaderService) {
        m_runtime->m_loaderService->resetState();
    }
    if (m_context) {
        res = populateSnapshotLocked(true);
    }
    m_fullWidthMode = !m_fullWidthMode;
    res.handled = true;
    res.stateChanged = true;
    if (m_runtime->m_appearance.showNotifyWindow) {
        res.statusToastTitle = L"KeyKey";
        res.statusToastBody = m_fullWidthMode ? L"全形模式" : L"半形模式";
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::toggleSimplifiedChineseWithToast() {
    KeyKeyStepResult res;
    if (!m_runtime) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
    if (m_runtime->m_loaderService) {
        m_runtime->m_loaderService->resetState();
    }
    if (m_context) {
        res = populateSnapshotLocked(true);
    }
    bool enabled = m_runtime->toggleSimplifiedChinese();
    res.handled = true;
    res.stateChanged = true;
    if (m_runtime->m_appearance.showNotifyWindow) {
        res.statusToastTitle = L"KeyKey";
        res.statusToastBody = enabled ? L"簡體中文輸出：開啟" : L"簡體中文輸出：關閉";
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::cycleInputMethodWithToast() {
    KeyKeyStepResult res;
    if (!m_runtime) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
    if (m_context && isComposing()) {
        std::string residue = m_context->residueComposingTextBeforeDeactivation();
        if (!residue.empty()) {
            res.committedText = KeyKeyEngineRuntime::Utf8ToWide(residue);
        }
        m_context->clear();
    }
    m_runtime->cycleNextInputMethod();
    m_alphanumericMode = false;
    res.handled = true;
    res.stateChanged = true;
    if (m_runtime->m_appearance.showNotifyWindow) {
        res.statusToastTitle = L"切換輸入法";
        res.statusToastBody = m_runtime->primaryInputMethodLocalizedName();
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::selectInputMethodWithToast(const std::string& identifier) {
    KeyKeyStepResult res;
    if (!m_runtime) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    m_shiftTapPending = false;
    if (m_context && isComposing()) {
        std::string residue = m_context->residueComposingTextBeforeDeactivation();
        if (!residue.empty()) {
            res.committedText = KeyKeyEngineRuntime::Utf8ToWide(residue);
        }
        m_context->clear();
    }
    if (!m_runtime->setPrimaryInputMethod(identifier)) {
        return res;
    }
    m_alphanumericMode = false;
    res.handled = true;
    res.stateChanged = true;
    if (m_runtime->m_appearance.showNotifyWindow) {
        res.statusToastTitle = L"切換輸入法";
        res.statusToastBody = m_runtime->primaryInputMethodLocalizedName();
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::handleVirtualKey(UINT vk,
                                                       UINT /*scanCode*/,
                                                       const BYTE keyState[256],
                                                       bool isKeyUp,
                                                       bool testOnly) {
    KeyKeyStepResult res;
    if (!m_runtime || !m_context) {
        return res;
    }

    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_activated) {
        activate();
    }

    const bool shiftDown = (keyState[VK_SHIFT] & 0x80) != 0;
    const bool ctrlDown = (keyState[VK_CONTROL] & 0x80) != 0;
    const bool altDown = (keyState[VK_MENU] & 0x80) != 0;
    const bool winDown = ((keyState[VK_LWIN] & 0x80) != 0) || ((keyState[VK_RWIN] & 0x80) != 0);
    const bool capsLockOn = (keyState[VK_CAPITAL] & 0x01) != 0;
    const bool isShiftKey = (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT);

    // Handle single Shift tap to toggle Chinese / English mode.
    // Note: Under Windows TSF, non-eaten VK_SHIFT down only reaches OnTestKeyDown (testOnly=true),
    // never OnKeyDown, so arm/cancel state must track keydown transitions during testOnly too.
    if (isShiftKey) {
        const auto& cfg = m_runtime->m_appearance;
        if (cfg.ignoreShiftToggle || cfg.capsLockAlphanumeric) {
            m_shiftTapPending = false;
            return res;
        }
        if (!isKeyUp) {
            if (!ctrlDown && !altDown && !winDown) {
                if (!m_shiftTapPending) {
                    m_shiftTapPending = true;
                    m_shiftDownTick = GetTickCount64();
                }
            } else {
                m_shiftTapPending = false;
            }
            return res;
        } else {
            if (m_shiftTapPending && (GetTickCount64() - m_shiftDownTick) < kShiftTapTimeoutMs) {
                if (testOnly) {
                    res.handled = true;
                    return res;
                }
                m_shiftTapPending = false;
                return toggleAlphanumericModeWithToast();
            }
            m_shiftTapPending = false;
            return res;
        }
    }

    if (!isKeyUp) {
        m_shiftTapPending = false;
    }
    if (isKeyUp) {
        return res;
    }

    if (vk == VK_CAPITAL || vk == VK_LWIN || vk == VK_RWIN || vk == VK_CONTROL || vk == VK_MENU) {
        return res;
    }

    // Shift+Space: Full-width / Half-width toggle.
    if (vk == VK_SPACE && shiftDown && !ctrlDown && !altDown && !winDown) {
        if (testOnly) {
            res.handled = true;
            return res;
        }
        return toggleFullWidthModeWithToast();
    }

    // Ctrl+\ : cycle input method.
    if (vk == VK_OEM_5 && ctrlDown && !altDown && !winDown) {
        if (testOnly) {
            res.handled = true;
            return res;
        }
        return cycleInputMethodWithToast();
    }

    // Ctrl+Alt+, : open symbol/punctuation popup.
    if (vk == VK_OEM_COMMA && ctrlDown && altDown && !winDown) {
        if (testOnly) {
            res.handled = true;
            return res;
        }
        if (m_runtime->m_loaderService) {
            m_runtime->m_loaderService->resetState();
        }
        res = populateSnapshotLocked(true);
        res.handled = true;
        res.openSymbolWindow = true;
        return res;
    }

    // Ctrl+Alt+<toggleKey> (default 'S'): toggle Simplified Chinese output.
    if (ctrlDown && altDown && !winDown && !m_runtime->m_appearance.chineseConverterToggleKey.empty()) {
        char target = static_cast<char>(std::toupper(static_cast<unsigned char>(m_runtime->m_appearance.chineseConverterToggleKey[0])));
        if (vk == static_cast<UINT>(target)) {
            if (testOnly) {
                res.handled = true;
                return res;
            }
            return toggleSimplifiedChineseWithToast();
        }
    }

    const bool composingOrCand = isComposing() || isCandidateVisible();
    if (!composingOrCand) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
        m_context->candidateService()->setOneDimensionalPanelVertical(!m_runtime->m_appearance.horizontalCandidatePanel);
    }

    // Effective alphanumeric mode (either user toggled English or CapsLock alphanumeric mode enabled).
    const bool effectiveAlpha = m_alphanumericMode ||
        (m_runtime->m_appearance.capsLockAlphanumeric && capsLockOn);

    if (effectiveAlpha && !composingOrCand) {
        if (m_fullWidthMode && !ctrlDown && !altDown && !winDown) {
            if (vk == VK_SPACE) {
                res.handled = true;
                if (!testOnly) {
                    res.committedText = L"\u3000";
                }
                return res;
            }
            char ch = 0;
            bool effCaps = m_runtime->m_appearance.capsLockAlphanumeric ? false : capsLockOn;
            if (KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(vk, shiftDown, effCaps, ch)) {
                res.handled = true;
                if (!testOnly) {
                    res.committedText = toFullWidthAscii(ch);
                }
                return res;
            }
        } else if (m_runtime->m_appearance.capsLockAlphanumeric && capsLockOn && !ctrlDown && !altDown && !winDown) {
            // CapsLock English mode outputs lowercase by default and uppercase with Shift.
            if (vk >= 'A' && vk <= 'Z') {
                res.handled = true;
                if (!testOnly) {
                    char ch = static_cast<char>(shiftDown ? vk : (vk - 'A' + 'a'));
                    res.committedText = std::wstring(1, static_cast<wchar_t>(ch));
                }
                return res;
            }
        }
        return res; // Pass straight through to host app.
    }

    if (!composingOrCand && shouldPassThroughWhenIdle(vk, ctrlDown, altDown, winDown, shiftDown)) {
        return res;
    }

    // Idle full-width space in Chinese mode.
    if (!composingOrCand && vk == VK_SPACE && !shiftDown && !ctrlDown && !altDown && m_fullWidthMode) {
        res.handled = true;
        if (!testOnly) {
            res.committedText = L"\u3000";
        }
        return res;
    }

    // Map Win32 virtual key to OpenVanilla keyCode + OVKeyMask.
    unsigned int ovModifiers = 0;
    if (shiftDown) ovModifiers |= OVKeyMask::Shift;
    if (ctrlDown)  ovModifiers |= OVKeyMask::Ctrl;
    if (altDown)   ovModifiers |= OVKeyMask::Alt;
    if (capsLockOn && !m_runtime->m_appearance.capsLockAlphanumeric) ovModifiers |= OVKeyMask::CapsLock;
    if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) ovModifiers |= OVKeyMask::NumLock;

    unsigned int ovKeyCode = 0;
    switch (vk) {
        case VK_SPACE:  ovKeyCode = OVKeyCode::Space; break;
        case VK_RETURN: ovKeyCode = OVKeyCode::Return; break;
        case VK_BACK:   ovKeyCode = OVKeyCode::Backspace; break;
        case VK_ESCAPE: ovKeyCode = OVKeyCode::Esc; break;
        case VK_TAB:    ovKeyCode = OVKeyCode::Tab; break;
        case VK_DELETE: ovKeyCode = OVKeyCode::Delete; break;
        case VK_HOME:   ovKeyCode = OVKeyCode::Home; break;
        case VK_END:    ovKeyCode = OVKeyCode::End; break;
        case VK_LEFT:   ovKeyCode = OVKeyCode::Left; break;
        case VK_RIGHT:  ovKeyCode = OVKeyCode::Right; break;
        case VK_UP:     ovKeyCode = OVKeyCode::Up; break;
        case VK_DOWN:   ovKeyCode = OVKeyCode::Down; break;
        case VK_PRIOR:  ovKeyCode = OVKeyCode::PageUp; break;
        case VK_NEXT:   ovKeyCode = OVKeyCode::PageDown; break;
        default: {
            char printable = 0;
            if (KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(vk, shiftDown, capsLockOn, printable)) {
                ovKeyCode = static_cast<unsigned int>(static_cast<unsigned char>(printable));
            } else {
                return res;
            }
            break;
        }
    }

    if (testOnly) {
        res.handled = true;
        return res;
    }

    return handleOVKey(ovKeyCode, ovModifiers);
}

KeyKeyStepResult KeyKeyEngineSession::handleOVKey(unsigned int keyCode,
                                                  unsigned int ovModifiers,
                                                  const std::string& directText) {
    KeyKeyStepResult res;
    if (!m_runtime || !m_context) {
        return res;
    }

    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (!m_activated) {
        activate();
    }

    m_runtime->m_loaderService->resetState();
    m_context->candidateService()->setOneDimensionalPanelVertical(!m_runtime->m_appearance.horizontalCandidatePanel);

    std::unique_ptr<OVKey> key;
    if (!directText.empty()) {
        key = std::make_unique<OVKey>(new PVKeyImpl(directText, ovModifiers | OVKeyMask::DirectText));
    } else {
        key = std::make_unique<OVKey>(new PVKeyImpl(keyCode, ovModifiers));
    }

    bool handled = m_context->handleKeyEvent(key.get());
    res = populateSnapshotLocked(handled);

    if (m_fullWidthMode && !res.committedText.empty() && res.committedText.size() == 1 &&
        res.committedText[0] >= 0x20 && res.committedText[0] <= 0x7E) {
        res.committedText = toFullWidthAscii(static_cast<char>(res.committedText[0]));
    }
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::selectCandidateAtPageIndex(size_t pageLocalIndex) {
    KeyKeyStepResult res;
    if (!m_runtime || !m_context) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    auto* svc = m_context->candidateService();
    PVOneDimensionalCandidatePanel* panel = svc->accessVerticalCandidatePanel();
    if (svc->lastUsedPanel() == svc->accessHorizontalCandidatePanel()) {
        panel = svc->accessHorizontalCandidatePanel();
    }
    if (!panel || !panel->isVisible() || !panel->isInControl()) {
        return res;
    }
    if (pageLocalIndex >= panel->currentPageCandidateCount()) {
        return res;
    }
    OVKey candKey = panel->candidateKeyAtIndex(pageLocalIndex);
    if (candKey.keyCode() == 0) {
        return res;
    }
    m_runtime->m_loaderService->resetState();
    bool handled = m_context->handleKeyEvent(&candKey);
    return populateSnapshotLocked(handled);
}

KeyKeyStepResult KeyKeyEngineSession::changeCandidatePage(bool nextPage) {
    return handleOVKey(nextPage ? OVKeyCode::PageDown : OVKeyCode::PageUp, 0);
}

KeyKeyStepResult KeyKeyEngineSession::cancelCandidates() {
    return handleOVKey(OVKeyCode::Esc, 0);
}

KeyKeyStepResult KeyKeyEngineSession::commitDirectText(const std::wstring& text) {
    KeyKeyStepResult res;
    if (!m_runtime || text.empty()) {
        return res;
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    if (m_context && isComposing()) {
        return handleOVKey(0, OVKeyMask::DirectText, KeyKeyEngineRuntime::WideToUtf8(text));
    }
    res.handled = true;
    res.stateChanged = true;
    res.committedText = m_runtime->convertOutputFilters(text);
    return res;
}

KeyKeyStepResult KeyKeyEngineSession::snapshotState() const {
    if (!m_runtime || !m_context) {
        return {};
    }
    std::lock_guard<std::recursive_mutex> lock(m_runtime->m_mutex);
    return populateSnapshotLocked(false);
}

KeyKeyStepResult KeyKeyEngineSession::populateSnapshotLocked(bool handled) const {
    KeyKeyStepResult res;
    res.handled = handled;
    res.beep = m_runtime->m_loaderService->shouldBeep();

    PVTextBuffer* comp = m_context->composingText();
    PVTextBuffer* reading = m_context->readingText();

    if (comp->isCommitted()) {
        res.committedText = KeyKeyEngineRuntime::Utf8ToWide(comp->composedCommittedText());
        comp->finishCommit();
        res.stateChanged = true;
    }

    if (comp->shouldUpdate() || reading->shouldUpdate()) {
        res.stateChanged = true;
        comp->finishUpdate();
        reading->finishUpdate();
    }

    PVCombinedUTF16TextBuffer combined(*comp, *reading, false, false);
    res.composingText = combined.wideComposedText();
    res.cursorIndex = combined.wideCursorPosition();

    // Map active reading/highlight or cursor-containing word segment to solid underline ranges.
    const auto& wideSegs = combined.wideSegmentPairs();
    bool hasExplicitHighlight = false;
    for (const auto& seg : wideSegs) {
        if ((seg.second == PVCombinedUTF16TextBuffer::Highlight || seg.second == PVCombinedUTF16TextBuffer::Reading) &&
            seg.first.second > 0) {
            res.solidHighlightRanges.emplace_back(seg.first.first, seg.first.second);
            hasExplicitHighlight = true;
        }
    }
    if (!hasExplicitHighlight) {
        for (const auto& seg : wideSegs) {
            if (seg.second == PVCombinedUTF16TextBuffer::WordSegment && seg.first.second > 0) {
                size_t start = seg.first.first;
                size_t end = start + seg.first.second;
                if ((res.cursorIndex >= start && res.cursorIndex < end) ||
                    (res.cursorIndex == res.composingText.size() && end == res.composingText.size())) {
                    res.solidHighlightRanges.emplace_back(start, seg.first.second);
                    break;
                }
            }
        }
    }

    if (!comp->toolTipText().empty()) {
        res.toolTipText = KeyKeyEngineRuntime::Utf8ToWide(comp->toolTipText());
        comp->clearToolTip();
    } else if (!m_runtime->m_loaderService->notifyMessage().empty()) {
        res.toolTipText = KeyKeyEngineRuntime::Utf8ToWide(m_runtime->m_loaderService->notifyMessage().back());
    }

    auto* svc = m_context->candidateService();
    PVOneDimensionalCandidatePanel* panel = svc->accessVerticalCandidatePanel();
    res.candidateHorizontal = false;
    if (svc->lastUsedPanel() == svc->accessHorizontalCandidatePanel()) {
        panel = svc->accessHorizontalCandidatePanel();
        res.candidateHorizontal = true;
    } else if (!panel->isVisible() && svc->accessHorizontalCandidatePanel()->isVisible()) {
        panel = svc->accessHorizontalCandidatePanel();
        res.candidateHorizontal = true;
    }

    if (panel && panel->isVisible()) {
        res.candidateVisible = true;
        res.candidateHorizontal = m_runtime->m_appearance.horizontalCandidatePanel;
        res.currentPage = panel->currentPage();
        res.pageCount = panel->pageCount();
        res.candidatesPerPage = panel->candidatesPerPage();
        res.highlightedCandidateIndex = panel->currentHightlightIndex();

        OVCandidateList* list = panel->candidateList();
        const size_t total = list->size();
        res.allCandidates.reserve(total);
        for (size_t i = 0; i < total; ++i) {
            res.allCandidates.push_back(KeyKeyEngineRuntime::Utf8ToWide(list->candidateAtIndex(i)));
        }

        const size_t pageStart = res.currentPage * res.candidatesPerPage;
        const size_t pageCountItems = panel->currentPageCandidateCount();
        for (size_t i = 0; i < pageCountItems; ++i) {
            res.candidates.push_back(KeyKeyEngineRuntime::Utf8ToWide(list->candidateAtIndex(pageStart + i)));
            OVKey ck = panel->candidateKeyAtIndex(i);
            wchar_t keyChar = (ck.keyCode() >= 32 && ck.keyCode() <= 126)
                ? static_cast<wchar_t>(ck.keyCode())
                : static_cast<wchar_t>(L'1' + (i % 9));
            res.selectionKeys.push_back(keyChar);
        }
        panel->finishUpdate();
    }

    return res;
}

} // namespace KeyKeyWin
