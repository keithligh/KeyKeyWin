//
// KeyKeyCoreTests.cpp
// Automated end-to-end verification of KeyKeyCore, KeyKey.db, Mandarin/Cangjie/Simplex,
// HanConvert, Full-Width, Shifted ASCII punctuation contract, and PhraseBridge persistence.
//

#include "../WindowsModern/Core/KeyKeyEngine.h"
#include "../WindowsModern/Core/PhraseBridge.h"

#include <OpenVanilla.h>
#include <PlainVanilla.h>
#include <Mandarin.h>
#include <BPMFUserPhraseHelper.h>

#include <aclapi.h>
#include <sddl.h>

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace KeyKeyWin;
using namespace OpenVanilla;
using namespace Formosa::Mandarin;
using namespace Manjusri;

namespace {

int g_failures = 0;

void Expect(bool cond, const std::string& label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << std::endl;
        ++g_failures;
    } else {
        std::cout << "[PASS] " << label << std::endl;
    }
}

void TypeKeys(KeyKeyEngineSession& session, const std::string& seq, std::wstring& committedAccum, KeyKeyStepResult& lastRes) {
    for (char ch : seq) {
        unsigned int code = static_cast<unsigned int>(static_cast<unsigned char>(ch));
        unsigned int mods = 0;
        if (ch == '<' || ch == '>' || ch == '?' || ch == '!' || (ch >= 'A' && ch <= 'Z')) {
            mods |= OVKeyMask::Shift;
        }
        lastRes = session.handleOVKey(code, mods);
        if (!lastRes.committedText.empty()) {
            committedAccum += lastRes.committedText;
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: KeyKeyCoreTests <cooked_data_dir>" << std::endl;
        return 1;
    }

    std::wstring dataDir = KeyKeyEngineRuntime::Utf8ToWide(argv[1]);
    std::filesystem::path tempUser = std::filesystem::temp_directory_path() /
        ("KeyKeyCoreTests_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(tempUser, ec);
    std::filesystem::create_directories(tempUser, ec);
    std::wstring userDir = tempUser.wstring();

    // 1. Verify Formosa Bopomofo layouts & shifted ASCII contract (docs/SYSTEM_KNOWLEDGE.md #1 & #2)
    {
        BopomofoReadingBuffer buf(BopomofoKeyboardLayout::StandardLayout());
        Expect(buf.combineKey('s') && buf.combineKey('u') && buf.combineKey('3'), "Formosa Standard layout composes su3 (ㄋㄧˇ)");
        Expect(buf.composedString() == "\xE3\x84\x8B\xE3\x84\xA7\xCB\x87", "Formosa composedString matches ㄋㄧˇ");

        char outComma = 0, outShiftComma = 0;
        Expect(KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(VK_OEM_COMMA, false, false, outComma) && outComma == ',',
               "Unshifted VK_OEM_COMMA -> ','");
        Expect(KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(VK_OEM_COMMA, true, false, outShiftComma) && outShiftComma == '<',
               "Shifted VK_OEM_COMMA -> '<' (shifted ASCII contract)");
    }

    // 2. Boot runtime against cooked KeyKey.db in isolated user directory
    KeyKeyEngineRuntime runtime(dataDir, userDir, "zh_TW", false);
    Expect(runtime.isInitialized(), "KeyKeyEngineRuntime initialized: " + runtime.lastError());
    Expect(!runtime.databaseVersion().empty(), "Cooked database version present: " + runtime.databaseVersion());

    auto ims = runtime.availableInputMethods();
    Expect(ims.size() >= 4, "At least 4 input methods registered (SmartMandarin, TraditionalMandarin, Cangjie, Simplex)");

    // 3. Smart Mandarin typing flow: su3cl3 -> 你好, Enter commits 你好
    {
        Expect(runtime.setPrimaryInputMethod("SmartMandarin"), "Select SmartMandarin");
        auto session = runtime.createSession();
        session->activate();

        std::wstring committed;
        KeyKeyStepResult res;
        TypeKeys(*session, "su3cl3", committed, res);
        Expect(res.composingText == L"\u4F60\u597D", "SmartMandarin su3cl3 composes 你好");

        // Open candidates with Down arrow
        res = session->handleOVKey(OVKeyCode::Down, 0);
        Expect(res.candidateVisible && !res.candidates.empty(), "SmartMandarin Down opens candidate list");

        // Cancel candidates with Esc, then commit with Return
        res = session->cancelCandidates();
        Expect(!res.candidateVisible, "Esc closes candidate list");
        res = session->handleOVKey(OVKeyCode::Return, 0);
        Expect(res.committedText == L"\u4F60\u597D", "Enter commits 你好");

        // Shifted comma (<) must produce full-width Chinese comma ， (NOT ㄝ!)
        res = session->handleOVKey('<', OVKeyMask::Shift);
        if (res.committedText.empty() && !res.composingText.empty()) {
            res = session->handleOVKey(OVKeyCode::Return, 0);
        }
        Expect(res.committedText == L"\uFF0C", "Shifted comma '<' produces full-width ，");

        // Unshifted comma (,) must start Bopomofo ㄝ reading
        res = session->handleOVKey(',', 0);
        Expect(res.composingText == L"\u311D", "Unshifted comma ',' starts Bopomofo reading ㄝ");
        session->clearComposition();

        // Simplified Chinese output filter (TC2SC): 台灣國語輸入法 -> 台湾国语输入法
        Expect(runtime.setSimplifiedChineseEnabled(true), "Enable TC2SC output filter");
        std::wstring simp = runtime.convertOutputFilters(L"\u53F0\u7063\u570B\u8A9E\u8F38\u5165\u6CD5");
        Expect(simp == L"\u53F0\u6E7E\u56FD\u8BED\u8F93\u5165\u6CD5", "TC2SC converts 台灣國語輸入法 -> 台湾国语输入法");
        Expect(!runtime.setSimplifiedChineseEnabled(false), "Disable TC2SC output filter");

        // Deactivate flushes learned caches without error
        session->deactivate();
    }

    // 4. Traditional Mandarin (傳統注音)
    {
        Expect(runtime.setPrimaryInputMethod("TraditionalMandarin"), "Select TraditionalMandarin");
        auto session = runtime.createSession();
        session->activate();
        std::wstring committed;
        KeyKeyStepResult res;
        TypeKeys(*session, "su3", committed, res);
        Expect(res.candidateVisible || !committed.empty(), "TraditionalMandarin su3 presents candidates or commits");
        session->deactivate();
    }

    // 5. Cangjie (Generic-cj-cin) & Simplex (Generic-simplex-cin)
    {
        Expect(runtime.setPrimaryInputMethod("Generic-cj-cin"), "Select Cangjie (Generic-cj-cin)");
        auto session = runtime.createSession();
        session->activate();
        KeyKeyStepResult res = session->handleOVKey('a', 0);
        Expect(res.handled, "Cangjie handles radical key 'a' (日)");
        res = session->handleOVKey(OVKeyCode::Space, 0);
        Expect(res.committedText == L"\u65E5" || res.candidateVisible, "Cangjie 'a' + Space resolves 日");
        session->deactivate();

        Expect(runtime.setPrimaryInputMethod("Generic-simplex-cin"), "Select Simplex (Generic-simplex-cin)");
        auto simSession = runtime.createSession();
        simSession->activate();
        res = simSession->handleOVKey('a', 0);
        Expect(res.handled, "Simplex handles radical key 'a'");
        simSession->deactivate();
    }

    // 6. Verify PhraseBridge C-ABI persistence (add, read, lookup, export, delete, import)
    {
        std::wstring userDb = (tempUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
        std::wstring sysDb = (std::filesystem::path(dataDir) / "Databases" / "KeyKey.db").wstring();

        Expect(KeyKeyPhrase_AddOrUpdate(userDb.c_str(), L"\u6E2C\u8A66\u8A5E", L"\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA") == 1,
               "PhraseBridge AddOrUpdate succeeds");
        Expect(KeyKeyPhrase_GetCount(userDb.c_str()) == 1, "PhraseBridge GetCount == 1");

        wchar_t phraseBuf[128] = {}, readingBuf[256] = {};
        Expect(KeyKeyPhrase_GetRow(userDb.c_str(), 0, phraseBuf, 128, readingBuf, 256) == 1 &&
               std::wstring(phraseBuf) == L"\u6E2C\u8A66\u8A5E",
               "PhraseBridge GetRow matches inserted phrase");

        wchar_t lookupBuf[256] = {};
        Expect(KeyKeyPhrase_GetReadingsForChar(sysDb.c_str(), L"\u597D", lookupBuf, 256) == 1 &&
               std::wstring(lookupBuf).find(L"\u310F\u3120\u02C7") != std::wstring::npos,
               "PhraseBridge GetReadingsForChar finds ㄏㄠˇ for 好");

        std::wstring expPath = (tempUser / "phrases_export.txt").wstring();
        Expect(KeyKeyPhrase_ExportFile(userDb.c_str(), expPath.c_str()) == 1, "PhraseBridge ExportFile succeeds");
        Expect(KeyKeyPhrase_DeleteRow(userDb.c_str(), 0) == 1, "PhraseBridge DeleteRow succeeds");
        Expect(KeyKeyPhrase_GetCount(userDb.c_str()) == 0, "PhraseBridge count is 0 after delete");
        Expect(KeyKeyPhrase_ImportFile(userDb.c_str(), expPath.c_str()) == 1, "PhraseBridge ImportFile succeeds");
        Expect(KeyKeyPhrase_GetCount(userDb.c_str()) == 1, "PhraseBridge count restored to 1 after import");
    }

    // 7. Verify symbol/canned message categories loaded from KeyKey.db
    {
        auto cats = runtime.symbolCategories();
        Expect(cats.size() >= 2, "Loaded symbol & canned message categories from prepopulated_service_data");
    }

    // 8. Verify custom user .cin installation under DataTables\Generic\ is discovered and typeable
    {
        std::filesystem::path customUserDir = tempUser / "CustomCinUser";
        std::filesystem::path genericDir = customUserDir / "DataTables" / "Generic";
        std::filesystem::create_directories(genericDir, ec);
        std::filesystem::path customCin = genericDir / "customtest.cin";
        {
            std::ofstream ofs(customCin, std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename CustomTest\n"
                << "%cname \xE8\x87\xAA\xE8\xA8\x82\xE6\xB8\xAC\xE8\xA9\xA6\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "z \xE6\xB8\xAC\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "z \xE6\xB8\xAC\xE8\xA9\xA6\xE6\x88\x90\xE5\x8A\x9F\n"
                << "%chardef end\n";
        }

        KeyKeyEngineRuntime customRt(dataDir, customUserDir.wstring(), "zh_TW", false);
        Expect(customRt.isInitialized(), "Custom .cin runtime initialized");
        auto customIms = customRt.availableInputMethods();
        bool foundCustom = false;
        for (const auto& im : customIms) {
            if (im.identifier == "Generic-customtest-cin") {
                foundCustom = true;
                break;
            }
        }
        Expect(foundCustom, "OVIMGenericPackage discovers user DataTables\\Generic\\customtest.cin as Generic-customtest-cin");
        if (foundCustom) {
            Expect(customRt.setPrimaryInputMethod("Generic-customtest-cin"), "Select Generic-customtest-cin");
            auto s = customRt.createSession();
            s->activate();
            KeyKeyStepResult r = s->handleOVKey('z', 0);
            r = s->handleOVKey(OVKeyCode::Space, 0);
            Expect(r.committedText == L"\u6E2C\u8A66\u6210\u529F", "Custom .cin table 'z' + Space commits 測試成功");
            s->deactivate();
        }
    }

    // 9. Verify same-second multi-process / AppContainer hot-reload for BOTH loader and module plists
    //    (proves OVPathHelper::TimestampForPath 100ns NTFS resolution without synthetic +2s SetFileTime)
    {
        // Wait until first half of a Unix second so initial runtime creation and rapid plist writes
        // land inside the exact same 1-second _wstat bucket.
        for (int spin = 0; spin < 20; ++spin) {
            FILETIME ft = {};
            GetSystemTimeAsFileTime(&ft);
            ULARGE_INTEGER ui = {};
            ui.LowPart = ft.dwLowDateTime;
            ui.HighPart = ft.dwHighDateTime;
            if ((ui.QuadPart % 10000000ULL) < 4000000ULL) {
                break;
            }
            Sleep(50);
        }

        std::filesystem::path reloadUserDir = tempUser / "HotReloadUser";
        std::filesystem::create_directories(reloadUserDir, ec);
        KeyKeyEngineRuntime rtReload(dataDir, reloadUserDir.wstring(), "zh_TW", false);
        Expect(rtReload.isInitialized(), "Hot-reload runtime initialized");
        Expect(rtReload.setPrimaryInputMethod("Generic-cj-cin"), "Select Generic-cj-cin for hot-reload check");
        Expect(!rtReload.appearanceSettings().horizontalCandidatePanel, "Initial loader candidate panel style is vertical");

        auto s = rtReload.createSession();
        s->activate();
        KeyKeyStepResult rBefore = s->handleOVKey('a', 0);
        Expect(!rBefore.candidateVisible, "Cangjie default ComposeWhileTyping=false does not auto-open candidate panel on 'a'");
        s->clearComposition();

        // Write BOTH com.yahoo.KeyKey.plist and com.yahoo.KeyKey.Generic-cj-cin.plist ~30ms later
        // (same Unix second!) without signaling the shared reload event.
        Sleep(30);
        std::filesystem::path loaderPlist = reloadUserDir / "com.keykeywin.KeyKey.plist";
        {
            std::ofstream ofs(loaderPlist, std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\">\n<dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj-cin</string>\n"
                << "  <key>OneDimensionalCandidatePanelStyle</key><string>horizontal</string>\n"
                << "</dict>\n</plist>\n";
        }
        std::filesystem::path cjPlist = reloadUserDir / "com.keykeywin.KeyKey.Generic-cj-cin.plist";
        {
            std::ofstream ofs(cjPlist, std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\">\n<dict>\n"
                << "  <key>ComposeWhileTyping</key><string>true</string>\n"
                << "  <key>MatchOneChar</key><string>?</string>\n"
                << "  <key>MatchZeroOrMoreChar</key><string>*</string>\n"
                << "</dict>\n</plist>\n";
        }

        // Wait for the 1s poll interval to elapse WITHOUT touching the files again, then poll unforced.
        Sleep(1050);
        rtReload.checkAndReloadConfigIfNeeded(false);
        Expect(rtReload.appearanceSettings().horizontalCandidatePanel,
               "Same-second loader plist hot-reload updates OneDimensionalCandidatePanelStyle=horizontal");
        KeyKeyStepResult rAfter = s->handleOVKey('a', 0);
        Expect(rAfter.candidateVisible && !rAfter.candidates.empty(),
               "Same-second module plist hot-reload applies ComposeWhileTyping=true and auto-opens candidate panel");
        s->deactivate();
    }

    // 10. Verify read-only KeyKey.db under Program Files permissions + user phrase persistence
    {
        std::filesystem::path roDataDir = tempUser / "ReadOnlyData";
        std::filesystem::path roUserDir = tempUser / "ReadOnlyUser";
        std::filesystem::create_directories(roDataDir / "Databases", ec);
        std::filesystem::create_directories(roDataDir / "DataTables", ec);
        std::filesystem::create_directories(roUserDir, ec);
        std::filesystem::path srcDb = std::filesystem::path(dataDir) / "Databases" / "KeyKey.db";
        std::filesystem::path dstDb = roDataDir / "Databases" / "KeyKey.db";
        std::filesystem::copy_file(srcDb, dstDb, std::filesystem::copy_options::overwrite_existing, ec);
        SetFileAttributesW(dstDb.c_str(), FILE_ATTRIBUTE_READONLY);

        {
            KeyKeyEngineRuntime roRt(roDataDir.wstring(), roUserDir.wstring(), "zh_TW", false);
            Expect(roRt.isInitialized(), "Runtime initializes cleanly against FILE_ATTRIBUTE_READONLY KeyKey.db");
            auto s = roRt.createSession();
            s->activate();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*s, "su3cl3", committed, res);
            Expect(res.composingText == L"\u4F60\u597D", "Read-only KeyKey.db composes su3cl3 -> 你好");
            res = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(res.committedText == L"\u4F60\u597D", "Read-only KeyKey.db commits 你好");
            s->deactivate();
        }

        // Clear read-only attribute so temp directory cleanup succeeds cleanly.
        SetFileAttributesW(dstDb.c_str(), FILE_ATTRIBUTE_NORMAL);
    }

    {
        Expect(std::string(PVLOADERPOLICY_LOADER_IDENTIFIER) == "com.keykeywin.KeyKey",
               "Loader identifier macro uses com.keykeywin.KeyKey");
        Expect(std::string(PVLOADERPOLICY_LOADER_NAME) == "KeyKey",
               "Loader name macro uses KeyKey");
        auto s = runtime.createSession();
        s->activate();
        KeyKeyStepResult toggleRes = s->toggleAlphanumericModeWithToast();
        Expect(toggleRes.statusToastTitle == L"KeyKey",
               "Mode-toggle toast title uses KeyKey");
        s->deactivate();
    }

    // 11. (C1) Verify narrowed AppContainer (S-1-15-2-1) ACL strips legacy (OI)(CI) write grants
    //     and denies write access on DataTables & DataTables\Generic while keeping root plist & Mandarin DB writable
    {
        std::filesystem::path aclUserDir = tempUser / "AclNarrowedUser";
        std::filesystem::create_directories(aclUserDir / "DataTables" / "Generic", ec);
        std::filesystem::path rootPlist = aclUserDir / "com.keykeywin.KeyKey.plist";
        std::filesystem::path existingCin = aclUserDir / "DataTables" / "Generic" / "existing.cin";
        {
            std::ofstream ofs(rootPlist, std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict/></plist>\n";
        }
        {
            std::ofstream ofs(existingCin, std::ios::binary);
            ofs << "%gen_inp\n%ename Existing\n";
        }

        PSID appPkgSid = nullptr;
        Expect(ConvertStringSidToSidW(L"S-1-15-2-1", &appPkgSid) != FALSE, "Resolved S-1-15-2-1 SID");
        if (appPkgSid) {
            // Simulate legacy over-broad (OI)(CI) Modify grant on both root and DataTables\Generic\existing.cin.
            auto stampLegacyBroadModify = [&](const std::wstring& targetPath) {
                PACL oldDacl = nullptr;
                PSECURITY_DESCRIPTOR sd = nullptr;
                if (GetNamedSecurityInfoW(targetPath.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                          nullptr, nullptr, &oldDacl, nullptr, &sd) == ERROR_SUCCESS) {
                    EXPLICIT_ACCESSW ea = {};
                    ea.grfAccessPermissions = FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE;
                    ea.grfAccessMode = GRANT_ACCESS;
                    ea.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
                    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
                    ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
                    ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(appPkgSid);
                    PACL legacyDacl = nullptr;
                    if (SetEntriesInAclW(1, &ea, oldDacl, &legacyDacl) == ERROR_SUCCESS) {
                        SetNamedSecurityInfoW(const_cast<LPWSTR>(targetPath.c_str()), SE_FILE_OBJECT,
                                              DACL_SECURITY_INFORMATION, nullptr, nullptr, legacyDacl, nullptr);
                        LocalFree(legacyDacl);
                    }
                    LocalFree(sd);
                }
            };
            stampLegacyBroadModify(aclUserDir.wstring());
            stampLegacyBroadModify(existingCin.wstring());

            Expect(KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(aclUserDir.wstring()),
                   "ConfigureUserDirectoryAppContainerAccess applies narrowed AppContainer ACL");

            struct SidAclSummary {
                DWORD effectiveAllowMask = 0;
                DWORD allAllowMask = 0;
                bool hasRootFileOnlyModifyAce = false;
            };
            auto inspectSidOnPath = [&](const std::filesystem::path& p) -> SidAclSummary {
                SidAclSummary sum;
                PACL dacl = nullptr;
                PSECURITY_DESCRIPTOR sd = nullptr;
                if (GetNamedSecurityInfoW(p.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                          nullptr, nullptr, &dacl, nullptr, &sd) == ERROR_SUCCESS) {
                    if (dacl) {
                        ACL_SIZE_INFORMATION info = {};
                        if (GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation)) {
                            for (DWORD i = 0; i < info.AceCount; ++i) {
                                void* pAce = nullptr;
                                if (!GetAce(dacl, i, &pAce) || !pAce) {
                                    continue;
                                }
                                auto* hdr = reinterpret_cast<ACE_HEADER*>(pAce);
                                if (hdr->AceType == ACCESS_ALLOWED_ACE_TYPE) {
                                    auto* allow = reinterpret_cast<ACCESS_ALLOWED_ACE*>(pAce);
                                    PSID sid = reinterpret_cast<PSID>(&allow->SidStart);
                                    if (IsValidSid(sid) && EqualSid(sid, appPkgSid)) {
                                        sum.allAllowMask |= allow->Mask;
                                        if ((hdr->AceFlags & INHERIT_ONLY_ACE) == 0) {
                                            sum.effectiveAllowMask |= allow->Mask;
                                        }
                                        const BYTE fileOnlyFlags =
                                            OBJECT_INHERIT_ACE | NO_PROPAGATE_INHERIT_ACE | INHERIT_ONLY_ACE;
                                        if ((hdr->AceFlags & fileOnlyFlags) == fileOnlyFlags &&
                                            (hdr->AceFlags & CONTAINER_INHERIT_ACE) == 0 &&
                                            (allow->Mask & (FILE_WRITE_DATA | DELETE)) == (FILE_WRITE_DATA | DELETE)) {
                                            sum.hasRootFileOnlyModifyAce = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    LocalFree(sd);
                }
                return sum;
            };

            constexpr DWORD kWriteOrCreateBits =
                FILE_WRITE_DATA | FILE_ADD_FILE | FILE_APPEND_DATA | FILE_ADD_SUBDIRECTORY |
                FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | DELETE | FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER;

            SidAclSummary rootSum = inspectSidOnPath(aclUserDir);
            SidAclSummary rootFileSum = inspectSidOnPath(rootPlist);
            SidAclSummary dtSum = inspectSidOnPath(aclUserDir / "DataTables");
            SidAclSummary genSum = inspectSidOnPath(aclUserDir / "DataTables" / "Generic");
            SidAclSummary cinFileSum = inspectSidOnPath(existingCin);
            SidAclSummary mandarinSum = inspectSidOnPath(aclUserDir / "OVIMMandarinPackage");

            Expect((rootSum.effectiveAllowMask & (FILE_ADD_FILE | FILE_DELETE_CHILD)) == (FILE_ADD_FILE | FILE_DELETE_CHILD) &&
                   (rootSum.effectiveAllowMask & FILE_ADD_SUBDIRECTORY) == 0 &&
                   rootSum.hasRootFileOnlyModifyAce,
                   "C1: userDir root grants non-inheriting FILE_ADD_FILE|FILE_DELETE_CHILD + (OI)(NP)(IO) file Modify without FILE_ADD_SUBDIRECTORY");
            Expect((rootFileSum.effectiveAllowMask & (FILE_WRITE_DATA | DELETE)) == (FILE_WRITE_DATA | DELETE),
                   "C1: root-level plist file inherits Modify access for atomic AppContainer save");
            Expect((dtSum.allAllowMask & kWriteOrCreateBits) == 0 &&
                   (dtSum.effectiveAllowMask & (FILE_READ_DATA | FILE_EXECUTE)) == (FILE_READ_DATA | FILE_EXECUTE),
                   "C1: DataTables denies all S-1-15-2-1 write/create/delete bits while allowing read/traverse");
            Expect((genSum.allAllowMask & kWriteOrCreateBits) == 0 &&
                   (genSum.effectiveAllowMask & (FILE_READ_DATA | FILE_EXECUTE)) == (FILE_READ_DATA | FILE_EXECUTE),
                   "C1: DataTables\\Generic denies all S-1-15-2-1 write/create/delete bits");
            Expect((cinFileSum.allAllowMask & kWriteOrCreateBits) == 0 &&
                   (cinFileSum.effectiveAllowMask & FILE_READ_DATA) == FILE_READ_DATA,
                   "C1: existing DataTables\\Generic\\existing.cin has legacy S-1-15-2-1 write grant stripped");
            Expect((mandarinSum.effectiveAllowMask & (FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE)) ==
                   (FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE),
                   "C1: OVIMMandarinPackage grants S-1-15-2-1 Modify access for SmartMandarinUserData.db");

            LocalFree(appPkgSid);
        }
    }

    // 12. (C4) PhraseBridge error count, 1-syllable-per-codepoint validation, atomic replace rollback, and key-based delete
    {
        std::filesystem::path c4Dir = tempUser / "PhraseBridgeC4";
        std::filesystem::create_directories(c4Dir, ec);
        std::wstring freshDb = (c4Dir / "PhraseC4.db").wstring();
        std::filesystem::path badDbPath = c4Dir / "NotASqliteDb.db";
        {
            std::ofstream badOfs(badDbPath, std::ios::binary);
            badOfs << "NOT A VALID SQLITE DATABASE HEADER!!";
        }

        Expect(KeyKeyPhrase_GetCount(nullptr) == -1 && KeyKeyPhrase_GetCount(L"") == -1,
               "C4d: KeyKeyPhrase_GetCount returns -1 on null/empty path");
        Expect(KeyKeyPhrase_GetCount(c4Dir.wstring().c_str()) == -1,
               "C4d: KeyKeyPhrase_GetCount returns -1 when path is a directory");
        Expect(KeyKeyPhrase_GetCount(badDbPath.wstring().c_str()) == -1,
               "C4d/C4e: KeyKeyPhrase_GetCount returns -1 on corrupt database where schema init fails");
        Expect(KeyKeyPhrase_GetCount(freshDb.c_str()) == 0,
               "C4d: KeyKeyPhrase_GetCount returns 0 on empty initialized database");

        // C4f: 1-syllable-per-codepoint validation
        Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7") == 0,
               "C4f: Rejects 2-char phrase 你好 with 1-syllable reading ㄋㄧˇ");
        Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,invalid") == 0,
               "C4f: Rejects invalid Bopomofo token in comma-separated reading");
        Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7 \u310F\u3120\u02C7") == 1,
               "C4f: Accepts 2-char phrase 你好 with 2-syllable reading ㄋㄧˇ ㄏㄠˇ");
        Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 1 &&
               KeyKeyPhrase_GetCount(freshDb.c_str()) == 1,
               "C4b: Atomic AddOrUpdate replaces matching (qstring, current) without duplicate rows");

        // C4b: Verify failed INSERT rolls back DELETE so existing phrase is preserved
        {
            OVSQLiteConnection* rawDb = OVSQLiteConnection::Open(KeyKeyEngineRuntime::WideToUtf8(freshDb));
            Expect(rawDb != nullptr, "Opened raw PhraseC4.db for atomic rollback trigger test");
            if (rawDb) {
                Expect(rawDb->execute("CREATE TRIGGER fail_insert BEFORE INSERT ON user_unigrams "
                                      "BEGIN SELECT RAISE(ABORT, 'simulated insert failure'); END;") == SQLITE_OK,
                       "Installed simulated INSERT failure trigger");
                Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0,
                       "C4b: AddOrUpdate returns 0 when INSERT fails inside transaction");
                Expect(rawDb->execute("DROP TRIGGER fail_insert;") == SQLITE_OK, "Removed simulated trigger");
                delete rawDb;
            }
            Expect(KeyKeyPhrase_GetCount(freshDb.c_str()) == 1,
                   "C4b: Pre-existing phrase 你好 preserved via ROLLBACK after failed AddOrUpdate");
        }

        // C4a: KeyKeyPhrase_DeletePhrase deletes exact (phrase, reading) after preceding deletion shifts offsets
        Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u53F0\u7063", L"\u310A\u311E\u02CA,\u3128\u3122") == 1 &&
               KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u8F38\u5165", L"\u3115\u3128,\u3116\u3128\u02CB") == 1 &&
               KeyKeyPhrase_GetCount(freshDb.c_str()) == 3,
               "Seeded 3 phrases (你好, 台灣, 輸入) for key-based delete test");
        Expect(KeyKeyPhrase_DeleteRow(freshDb.c_str(), 0) == 1, "Deleted row 0 (你好), shifting offsets of 台灣 and 輸入");
        Expect(KeyKeyPhrase_DeletePhrase(freshDb.c_str(), L"\u8F38\u5165", L"\u3115\u3128,\u3116\u3128\u02CB") == 1,
               "C4a: KeyKeyPhrase_DeletePhrase deletes targeted 輸入 despite shifted row offsets");
        Expect(KeyKeyPhrase_DeletePhrase(freshDb.c_str(), L"\u8F38\u5165", L"\u3115\u3128,\u3116\u3128\u02CB") == 0,
               "C4a: KeyKeyPhrase_DeletePhrase returns 0 when target phrase is already absent");
        wchar_t remPhrase[64] = {}, remReading[128] = {};
        Expect(KeyKeyPhrase_GetCount(freshDb.c_str()) == 1 &&
               KeyKeyPhrase_GetRow(freshDb.c_str(), 0, remPhrase, 64, remReading, 128) == 1 &&
               std::wstring(remPhrase) == L"\u53F0\u7063",
               "C4a: Sibling phrase 台灣 remains untouched after key-based deletion");
    }

    // 13. (C5 & C4c) BPMFUserPhraseHelper::Import rolls back corrupt/keyed <database> cache preserving local cache;
    //     Export fails honestly on unwritable destination
    {
        std::filesystem::path c5Dir = tempUser / "PhraseHelperC5";
        std::filesystem::create_directories(c5Dir, ec);
        OVSQLiteConnection* db = OVSQLiteConnection::Open(KeyKeyEngineRuntime::WideToUtf8((c5Dir / "SmartMandarinUserData.db").wstring()));
        Expect(db != nullptr, "Opened C5 test database");
        if (db) {
            db->createTable("user_unigrams", "qstring, current, probability, backoff");
            db->createTable("user_bigram_cache", "qstring, previous, current, probability");
            db->createTable("user_candidate_override_cache", "qstring, current");
            Expect(db->execute("INSERT INTO user_bigram_cache VALUES('q_keep', 'prev_keep', 'curr_keep', -0.25)") == SQLITE_OK,
                   "Seeded pre-existing user_bigram_cache row");

            auto verifyBigramPreserved = [&]() -> bool {
                OVSQLiteStatement* st = db->prepare("SELECT current FROM user_bigram_cache WHERE qstring = 'q_keep'");
                if (!st) return false;
                bool ok = (st->step() == SQLITE_ROW && st->textOfColumn(0) && std::string(st->textOfColumn(0)) == "curr_keep");
                delete st;
                return ok;
            };

            // Case A: Encrypted/non-SQLite <database> payload must fail and preserve local cache
            std::filesystem::path keyedBackup = c5Dir / "keyed_cache_backup.txt";
            {
                std::ofstream ofs(keyedBackup, std::ios::binary);
                ofs << "MJSR version 1.0.0\n"
                    << "\xE4\xBD\xA0\xE5\xA5\xBD\t\xE3\x84\x8B\xE3\x84\xA7\xCB\x87,\xE3\x84\x8F\xE3\x84\xA0\xCB\x87\t-0.001\t0\n"
                    << "<database>\n"
                    << "deadbeefcafebabe0123456789abcdef00112233445566778899aabbccddeeff\n"
                    << "</database>\n";
            }
            Expect(!BPMFUserPhraseHelper::Import(db, KeyKeyEngineRuntime::WideToUtf8(keyedBackup.wstring())),
                   "C5: Import returns false on encrypted/corrupt <database> payload");
            Expect(verifyBigramPreserved(),
                   "C5: Pre-existing user_bigram_cache row preserved after encrypted/corrupt <database> import failure");

            // Case B: Valid SQLite header in <database> but missing user_bigram_cache table must rollback and preserve cache
            std::filesystem::path missingTableDbPath = c5Dir / "missing_cache_table.db";
            {
                OVSQLiteConnection* badExportDb = OVSQLiteConnection::Open(KeyKeyEngineRuntime::WideToUtf8(missingTableDbPath.wstring()));
                if (badExportDb) {
                    badExportDb->execute("CREATE TABLE unrelated_table (id INTEGER)");
                    delete badExportDb;
                }
            }
            std::ifstream binIn(missingTableDbPath, std::ios::binary);
            std::ostringstream hexStream;
            char byteCh = 0;
            while (binIn.get(byteCh)) {
                hexStream << std::hex << std::setw(2) << std::setfill('0')
                          << static_cast<unsigned int>(static_cast<unsigned char>(byteCh));
            }
            binIn.close();

            std::filesystem::path schemaMismatchBackup = c5Dir / "schema_mismatch_backup.txt";
            {
                std::ofstream ofs(schemaMismatchBackup, std::ios::binary);
                ofs << "MJSR version 1.0.0\n"
                    << "<database>\n"
                    << hexStream.str() << "\n"
                    << "</database>\n";
            }
            Expect(!BPMFUserPhraseHelper::Import(db, KeyKeyEngineRuntime::WideToUtf8(schemaMismatchBackup.wstring())),
                   "C5: Import returns false when attached <database> lacks user_bigram_cache table");
            Expect(verifyBigramPreserved(),
                   "C5: Pre-existing user_bigram_cache row rolled back and preserved on <database> schema mismatch");

            // Case C: Text-only backup without <database> block still imports phrases while preserving cache
            std::filesystem::path textOnlyBackup = c5Dir / "text_only_backup.txt";
            {
                std::ofstream ofs(textOnlyBackup, std::ios::binary);
                ofs << "MJSR version 1.0.0\n"
                    << "\xE4\xBD\xA0\xE5\xA5\xBD\t\xE3\x84\x8B\xE3\x84\xA7\xCB\x87,\xE3\x84\x8F\xE3\x84\xA0\xCB\x87\t-0.001\t0\n";
            }
            Expect(BPMFUserPhraseHelper::Import(db, KeyKeyEngineRuntime::WideToUtf8(textOnlyBackup.wstring())) &&
                   verifyBigramPreserved(),
                   "C5: Text-only phrase backup (no <database> section) succeeds and preserves local cache");

            // Case D: Export to a directory path (unwritable as file) returns false
            Expect(!BPMFUserPhraseHelper::Export(db, KeyKeyEngineRuntime::WideToUtf8(c5Dir.wstring())),
                   "C4c: Export returns false when destination cannot be written");

            delete db;
        }
    }

    // 14. (C6) Installing a new .cin table AFTER KeyKeyEngineRuntime construction is discovered on reload
    {
        std::filesystem::path liveCinUserDir = tempUser / "LiveCinReloadUser";
        std::filesystem::create_directories(liveCinUserDir, ec);
        KeyKeyEngineRuntime liveRt(dataDir, liveCinUserDir.wstring(), "zh_TW", false);
        Expect(liveRt.isInitialized(), "C6: Live .cin runtime initialized prior to .cin installation");

        auto hasLiveCin = [&]() -> bool {
            for (const auto& im : liveRt.availableInputMethods()) {
                if (im.identifier == "Generic-liveadded-cin") {
                    return true;
                }
            }
            return false;
        };
        Expect(!hasLiveCin(), "C6: Generic-liveadded-cin absent before .cin file is installed");

        auto existingSession = liveRt.createSession();
        existingSession->activate();

        std::filesystem::path genericDir = liveCinUserDir / "DataTables" / "Generic";
        std::filesystem::create_directories(genericDir, ec);
        {
            std::ofstream ofs(genericDir / "liveadded.cin", std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename LiveAdded\n"
                << "%cname \xE5\x8D\xB3\xE6\x99\x82\xE5\xAD\x97\xE8\xA1\xA8\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "z \xE5\x8D\xB3\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "z \xE5\x8D\xB3\xE6\x99\x82\xE7\x94\x9F\xE6\x95\x88\n"
                << "%chardef end\n";
        }

        liveRt.checkAndReloadConfigIfNeeded(true);
        Expect(hasLiveCin(), "C6: Generic-liveadded-cin discovered by running runtime after checkAndReloadConfigIfNeeded");
        Expect(liveRt.setPrimaryInputMethod("Generic-liveadded-cin"),
               "C6: Running runtime selects newly installed Generic-liveadded-cin and persists plist");

        existingSession->handleOVKey('z', 0);
        KeyKeyStepResult liveCommit = existingSession->handleOVKey(OVKeyCode::Space, 0);
        Expect(liveCommit.committedText == L"\u5373\u6642\u751F\u6548",
               "C6: Pre-existing session types with newly installed Generic-liveadded-cin without restart");
        existingSession->deactivate();
    }

    // 15. (C7 & mid-composition snapshot) PVPropertyList::write() retry/dirty state + mid-composition mode toggles
    {
        std::filesystem::path c7Dir = tempUser / "PlistRetryC7";
        std::filesystem::create_directories(c7Dir, ec);
        std::filesystem::path testPlistPath = c7Dir / "retry.plist";
        std::string testPlistUtf8 = KeyKeyEngineRuntime::WideToUtf8(testPlistPath.wstring());

        PVPropertyList plist(testPlistUtf8, false);
        plist.rootDictionary()->setKeyValue("Stage", "Initial");
        Expect(plist.write(), "C7: Initial PVPropertyList::write() succeeds");

        // Transient 30ms exclusive lock: WritePlist should retry and succeed
        HANDLE hShortLock = CreateFileW(testPlistPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Expect(hShortLock != INVALID_HANDLE_VALUE, "Acquired short exclusive reader lock on plist");
        std::thread releaseThread([hShortLock]() {
            Sleep(30);
            if (hShortLock != INVALID_HANDLE_VALUE) {
                CloseHandle(hShortLock);
            }
        });
        plist.rootDictionary()->setKeyValue("Stage", "AfterTransientLock");
        bool transientWriteOk = plist.write();
        releaseThread.join();
        Expect(transientWriteOk, "C7: PVPropertyList::write() succeeds across transient sharing violation");

        // Persistent exclusive lock (>100ms retry budget): write() must return false and remain dirty for retry
        HANDLE hLongLock = CreateFileW(testPlistPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Expect(hLongLock != INVALID_HANDLE_VALUE, "Acquired persistent exclusive lock on plist");
        plist.rootDictionary()->setKeyValue("Stage", "AfterPersistentLock");
        Expect(!plist.write(), "C7: PVPropertyList::write() returns false when target stays locked past retry window");
        if (hLongLock != INVALID_HANDLE_VALUE) {
            CloseHandle(hLongLock);
        }
        Expect(plist.write(), "C7: Failed PVPropertyList::write() kept mirror dirty so subsequent write() succeeds");

        PVPropertyList verifyPlist(testPlistUtf8, true);
        PVPlistValue* stageVal = verifyPlist.rootDictionary()->valueForKey("Stage");
        Expect(stageVal && stageVal->stringValue() == "AfterPersistentLock",
               "C7: Retried PVPropertyList::write() persisted updated dictionary value");

        // Mid-composition mode toggles and Ctrl+Alt+, must preserve composingText snapshot
        Expect(runtime.setPrimaryInputMethod("SmartMandarin"), "Select SmartMandarin for mid-composition snapshot check");
        auto s = runtime.createSession();
        s->activate();
        std::wstring committed;
        KeyKeyStepResult compRes;
        TypeKeys(*s, "su3cl3", committed, compRes);
        Expect(compRes.composingText == L"\u4F60\u597D", "Active composition 你好 established");

        KeyKeyStepResult fwMid = s->toggleFullWidthModeWithToast();
        Expect(fwMid.composingText == L"\u4F60\u597D", "toggleFullWidthModeWithToast preserves composingText mid-composition");
        s->toggleFullWidthModeWithToast();

        KeyKeyStepResult scMid = s->toggleSimplifiedChineseWithToast();
        Expect(scMid.composingText == L"\u4F60\u597D", "toggleSimplifiedChineseWithToast preserves composingText mid-composition");
        s->toggleSimplifiedChineseWithToast();

        BYTE ctrlAltKeys[256] = {};
        ctrlAltKeys[VK_CONTROL] = 0x80;
        ctrlAltKeys[VK_MENU] = 0x80;
        KeyKeyStepResult symMid = s->handleVirtualKey(VK_OEM_COMMA, 0, ctrlAltKeys, false, false);
        Expect(symMid.openSymbolWindow && symMid.composingText == L"\u4F60\u597D",
               "Ctrl+Alt+, (openSymbolWindow) preserves composingText mid-composition");
        s->clearComposition();
        s->deactivate();
    }

    std::filesystem::remove_all(tempUser, ec);

    if (g_failures > 0) {
        std::cerr << "KeyKeyCoreTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyCoreTests PASSED." << std::endl;
    return 0;
}
