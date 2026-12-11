//
// KeyKeyCoreTests.cpp
// Automated end-to-end verification of KeyKeyCore, KeyKey.db, Mandarin/Cangjie/Simplex,
// HanConvert, Full-Width, Shifted ASCII punctuation contract, and PhraseBridge persistence.
//

#include "../WindowsModern/Core/KeyKeyEngine.h"
#include "../WindowsModern/Core/PhraseBridge.h"

#include <OpenVanilla.h>
#include <Mandarin.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace KeyKeyWin;
using namespace OpenVanilla;
using namespace Formosa::Mandarin;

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
        Expect(rAfter.candidateVisible || rAfter.composingText == L"\u65E5",
               "Same-second module plist hot-reload applies ComposeWhileTyping=true to OVIMGeneric without restart");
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

    std::filesystem::remove_all(tempUser, ec);

    if (g_failures > 0) {
        std::cerr << "KeyKeyCoreTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyCoreTests PASSED." << std::endl;
    return 0;
}
