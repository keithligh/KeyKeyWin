//
// KeyKeyCoreTests.cpp
// Automated end-to-end verification of the 2026 pure-Rust KeyKeyCore engine,
// zero-copy KeyKeyLexicon.klm mmap, Windows 11 inbox winsqlite3.dll WAL persistence,
// all 5 Bopomofo layouts, OpenCC tw2s, Cangjie/Simplex/custom .cin, and DEF-002 epoch coherency.
//

#include "../WindowsModern/Core/KeyKeyEngine.h"
#include "../WindowsModern/Core/PhraseBridge.h"

#include <winsqlite/winsqlite3.h>
#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace KeyKeyWin;

namespace {

#define KEYKEY_STRINGIFY_IMPL(x) #x
#define KEYKEY_STRINGIFY(x) KEYKEY_STRINGIFY_IMPL(x)
#ifdef KEYKEY_TSF_DLL_NAME_TOKEN
constexpr const char* kKeyKeyTsfDllName = KEYKEY_STRINGIFY(KEYKEY_TSF_DLL_NAME_TOKEN);
#elif defined(_M_ARM64) || defined(__aarch64__)
constexpr const char* kKeyKeyTsfDllName = "KeyKeyTSF_arm64.dll";
#elif defined(_WIN64)
constexpr const char* kKeyKeyTsfDllName = "KeyKeyTSF64.dll";
#else
constexpr const char* kKeyKeyTsfDllName = "KeyKeyTSF32.dll";
#endif
#undef KEYKEY_STRINGIFY
#undef KEYKEY_STRINGIFY_IMPL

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

bool ExecSqlite(sqlite3* db, const char* sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (err) {
        sqlite3_free(err);
    }
    return rc == SQLITE_OK;
}

// 36. Scheme-Native, Graph-Disqualified Cantonese Phonological Initial Abbreviations (`@CI:`):
//     all 5 schemes + 2-letter digraphs, Jyutping-last isolation, hard single-syllable disqualification,
//     trailing-prefix priority, canonical `@C:` dynamic frequency promotion (zero `@CA:` DB rows),
//     live custom user phrase indexing, inline `Delete` exclusion, and `EnablePhonologicalAbbreviations=false`.
void RunSection36CantoneseInitialAbbrevTests(const std::wstring& dataDir, const std::filesystem::path& tempUser) {
    std::error_code ec;
    std::filesystem::path ciUser = tempUser / "CantoSchemeNativeInitialAbbrevV1016";
    std::filesystem::create_directories(ciUser, ec);

    KeyKeyEngineRuntime rt36(dataDir, ciUser.wstring(), "zh_HK", false);
    Expect(rt36.isInitialized(), "Section 36: Initialize clean zh_HK runtime for @CI: suite");
    Expect(rt36.setPrimaryInputMethod("SmartCantonese"), "Section 36: Select SmartCantonese");
    auto s36 = rt36.createSession();
    s36->activate();

    auto setSchemeAndAbbrev = [&](const std::string& scheme, bool enableAbbrev = true, bool fuzzy = false) {
        {
            std::ofstream ofs(ciUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>RomanizationScheme</key><string>" << scheme << "</string>\n"
                << "  <key>FuzzyLazySounds</key><string>" << (fuzzy ? "true" : "false") << "</string>\n"
                << "  <key>EnablePhonologicalAbbreviations</key><string>" << (enableAbbrev ? "true" : "false") << "</string>\n"
                << "</dict></plist>\n";
        }
        rt36.checkAndReloadConfigIfNeeded(true);
    };
    auto typeSeq = [&](const std::string& keys) -> KeyKeyStepResult {
        s36->clearComposition();
        KeyKeyStepResult last;
        for (char ch : keys) {
            last = s36->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
        }
        return last;
    };
    auto hasCand = [](const std::vector<std::wstring>& list, const std::wstring& target, size_t limit = 10) -> bool {
        const size_t n = (std::min)(list.size(), limit);
        for (size_t i = 0; i < n; ++i) {
            if (list[i] == target) return true;
        }
        return false;
    };
    auto countCp = [](const std::wstring& s) -> size_t {
        size_t cnt = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            ++cnt;
            if (s[i] >= 0xD800 && s[i] <= 0xDBFF && i + 1 < s.size() &&
                s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
                ++i;
            }
        }
        return cnt;
    };

    // 36a. Fresh default ON (`mgs`/`gdw`/`jhy`/`dunglc`) + all 5 schemes with 2-letter digraphs
    Expect(typeSeq("mgs").composingText == L"\u5514\u8A72\u6652", "Section 36a: Fresh default decodes `mgs` -> 唔該晒");
    Expect(typeSeq("gdw").composingText == L"\u5EE3\u6771\u8A71", "Section 36a: Fresh default decodes `gdw` -> 廣東話");
    Expect(typeSeq("jhy").composingText == L"\u5F35\u5B78\u53CB", "Section 36a: Fresh default decodes `jhy` -> 張學友");
    Expect(typeSeq("dunglc").composingText == L"\u51CD\u6AB8\u8336", "Section 36a: Fresh default decodes mixed `dunglc` -> 凍檸茶");

    setSchemeAndAbbrev("NewYale", true, false);
    auto expectTopOrPage1 = [&](const std::string& label, const std::string& keys, const std::wstring& want, bool requireTop1) {
        KeyKeyStepResult r = typeSeq(keys);
        if (requireTop1) {
            Expect(r.composingText == want && !r.candidates.empty() && r.candidates[0] == want,
                   "Section 36a: " + label + " `" + keys + "` decodes expected phrase at #1");
        } else {
            Expect(r.composingText == want || hasCand(r.candidates, want, 10),
                   "Section 36a: " + label + " `" + keys + "` surfaces expected phrase on Page 1");
        }
    };
    expectTopOrPage1("NewYale(opt-in)", "mgs", L"\u5514\u8A72\u6652", true);
    expectTopOrPage1("NewYale(opt-in)", "jhy", L"\u5F35\u5B78\u53CB", true);
    expectTopOrPage1("NewYale(opt-in)", "gdw", L"\u5EE3\u6771\u8A71", true);
    expectTopOrPage1("NewYale(opt-in)", "gwdw", L"\u5EE3\u6771\u8A71", true);
    expectTopOrPage1("NewYale(opt-in)", "chsb", L"\u53C9\u71D2\u5305", false);

    setSchemeAndAbbrev("Yale", true, false);
    expectTopOrPage1("Yale", "jhy", L"\u5F35\u5B78\u53CB", true);
    expectTopOrPage1("Yale", "chsb", L"\u53C9\u71D2\u5305", false);
    expectTopOrPage1("Yale", "gwdw", L"\u5EE3\u6771\u8A71", true);

    setSchemeAndAbbrev("SidneyLau", true, false);
    expectTopOrPage1("SidneyLau", "chsb", L"\u53C9\u71D2\u5305", false);
    expectTopOrPage1("SidneyLau", "tssb", L"\u53C9\u71D2\u5305", false);
    expectTopOrPage1("SidneyLau", "tstst", L"\u8336\u9910\u5EF3", false);

    setSchemeAndAbbrev("EduHK", true, false);
    expectTopOrPage1("EduHK", "dzhj", L"\u5F35\u5B78\u53CB", true);
    expectTopOrPage1("EduHK", "tssb", L"\u53C9\u71D2\u5305", false);
    expectTopOrPage1("EduHK", "tstst", L"\u8336\u9910\u5EF3", false);

    setSchemeAndAbbrev("Jyutping", true, false);
    expectTopOrPage1("Jyutping", "zhj", L"\u5F35\u5B78\u53CB", true);
    expectTopOrPage1("Jyutping", "csb", L"\u53C9\u71D2\u5305", false);

    // 36b. Hard single-syllable disqualification + apostrophe escape + trailing-prefix priority
    setSchemeAndAbbrev("NewYale", true, false);
    {
        KeyKeyStepResult rFuk = typeSeq("fuk");
        Expect(countCp(rFuk.composingText) == 1 &&
               rFuk.composingText != L"\u8FD4\u5C4B\u4F01" &&
               !hasCand(rFuk.allCandidates, L"\u8FD4\u5C4B\u4F01", rFuk.allCandidates.size()),
               "Section 36b: Unseparated single syllable `fuk` stays 1-char and disqualifies 返屋企");
        KeyKeyStepResult rFukApos = typeSeq("f'u'k");
        Expect(rFukApos.composingText == L"\u8FD4\u5C4B\u4F01" || hasCand(rFukApos.candidates, L"\u8FD4\u5C4B\u4F01", 10),
               "Section 36b: Explicit apostrophe `f'u'k` unlocks 返屋企");

        KeyKeyStepResult rMoh = typeSeq("moh");
        Expect(countCp(rMoh.composingText) == 1 &&
               hasCand(rMoh.candidates, L"\u78E8", 10) &&
               hasCand(rMoh.candidates, L"\u9B54", 10) &&
               hasCand(rMoh.candidates, L"\u6469", 10) &&
               hasCand(rMoh.candidates, L"\u9EBC", 10),
               "Section 36b: Single syllable `moh` keeps 磨/魔/摩/麼 on Page 1 with zero @CI: interference");

        KeyKeyStepResult rSikf = typeSeq("sikf");
        Expect(rSikf.composingText == L"\u98DF\u98EF" || hasCand(rSikf.candidates, L"\u98DF\u98EF", 5),
               "Section 36b: Trailing partial-syllable `sikf` prioritizes 食飯 over @CI:");
    }

    // 36c. Canonical `@C:` dynamic frequency promotion (`hg -> 行街`) with zero `@CA:` DB rows
    {
        KeyKeyStepResult rHg0 = typeSeq("hg");
        Expect(hasCand(rHg0.allCandidates, L"\u884C\u8857", rHg0.allCandidates.size()),
               "Section 36c: `hg` includes 行街 in @CI:hg candidate list");
        KeyKeyStepResult rFull = typeSeq("haanggaai");
        size_t idx = std::wstring::npos;
        for (size_t i = 0; i < rFull.candidates.size(); ++i) {
            if (rFull.candidates[i] == L"\u884C\u8857") { idx = i; break; }
        }
        Expect(idx != std::wstring::npos && idx < 10, "Section 36c: `haanggaai` lists 行街 on Page 1");
        if (idx != std::wstring::npos && idx < 10) {
            uint32_t dKey = static_cast<uint32_t>(idx == 9 ? '0' : ('1' + idx));
            KeyKeyStepResult cCommit = s36->handleOVKey(dKey, 0);
            Expect(cCommit.committedText == L"\u884C\u8857", "Section 36c: Selecting 行街 commits cleanly");
        }
        s36->deactivate();
        s36->activate();
        KeyKeyStepResult rHg1 = typeSeq("hg");
        Expect(rHg1.composingText == L"\u884C\u8857" && !rHg1.candidates.empty() && rHg1.candidates[0] == L"\u884C\u8857",
               "Section 36c: Canonical `@C:haang-gaai` user frequency promotes 行街 to #1 on `hg`");
    }

    // 36d. Live custom user-defined Cantonese phrase (`九龍灣` -> `glw`) & zero `@CA:` DB pollution
    std::wstring ciDb = (ciUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
    Expect(KeyKeyPhrase_AddOrUpdate(ciDb.c_str(), L"\u4E5D\u9F8D\u7063", L"\u7CB5:gau,lung,waan") == 1,
           "Section 36d: PhraseBridge adds custom Cantonese phrase 九龍灣 (粵:gau,lung,waan)");
    rt36.checkAndReloadConfigIfNeeded(true);
    {
        KeyKeyStepResult rGlw = typeSeq("glw");
        Expect(rGlw.composingText == L"\u4E5D\u9F8D\u7063" && !rGlw.candidates.empty() && rGlw.candidates[0] == L"\u4E5D\u9F8D\u7063",
               "Section 36d: Custom user phrase 九龍灣 surfaces automatically at #1 on `glw`");
    }
    auto countRetiredOrNonCanonicalRows = [](const std::wstring& dbPath) -> int {
        sqlite3* db = nullptr;
        if (sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(dbPath).c_str(), &db,
                            SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !db) {
            if (db) sqlite3_close(db);
            return -1;
        }
        const char* tables[] = {
            "user_unigrams",
            "user_bigram_cache",
            "user_candidate_override_cache",
            "user_phrase_exclusions",
            "user_candidate_freq",
        };
        int total = 0;
        for (const char* tbl : tables) {
            std::string sql = std::string("SELECT COUNT(*) FROM ") + tbl +
                " WHERE qstring LIKE '@CA:%' OR qstring LIKE '@CI:%' OR qstring LIKE '%\xE7\xB2\xB5\xE7\xB0\xA1:%'";
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
                if (stmt) sqlite3_finalize(stmt);
                sqlite3_close(db);
                return -1;
            }
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                total += sqlite3_column_int(stmt, 0);
            } else {
                sqlite3_finalize(stmt);
                sqlite3_close(db);
                return -1;
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return total;
    };

    {
        // Prove falsifiability: seed one physical `@CA:` row directly in SQLite (which
        // `KeyKeyPhrase_GetCount`/`GetRow` intentionally hides) and confirm the raw query catches it.
        sqlite3* rwDb = nullptr;
        Expect(sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(ciDb).c_str(), &rwDb,
                               SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK && rwDb != nullptr,
               "Section 36d: Open SmartMandarinUserData.db directly via winsqlite3");
        if (rwDb) {
            Expect(ExecSqlite(rwDb,
                              "INSERT INTO user_unigrams (qstring, current, probability, backoff) "
                              "VALUES ('@CA:retired_probe', '\xE6\xB8\xAC\xE8\xA9\xA6', -1.0, 0.0)"),
                   "Section 36d: Seed temporary physical @CA: probe row");
            sqlite3_close(rwDb);
            rwDb = nullptr;
        }
        Expect(countRetiredOrNonCanonicalRows(ciDb) == 1,
               "Section 36d: Raw SQLite detector catches seeded physical @CA: row hidden from PhraseBridge");
        if (sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(ciDb).c_str(), &rwDb,
                            SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK && rwDb != nullptr) {
            Expect(ExecSqlite(rwDb, "DELETE FROM user_unigrams WHERE qstring = '@CA:retired_probe'"),
                   "Section 36d: Remove temporary @CA: probe row");
            sqlite3_close(rwDb);
        }
        Expect(countRetiredOrNonCanonicalRows(ciDb) == 0,
               "Section 36d: Zero physical @CA: / @CI: / 粵簡: rows exist across all 5 user DB tables");
    }

    // 36e. Inline `Delete` exclusion on focused `@CI:` candidate binds to canonical `粵:m,goi,saai`
    {
        KeyKeyStepResult rMgs = typeSeq("mgs");
        Expect(rMgs.candidateVisible && !rMgs.candidates.empty() && rMgs.candidates[0] == L"\u5514\u8A72\u6652",
               "Section 36e: `mgs` highlights 唔該晒 at #1 before Delete");
        s36->handleOVKey(OVKeyCode::Down, 0);
        s36->handleOVKey(OVKeyCode::Up, 0);
        KeyKeyStepResult rDel = s36->handleOVKey(OVKeyCode::Delete, 0);
        Expect(rDel.handled && rDel.composingText != L"\u5514\u8A72\u6652",
               "Section 36e: Focused Delete excludes 唔該晒 from `mgs`");
        s36->clearComposition();
        s36->deactivate();
        wchar_t exP[64] = {}, exR[64] = {};
        Expect(KeyKeyPhrase_GetExclusionCount(ciDb.c_str()) == 1 &&
               KeyKeyPhrase_GetExclusionRow(ciDb.c_str(), 0, exP, 64, exR, 64) == 1 &&
               std::wstring(exP) == L"\u5514\u8A72\u6652" &&
               std::wstring(exR) == L"\u7CB5:m,goi,saai",
               "Section 36e: Exclusion stored under canonical 粵:m,goi,saai (not @CI: or @CA:)");
        Expect(countRetiredOrNonCanonicalRows(ciDb) == 0,
               "Section 36e: Exclusion & frequency writes leave zero physical @CA: / @CI: rows across all 5 user DB tables");
        Expect(KeyKeyPhrase_RemoveExclusion(ciDb.c_str(), exP, exR) == 1,
               "Section 36e: Removing canonical exclusion restores 唔該晒");
        s36->activate();
    }

    // 36g. Pinned digraph `@CI:` metadata (`gwdw'hg`) & `Tab` forced-break anchor bounds (`mgshg`)
    {
        setSchemeAndAbbrev("NewYale", true, false);
        KeyKeyStepResult rPinPre = typeSeq("gwdw'hg");
        Expect(rPinPre.composingText == L"\u5EE3\u6771\u8A71\u884C\u8857" ||
               rPinPre.composingText == L"\u5EE3\u6771\u8A71\u9999\u6E2F",
               "Section 36g: `gwdw'hg` decodes 廣東話 + hg phrase before pinning");
        size_t gdwIdx = std::wstring::npos;
        for (size_t i = 0; i < rPinPre.candidates.size(); ++i) {
            if (rPinPre.candidates[i] == L"\u5EE3\u6771\u8A71") { gdwIdx = i; break; }
        }
        Expect(gdwIdx != std::wstring::npos && gdwIdx < 10,
               "Section 36g: `gwdw'hg` lists 廣東話 on Page 1 for progressive pinning");
        if (gdwIdx != std::wstring::npos && gdwIdx < 10) {
            uint32_t dKey = static_cast<uint32_t>(gdwIdx == 9 ? '0' : ('1' + gdwIdx));
            KeyKeyStepResult cur = s36->handleOVKey(dKey, 0);
            Expect(cur.committedText.empty() && cur.composingText.rfind(L"\u5EE3\u6771\u8A71", 0) == 0,
                   "Section 36g: Pinning 廣東話 keeps trailing `hg` unpinned in composition");
            // Move cursor to slot 2 (right after `東` in `廣東話...`) and delete the middle slot (`d`).
            for (int guard = 0; guard < 10 && cur.cursorIndex > 2; ++guard) {
                cur = s36->handleOVKey(OVKeyCode::Left, 0);
            }
            Expect(cur.cursorIndex == 2, "Section 36g: Cursor positioned at slot 2 after 東");
            KeyKeyStepResult afterBs = s36->handleOVKey(OVKeyCode::Backspace, 0);
            Expect(afterBs.handled &&
                   afterBs.composingText.rfind(L"\u5EE3\u6771\u8A71", 0) != 0,
                   "Section 36g: Deleting pinned middle slot of `gwdw` removes `d` instead of `w` (no longer 廣東話)");
        }
        s36->clearComposition();

        // Forced `Tab` break at byte 3 inside `jhyhg` (`jhy | hg`, no 5-char collision or digraph):
        // both clauses surface `@CI:` candidates (including secondary alternatives).
        KeyKeyStepResult rRaw = typeSeq("jhyhg");
        Expect(rRaw.cursorIndex == 5, "Section 36g: Unbroken `jhyhg` has 5 raw single-byte slots");
        for (int guard = 0; guard < 10 && rRaw.cursorIndex > 3; ++guard) {
            rRaw = s36->handleOVKey(OVKeyCode::Left, 0);
        }
        Expect(rRaw.cursorIndex == 3, "Section 36g: Cursor positioned at byte/slot 3 of `jhyhg`");
        KeyKeyStepResult rBreak = s36->handleOVKey(OVKeyCode::Tab, 0);
        Expect(rBreak.handled &&
               (rBreak.composingText == L"\u5F35\u5B78\u53CB\u884C\u8857" ||
                rBreak.composingText == L"\u5F35\u5B78\u53CB\u9999\u6E2F"),
               "Section 36g: `Tab` break at slot 3 of `jhyhg` decodes 張學友 + hg phrase");
        // Cursor is at slot 3 (`hg` clause): must offer both 行街 and 香港 from `@CI:hg`.
        bool sawHangGaai = false;
        bool sawHeungGong = false;
        for (const auto& c : rBreak.allCandidates) {
            if (c == L"\u884C\u8857") { sawHangGaai = true; }
            if (c == L"\u9999\u6E2F") { sawHeungGong = true; }
        }
        Expect(sawHangGaai && sawHeungGong,
               "Section 36g: `Tab`-split `jhyhg` at cursor 3 offers 行街 and 香港 for right clause `hg`");
        for (int guard = 0; guard < 10 && rBreak.cursorIndex > 0; ++guard) {
            rBreak = s36->handleOVKey(OVKeyCode::Left, 0);
        }
        bool sawZhjPrimary = false;
        bool sawZhjSecondary = false;
        for (const auto& c : rBreak.allCandidates) {
            if (c == L"\u5F35\u5B78\u53CB") { sawZhjPrimary = true; }
            if (c == L"\u505A\u8D77\u5622") { sawZhjSecondary = true; }
        }
        Expect(sawZhjPrimary && sawZhjSecondary,
               "Section 36g: `Tab`-split `jhyhg` at cursor 0 offers 張學友 and 做起嘢 for left clause `jhy`");
        s36->clearComposition();
    }

    // 36f. `EnablePhonologicalAbbreviations=false` cleanly disables `mgs`, `gdw`, `jhy`
    setSchemeAndAbbrev("NewYale", false, false);
    Expect(typeSeq("mgs").composingText != L"\u5514\u8A72\u6652", "Section 36f: Disabled `mgs` does not decode 唔該晒");
    Expect(typeSeq("gdw").composingText != L"\u5EE3\u6771\u8A71", "Section 36f: Disabled `gdw` does not decode 廣東話");
    Expect(typeSeq("jhy").composingText != L"\u5F35\u5B78\u53CB", "Section 36f: Disabled `jhy` does not decode 張學友");

    // 36h. Issue #13: Everyday HK Cantonese colloquialisms (係咁, 睇吓, 冇辦法, 係囉, etc.)
    //      work via trailing partial-syllable completion (`haig` -> `係咁`) with @CI: OFF,
    //      and `hg` surfaces `係咁` when @CI: is ON.
    for (const std::string& scheme : {"Jyutping", "NewYale"}) {
        setSchemeAndAbbrev(scheme, false, false);
        KeyKeyStepResult rHaig = typeSeq("haig");
        Expect(rHaig.composingText == L"\u4FC2\u5481" && hasCand(rHaig.candidates, L"\u4FC2\u5481", rHaig.candidates.size()),
               "Section 36h (" + scheme + "): `haig` surfaces 係咁 at #1 on Page 1 with @CI: OFF");
        KeyKeyStepResult rHaigam = typeSeq("haigam");
        Expect(rHaigam.composingText == L"\u4FC2\u5481",
               "Section 36h (" + scheme + "): `haigam` decodes 係咁");
        KeyKeyStepResult rTaih = typeSeq("taih");
        Expect(hasCand(rTaih.candidates, L"\u7747\u5413", rTaih.candidates.size()),
               "Section 36h (" + scheme + "): `taih` surfaces 睇吓 on Page 1");
        KeyKeyStepResult rTaihaa = typeSeq("taihaa");
        Expect(hasCand(rTaihaa.candidates, L"\u7747\u5413", rTaihaa.candidates.size()),
               "Section 36h (" + scheme + "): `taihaa` surfaces 睇吓 on Page 1");
        KeyKeyStepResult rMbf = typeSeq("moubaanfaat");
        Expect(hasCand(rMbf.candidates, L"\u5187\u8FA6\u6CD5", rMbf.candidates.size()),
               "Section 36h (" + scheme + "): `moubaanfaat` surfaces 冇辦法 on Page 1");
        KeyKeyStepResult rHailo = typeSeq("hailo");
        Expect(hasCand(rHailo.candidates, L"\u4FC2\u56C9", rHailo.candidates.size()),
               "Section 36h (" + scheme + "): `hailo` surfaces 係囉 on Page 1");
    }
    setSchemeAndAbbrev("NewYale", true, false);
    {
        KeyKeyStepResult rHg = typeSeq("hg");
        Expect(hasCand(rHg.allCandidates, L"\u4FC2\u5481", rHg.allCandidates.size()),
               "Section 36h: `hg` includes 係咁 when @CI: is enabled");
    }

    s36->clearComposition();
    s36->deactivate();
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

    // 1. Verify Bopomofo Standard layout & shifted ASCII contract (docs/SYSTEM_KNOWLEDGE.md #1)
    {
        std::wstring composed = KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("Standard", "su3");
        Expect(composed == L"\u310B\u3127\u02C7", "Rust Standard layout composes su3 -> ㄋㄧˇ");

        char outComma = 0, outShiftComma = 0;
        Expect(KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(VK_OEM_COMMA, false, false, outComma) && outComma == ',',
               "Unshifted VK_OEM_COMMA -> ','");
        Expect(KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(VK_OEM_COMMA, true, false, outShiftComma) && outShiftComma == '<',
               "Shifted VK_OEM_COMMA -> '<' (shifted ASCII contract)");
    }

    // 2. Boot runtime against cooked KeyKeyLexicon.klm + KeyKey.db in isolated user directory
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

    // 7. Verify symbol/canned message categories loaded from cooked lexicon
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
        Expect(foundCustom, "Engine discovers user DataTables\\Generic\\customtest.cin as Generic-customtest-cin");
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
    {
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

        Sleep(1050);
        rtReload.checkAndReloadConfigIfNeeded(false);
        Expect(rtReload.appearanceSettings().horizontalCandidatePanel,
               "Same-second loader plist hot-reload updates OneDimensionalCandidatePanelStyle=horizontal");
        KeyKeyStepResult rAfter = s->handleOVKey('a', 0);
        Expect(rAfter.candidateVisible && !rAfter.candidates.empty(),
               "Same-second module plist hot-reload applies ComposeWhileTyping=true and auto-opens candidate panel");
        s->deactivate();
    }

    // 10. Verify read-only single-file KeyKey.db fallback (without .klm) under Program Files permissions
    {
        std::filesystem::path roDataDir = tempUser / "ReadOnlyData";
        std::filesystem::path roUserDir = tempUser / "ReadOnlyUser";
        std::filesystem::create_directories(roDataDir / "Databases", ec);
        std::filesystem::create_directories(roDataDir / "DataTables", ec);
        std::filesystem::create_directories(roUserDir, ec);
        std::filesystem::path srcDb = std::filesystem::path(dataDir) / "Databases" / "KeyKey.db";
        std::filesystem::path dstDb = roDataDir / "Databases" / "KeyKey.db";
        std::error_code copyEc;
        const bool dbCopied = std::filesystem::copy_file(
            srcDb, dstDb, std::filesystem::copy_options::overwrite_existing, copyEc);
        Expect(dbCopied && !copyEc,
               std::string("Section 10: Copied cooked KeyKey.db fixture for read-only fallback test") +
                   (copyEc ? (" (" + copyEc.message() + ")") : ""));
        const bool markedReadOnly = dbCopied && !copyEc &&
            (SetFileAttributesW(dstDb.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE);
        Expect(markedReadOnly, "Section 10: Marked copied KeyKey.db fixture FILE_ATTRIBUTE_READONLY");

        {
            KeyKeyEngineRuntime roRt(roDataDir.wstring(), roUserDir.wstring(), "zh_TW", false);
            Expect(roRt.isInitialized(),
                   std::string("Runtime initializes cleanly against FILE_ATTRIBUTE_READONLY KeyKey.db") +
                       (roRt.lastError().empty() ? "" : (" (" + roRt.lastError() + ")")));
            Expect(roRt.setPrimaryInputMethod("SmartMandarin"), "Select SmartMandarin on read-only KeyKey.db");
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

        if (dbCopied && !copyEc) {
            SetFileAttributesW(dstDb.c_str(), FILE_ATTRIBUTE_NORMAL);
        }
    }

    {
        Expect(std::string(PVLOADERPOLICY_LOADER_IDENTIFIER) == "com.keykeywin.KeyKey",
               "Loader identifier macro uses com.keykeywin.KeyKey");
        Expect(std::string(PVLOADERPOLICY_LOADER_NAME) == "KeyKey",
               "Loader name macro uses KeyKey");
        auto s = runtime.createSession();
        s->activate();
        KeyKeyStepResult toggleRes = s->toggleAlphanumericModeWithToast();
        Expect(toggleRes.statusToastTitle.empty() && toggleRes.statusToastBody.empty(),
               "ShouldUseNotifyWindow defaults to false (quiet mode switches out of the box)");
        s->deactivate();
    }

    // 11. (C1) Verify narrowed AppContainer (S-1-15-2-1) ACL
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
                                if (!GetAce(dacl, i, &pAce) || !pAce) continue;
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
            sqlite3* rawDb = nullptr;
            int openRc = sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(freshDb).c_str(), &rawDb,
                                         SQLITE_OPEN_READWRITE, nullptr);
            Expect(openRc == SQLITE_OK && rawDb != nullptr, "Opened raw PhraseC4.db via winsqlite3 for atomic rollback trigger test");
            if (rawDb) {
                Expect(ExecSqlite(rawDb,
                                  "CREATE TRIGGER fail_insert BEFORE INSERT ON user_unigrams "
                                  "BEGIN SELECT RAISE(ABORT, 'simulated insert failure'); END;"),
                       "Installed simulated INSERT failure trigger");
                Expect(KeyKeyPhrase_AddOrUpdate(freshDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0,
                       "C4b: AddOrUpdate returns 0 when INSERT fails inside transaction");
                Expect(ExecSqlite(rawDb, "DROP TRIGGER fail_insert;"), "Removed simulated trigger");
                sqlite3_close(rawDb);
            }
            Expect(KeyKeyPhrase_GetCount(freshDb.c_str()) == 1,
                   "C4b: Pre-existing phrase 你好 preserved via ROLLBACK after failed AddOrUpdate");
        }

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

    // 13. (C5 & C4c & A-08) Pure read-only GetCount + FILE_ATTRIBUTE_READONLY queries;
    //     Transactional ImportFile rollback on corrupt/keyed <database> cache; ExportFile error handling
    {
        std::filesystem::path c5Dir = tempUser / "PhraseHelperC5";
        std::filesystem::create_directories(c5Dir, ec);
        std::wstring c5DbPath = (c5Dir / "SmartMandarinUserData.db").wstring();
        Expect(KeyKeyPhrase_GetCount(c5DbPath.c_str()) == 0 && !std::filesystem::exists(c5DbPath),
               "A-08: KeyKeyPhrase_GetCount returns 0 on missing DB without creating a file on disk");
        // Initialize schema via write API before direct SQLite seeding
        Expect(KeyKeyPhrase_AddOrUpdate(c5DbPath.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 1 &&
               KeyKeyPhrase_DeletePhrase(c5DbPath.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 1 &&
               KeyKeyPhrase_GetCount(c5DbPath.c_str()) == 0,
               "Initialized C5 test database via write API");

        // A-08: Verify read-only PhraseBridge APIs (GetCount/GetRow/GetExclusionCount/GetExclusionRow/ExportFile)
        // succeed on a FILE_ATTRIBUTE_READONLY SQLite database without attempting DDL or writes.
        {
            std::wstring roDb = (c5Dir / "ReadOnlyPhrase.db").wstring();
            Expect(KeyKeyPhrase_AddOrUpdate(roDb.c_str(), L"\u9999\u6E2F", L"\u7CB5:hoeng,gong") == 1 &&
                   KeyKeyPhrase_AddExclusion(roDb.c_str(), L"\u6E2C\u8A66", L"\u3118\u311C\u02CB,\u3115\u02CB") == 1,
                   "A-08: Seeded ReadOnlyPhrase.db with 1 phrase + 1 exclusion");
            DWORD origAttr = GetFileAttributesW(roDb.c_str());
            Expect(origAttr != INVALID_FILE_ATTRIBUTES && SetFileAttributesW(roDb.c_str(), origAttr | FILE_ATTRIBUTE_READONLY) != 0,
                   "A-08: Marked ReadOnlyPhrase.db FILE_ATTRIBUTE_READONLY");
            wchar_t pBuf[64] = {}, rBuf[128] = {};
            std::wstring roExport = (c5Dir / "ro_export.txt").wstring();
            Expect(KeyKeyPhrase_GetCount(roDb.c_str()) == 1 &&
                   KeyKeyPhrase_GetRow(roDb.c_str(), 0, pBuf, 64, rBuf, 128) == 1 &&
                   std::wstring(pBuf) == L"\u9999\u6E2F" &&
                   KeyKeyPhrase_GetExclusionCount(roDb.c_str()) == 1 &&
                   KeyKeyPhrase_GetExclusionRow(roDb.c_str(), 0, pBuf, 64, rBuf, 128) == 1 &&
                   KeyKeyPhrase_ExportFile(roDb.c_str(), roExport.c_str()) == 1,
                   "A-08: All read-only PhraseBridge queries and ExportFile succeed on FILE_ATTRIBUTE_READONLY DB");
            SetFileAttributesW(roDb.c_str(), origAttr & ~FILE_ATTRIBUTE_READONLY);
        }

        sqlite3* db = nullptr;
        Expect(sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(c5DbPath).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK && db != nullptr,
               "Opened C5 test database");
        if (db) {
            Expect(ExecSqlite(db, "INSERT INTO user_bigram_cache VALUES('q_keep', 'prev_keep', 'curr_keep', -0.25)"),
                   "Seeded pre-existing user_bigram_cache row");

            auto verifyBigramPreserved = [&]() -> bool {
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(db, "SELECT current FROM user_bigram_cache WHERE qstring = 'q_keep'", -1, &st, nullptr) != SQLITE_OK) {
                    return false;
                }
                bool ok = (sqlite3_step(st) == SQLITE_ROW &&
                           sqlite3_column_text(st, 0) != nullptr &&
                           std::string(reinterpret_cast<const char*>(sqlite3_column_text(st, 0))) == "curr_keep");
                sqlite3_finalize(st);
                return ok;
            };

            std::filesystem::path keyedBackup = c5Dir / "keyed_cache_backup.txt";
            {
                std::ofstream ofs(keyedBackup, std::ios::binary);
                ofs << "MJSR version 1.0.0\n"
                    << "\xE4\xBD\xA0\xE5\xA5\xBD\t\xE3\x84\x8B\xE3\x84\xA7\xCB\x87,\xE3\x84\x8F\xE3\x84\xA0\xCB\x87\t-0.001\t0\n"
                    << "<database>\n"
                    << "deadbeefcafebabe0123456789abcdef00112233445566778899aabbccddeeff\n"
                    << "</database>\n";
            }
            Expect(KeyKeyPhrase_ImportFile(c5DbPath.c_str(), keyedBackup.wstring().c_str()) == 0,
                   "C5: Import returns 0 on encrypted/corrupt <database> payload");
            Expect(verifyBigramPreserved(),
                   "C5: Pre-existing user_bigram_cache row preserved after encrypted/corrupt <database> import failure");

            std::filesystem::path missingTableDbPath = c5Dir / "missing_cache_table.db";
            {
                sqlite3* badExportDb = nullptr;
                if (sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(missingTableDbPath.wstring()).c_str(),
                                    &badExportDb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK && badExportDb) {
                    ExecSqlite(badExportDb, "CREATE TABLE unrelated_table (id INTEGER)");
                    sqlite3_close(badExportDb);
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
            Expect(KeyKeyPhrase_ImportFile(c5DbPath.c_str(), schemaMismatchBackup.wstring().c_str()) == 0,
                   "C5: Import returns 0 when attached <database> lacks user_bigram_cache table");
            Expect(verifyBigramPreserved(),
                   "C5: Pre-existing user_bigram_cache row rolled back and preserved on <database> schema mismatch");

            std::filesystem::path textOnlyBackup = c5Dir / "text_only_backup.txt";
            {
                std::ofstream ofs(textOnlyBackup, std::ios::binary);
                ofs << "MJSR version 1.0.0\n"
                    << "\xE4\xBD\xA0\xE5\xA5\xBD\t\xE3\x84\x8B\xE3\x84\xA7\xCB\x87,\xE3\x84\x8F\xE3\x84\xA0\xCB\x87\t-0.001\t0\n";
            }
            Expect(KeyKeyPhrase_ImportFile(c5DbPath.c_str(), textOnlyBackup.wstring().c_str()) == 1 &&
                   verifyBigramPreserved(),
                   "C5: Text-only phrase backup (no <database> section) succeeds and preserves local cache");

            Expect(KeyKeyPhrase_ExportFile(c5DbPath.c_str(), c5Dir.wstring().c_str()) == 0,
                   "C4c: Export returns 0 when destination cannot be written");

            sqlite3_close(db);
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
                if (im.identifier == "Generic-liveadded-cin") return true;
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

    // 15. (C7 & mid-composition snapshot) Atomic Rust plist write retry/dirty state + mid-composition mode toggles
    {
        std::filesystem::path c7Dir = tempUser / "PlistRetryC7";
        std::filesystem::create_directories(c7Dir, ec);
        std::filesystem::path testPlistPath = c7Dir / "retry.plist";
        std::string testPlistUtf8 = KeyKeyEngineRuntime::WideToUtf8(testPlistPath.wstring());

        KeyKeyPlistWriter plist(testPlistUtf8, false);
        plist.setString("Stage", "Initial");
        Expect(plist.write(), "C7: Initial KeyKeyPlistWriter::write() succeeds");

        HANDLE hShortLock = CreateFileW(testPlistPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Expect(hShortLock != INVALID_HANDLE_VALUE, "Acquired short exclusive reader lock on plist");
        std::thread releaseThread([hShortLock]() {
            Sleep(30);
            if (hShortLock != INVALID_HANDLE_VALUE) {
                CloseHandle(hShortLock);
            }
        });
        plist.setString("Stage", "AfterTransientLock");
        bool transientWriteOk = plist.write();
        releaseThread.join();
        Expect(transientWriteOk, "C7: KeyKeyPlistWriter::write() succeeds across transient sharing violation");

        HANDLE hLongLock = CreateFileW(testPlistPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Expect(hLongLock != INVALID_HANDLE_VALUE, "Acquired persistent exclusive lock on plist");
        plist.setString("Stage", "AfterPersistentLock");
        Expect(!plist.write(), "C7: KeyKeyPlistWriter::write() returns false when target stays locked past retry window");
        if (hLongLock != INVALID_HANDLE_VALUE) {
            CloseHandle(hLongLock);
        }
        Expect(plist.write(), "C7: Failed KeyKeyPlistWriter::write() kept mirror dirty so subsequent write() succeeds");

        KeyKeyPlistWriter verifyPlist(testPlistUtf8, true);
        Expect(verifyPlist.getString("Stage") == "AfterPersistentLock",
               "C7: Retried KeyKeyPlistWriter::write() persisted updated dictionary value");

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
        KeyKeyStepResult punctMid = s->handleVirtualKey(VK_OEM_COMMA, 0, ctrlAltKeys, false, false);
        Expect(punctMid.openPunctuationKeyboard && punctMid.composingText == L"\u4F60\u597D",
               "Ctrl+Alt+, (openPunctuationKeyboard) preserves composingText mid-composition");
        KeyKeyStepResult symMid = s->handleVirtualKey(VK_OEM_PERIOD, 0, ctrlAltKeys, false, false);
        Expect(symMid.openSymbolWindow && symMid.composingText == L"\u4F60\u597D",
               "Ctrl+Alt+. (openSymbolWindow) preserves composingText mid-composition");
        s->clearComposition();
        s->deactivate();
    }

    // 16. Verify 2026 architecture: Windows 11 inbox winsqlite3 >= 3.40, zero-copy KLM mmap, and modern corpus size
    {
        std::string sqliteVer = KeyKeyEngineRuntime::SqliteRuntimeVersion();
        int major = 0, minor = 0;
        if (std::sscanf(sqliteVer.c_str(), "%d.%d", &major, &minor) != 2) {
            major = 0;
            minor = 0;
        }
        Expect(major > 3 || (major == 3 && minor >= 40),
               "2026 winsqlite3.dll runtime >= 3.40 (actual: " + sqliteVer + ")");
        Expect(runtime.isMemoryMappedLexiconActive(),
               "2026 zero-copy KeyKeyLexicon.klm MapViewOfFile is active");
        Expect(runtime.unigramCount() >= 100000,
               "2026 corpus unigram count >= 100,000 (actual: " + std::to_string(runtime.unigramCount()) + ")");
        Expect(runtime.bigramCount() >= 2000,
               "2026 corpus bigram count >= 2,000 (actual: " + std::to_string(runtime.bigramCount()) + ")");
    }

    // 17. Verify all 5 Bopomofo keyboard layouts + OpenCC tw2s phrase conversion
    {
        const std::wstring kNi3 = L"\u310B\u3127\u02C7"; // ㄋㄧˇ
        Expect(KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("Standard", "su3") == kNi3, "Layout Standard: su3 -> ㄋㄧˇ");
        Expect(KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("ETen", "ne3") == kNi3, "Layout ETen: ne3 -> ㄋㄧˇ");
        Expect(KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("Hsu", "nef") == kNi3, "Layout Hsu: nef -> ㄋㄧˇ");
        Expect(KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("ETen26", "nej") == kNi3, "Layout ETen26: nej -> ㄋㄧˇ");
        Expect(KeyKeyEngineRuntime::ComposeBopomofoKeysForTest("HanyuPinyin", "ni3") == kNi3, "Layout HanyuPinyin: ni3 -> ㄋㄧˇ");

        Expect(runtime.setSimplifiedChineseEnabled(true), "Enable OpenCC tw2s filter");
        std::wstring openccPhrase = runtime.convertOutputFilters(L"\u4E00\u76EE\u77AD\u7136"); // 一目瞭然
        Expect(openccPhrase == L"\u4E00\u76EE\u4E86\u7136", "OpenCC tw2s converts 一目瞭然 -> 一目了然");
        std::wstring openccIdentity = runtime.convertOutputFilters(L"\u4E7E\u5366"); // 乾卦
        Expect(openccIdentity == L"\u4E7E\u5366", "OpenCC tw2s preserves multi-char identity phrase exception 乾卦 -> 乾卦");
        Expect(!runtime.setSimplifiedChineseEnabled(false), "Disable OpenCC tw2s filter");
    }

    // 18. (DEF-002) Multi-runtime WAL + user_db_meta.data_version cross-process epoch coherency
    {
        std::filesystem::path epochUserDir = tempUser / "EpochCoherencyUser";
        std::filesystem::create_directories(epochUserDir, ec);
        std::wstring epochDbPath = (epochUserDir / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();

        KeyKeyEngineRuntime rtA(dataDir, epochUserDir.wstring(), "zh_TW", false);
        Expect(rtA.isInitialized(), "DEF-002: Runtime A initialized");
        Expect(rtA.setPrimaryInputMethod("SmartMandarin"), "DEF-002: Runtime A selects SmartMandarin");

        auto sessA = rtA.createSession();
        sessA->activate();

        // Create an unflushed dirty override in Runtime A's in-memory cache by picking candidate #1 for su3cl3.
        std::wstring committed;
        KeyKeyStepResult step;
        TypeKeys(*sessA, "su3cl3", committed, step);
        step = sessA->handleOVKey(OVKeyCode::Down, 0);
        if (step.candidateVisible && !step.candidates.empty()) {
            sessA->selectCandidateAtPageIndex(0);
        }

        // Concurrently, external Preferences / PhraseBridge imports a brand-new user phrase ("擬好" for ㄋㄧˇ,ㄏㄠˇ),
        // bumping user_db_meta.data_version in SQLite WAL.
        Expect(KeyKeyPhrase_AddOrUpdate(epochDbPath.c_str(), L"\u64EC\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 1,
               "DEF-002: External PhraseBridge inserts custom phrase 擬好 (bumping data_version epoch)");

        // Runtime A deactivates (flush_or_reload_user_cache): sees stale epoch, preserves imported DB, reloads fresh cache!
        sessA->deactivate();
        Expect(KeyKeyPhrase_GetCount(epochDbPath.c_str()) == 1,
               "DEF-002: Runtime A deactivate does not clobber externally imported phrase");

        // Next session in Runtime A immediately composes the externally added phrase 擬好 without restart!
        sessA->activate();
        committed.clear();
        TypeKeys(*sessA, "su3cl3", committed, step);
        Expect(step.composingText == L"\u64EC\u597D",
               "DEF-002: Running Runtime A immediately adopts externally imported phrase 擬好 via epoch reload");
        sessA->deactivate();
    }

    // 19. Regression coverage: 79x79 '_'-leading syllables (在/新/話), Hanyu Pinyin reverse lookup, and mixed-case multi-dot .cin IDs
    {
        Expect(runtime.setPrimaryInputMethod("SmartMandarin"), "Section 19: Select SmartMandarin");
        auto s = runtime.createSession();
        s->activate();

        std::wstring committed;
        KeyKeyStepResult res;
        // 現在: ㄒㄧㄢˋ (vu04) + ㄗㄞˋ (y94, abs="_d")
        TypeKeys(*s, "vu04y94", committed, res);
        Expect(res.composingText == L"\u73FE\u5728", "79x79 '_'-leading syllable: vu04y94 composes 現在");
        s->clearComposition();

        // 電話: ㄉㄧㄢˋ (2u04) + ㄏㄨㄚˋ (cj84, abs="_`")
        TypeKeys(*s, "2u04cj84", committed, res);
        Expect(res.composingText == L"\u96FB\u8A71", "79x79 '_'-leading syllable: 2u04cj84 composes 電話");
        s->clearComposition();

        // 新聞: ㄒㄧㄣ (vup + Space, abs="_;") + ㄨㄣˊ (jp6)
        TypeKeys(*s, "vup jp6", committed, res);
        Expect(res.composingText == L"\u65B0\u805E", "79x79 '_'-leading syllable: vup jp6 composes 新聞");
        s->clearComposition();
        s->deactivate();

        // Auto BPMF lookup for '_'-leading syllables: 在 (ㄗㄞˋ), 新 (ㄒㄧㄣ), 話 (ㄏㄨㄚˋ)
        std::wstring sysDb = (std::filesystem::path(dataDir) / "Databases" / "KeyKey.db").wstring();
        wchar_t rBuf[256] = {};
        Expect(KeyKeyPhrase_GetReadingsForChar(sysDb.c_str(), L"\u5728", rBuf, 256) == 1 &&
               std::wstring(rBuf).find(L"\u3117\u311E\u02CB") != std::wstring::npos,
               "Auto BPMF finds ㄗㄞˋ for 在 (abs='_d')");
        Expect(KeyKeyPhrase_GetReadingsForChar(sysDb.c_str(), L"\u65B0", rBuf, 256) == 1 &&
               std::wstring(rBuf).find(L"\u3112\u3127\u3123") != std::wstring::npos,
               "Auto BPMF finds ㄒㄧㄣ for 新 (abs='_;')");
        Expect(KeyKeyPhrase_GetReadingsForChar(sysDb.c_str(), L"\u8A71", rBuf, 256) == 1 &&
               std::wstring(rBuf).find(L"\u310F\u3128\u311A\u02CB") != std::wstring::npos,
               "Auto BPMF finds ㄏㄨㄚˋ for 話 (abs='_`')");

        // Hanyu Pinyin reverse lookup (exposed in PreferencesForm.cs)
        Expect(runtime.setReverseLookup("ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin"),
               "Enable ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin");
        Expect(runtime.setPrimaryInputMethod("Generic-cj-cin"), "Select Cangjie for Hanyu Pinyin reverse lookup");
        auto pySess = runtime.createSession();
        pySess->activate();
        pySess->handleOVKey('a', 0);
        KeyKeyStepResult pyRes = pySess->handleOVKey(OVKeyCode::Space, 0);
        if (pyRes.candidateVisible) {
            pyRes = pySess->handleOVKey('1', 0);
        }
        Expect(pyRes.committedText == L"\u65E5" && pyRes.toolTipText.find(L"r\u00EC") != std::wstring::npos,
               "ReverseLookup-Mandarin-bpmf-cin-HanyuPinyin emits rì tooltip for 日");
        pySess->deactivate();
        Expect(runtime.setReverseLookup(""), "Reset reverse lookup to disabled");

        // Mixed-case & multi-dot custom .cin ID alignment with PreferencesForm.cs
        std::filesystem::path mixedUserDir = tempUser / "MixedCaseCinUser";
        std::filesystem::path mixedGenDir = mixedUserDir / "DataTables" / "Generic";
        std::filesystem::create_directories(mixedGenDir, ec);
        {
            std::ofstream ofs(mixedGenDir / "Boshiamy.v2.cin", std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename BoshiamyV2\n"
                << "%cname \xE5\x98\xB8\xE8\x9D\xA6\xE7\xB1\xB3\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "q \xE6\xB8\xAC\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "q \xE5\xA4\x9A\xE9\xBB\x9E\xE6\xB8\xAC\xE8\xA9\xA6\n"
                << "%chardef end\n";
        }
        KeyKeyEngineRuntime mixedRt(dataDir, mixedUserDir.wstring(), "zh_TW", false);
        Expect(mixedRt.isInitialized(), "Mixed-case multi-dot .cin runtime initialized");
        Expect(mixedRt.setPrimaryInputMethod("Generic-Boshiamy-v2-cin"),
               "Discovers and selects Generic-Boshiamy-v2-cin matching PreferencesForm.cs ID derivation");
        auto ms = mixedRt.createSession();
        ms->activate();
        ms->handleOVKey('q', 0);
        KeyKeyStepResult mr = ms->handleOVKey(OVKeyCode::Space, 0);
        Expect(mr.committedText == L"\u591A\u9EDE\u6E2C\u8A66",
               "Mixed-case multi-dot Generic-Boshiamy-v2-cin commits 多點測試");
        ms->deactivate();
    }

    // 20. Generic module management (Screenshot 1), authentic .cin import (UTF-8 spaces + CP950 Big5),
    //     and UseDynamicFrequency MRU candidate ordering with cross-process persistence (Screenshot 2)
    {
        std::filesystem::path genUser = tempUser / "GenericMgmtAndMru";
        std::filesystem::path genDir = genUser / "DataTables" / "Generic";
        std::filesystem::create_directories(genDir, ec);

        // 20a. Custom UTF-8 HK.cin with multi-word space value, 6-char code, and multi-candidate key
        {
            std::ofstream ofs(genDir / "HK.cin", std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename HK\n"
                << "%cname HK\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "a A\n"
                << "b B\n"
                << "c C\n"
                << "d D\n"
                << "e E\n"
                << "f F\n"
                << "h H\n"
                << "k K\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "a \xE9\xA6\x99\n"
                << "a \xE6\xB8\xAF\n"
                << "a \xE4\xB9\x9D\n"
                << "a \xE9\xBE\x8D\n"
                << "hk Hong Kong\n"
                << "abcdef \xE9\x95\xB7\xE7\xA2\xBC\n"
                << "%chardef end\n";
        }
        // 20b. Legacy CP950/Big5 encoded .cin ("\xAD\xBB\xB4\xE4" == "香港")
        {
            std::ofstream ofs(genDir / "Big5Test.cin", std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename Big5Test\n"
                << "%cname \xAD\xBB\xB4\xE4\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "a A\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "a \xAD\xBB\xB4\xE4\n"
                << "%chardef end\n";
        }

        // Screenshot 1 plist: suppress all 4 built-in modules & disable Ctrl+\ toggle
        {
            std::ofstream ofs(genUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartMandarin</string>\n"
                << "  <key>ToggleInputMethodWithControlBackslash</key><string>false</string>\n"
                << "  <key>ModulesSuppressedFromUI</key><array>\n"
                << "    <string>SmartCantonese</string>\n"
                << "    <string>Generic-Relaxhk-cin</string>\n"
                << "    <string>Generic-NewYale-cin</string>\n"
                << "    <string>SmartMandarin</string>\n"
                << "    <string>TraditionalMandarin</string>\n"
                << "    <string>Generic-cj5-hk-cin</string>\n"
                << "    <string>Generic-simplex5-hk-cin</string>\n"
                << "    <string>Generic-cj-cin</string>\n"
                << "    <string>Generic-simplex-cin</string>\n"
                << "    <string>BlendedMixed</string>\n"
                << "    <string>Generic-stroke5-cin</string>\n"
                << "    <string>HanyuPinyin</string>\n"
                << "    <string>Generic-Big5Test-cin</string>\n"
                << "  </array>\n"
                << "</dict></plist>\n";
        }
        // Screenshot 2 plist for HK.cin
        {
            std::ofstream ofs(genUser / "com.keykeywin.KeyKey.Generic-HK-cin.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>MaximumRadicalLength</key><string>20</string>\n"
                << "  <key>ShouldCommitAtMaximumRadicalLength</key><string>false</string>\n"
                << "  <key>UseDynamicFrequency</key><string>true</string>\n"
                << "  <key>ClearReadingBufferAtCompositionError</key><string>false</string>\n"
                << "  <key>ComposeWhileTyping</key><string>true</string>\n"
                << "  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\n"
                << "</dict></plist>\n";
        }

        KeyKeyEngineRuntime rtA(dataDir, genUser.wstring(), "zh_TW", false);
        KeyKeyEngineRuntime rtB(dataDir, genUser.wstring(), "zh_TW", false);
        Expect(rtA.isInitialized() && rtB.isInitialized(), "Section 20: Generic/MRU runtimes initialized");
        Expect(rtA.primaryInputMethod() == "Generic-HK-cin",
               "Section 20: Suppressed SmartMandarin auto-reconciles primary IM to Generic-HK-cin");
        Expect(!rtA.appearanceSettings().toggleInputMethodWithCtrlBackslash,
               "Section 20: ToggleInputMethodWithControlBackslash=false propagates through Rust FFI");

        auto sA = rtA.createSession();
        sA->activate();

        // Ctrl+\ must pass through when ToggleInputMethodWithControlBackslash=false
        BYTE ctrlState[256] = {};
        ctrlState[VK_CONTROL] = 0x80;
        KeyKeyStepResult ctrlBs = sA->handleVirtualKey(VK_OEM_5, 0, ctrlState, false, false);
        Expect(!ctrlBs.handled && rtA.primaryInputMethod() == "Generic-HK-cin",
               "Section 20: Ctrl+\\ passes through when disabled in preferences");

        // Auto compose on typing + MRU dynamic candidate ordering (pick #3 九)
        KeyKeyStepResult rA = sA->handleOVKey('a', 0);
        Expect(rA.candidateVisible && rA.candidates.size() == 4 &&
               rA.candidates[0] == L"\u9999" && rA.candidates[2] == L"\u4E5D",
               "Section 20: HK.cin auto-composes [香, 港, 九, 龍]");
        KeyKeyStepResult pick3 = sA->handleOVKey('3', 0);
        Expect(pick3.committedText == L"\u4E5D", "Section 20: Picking candidate 3 commits 九");

        // Immediately typing 'a' again puts 九 in front!
        KeyKeyStepResult rA2 = sA->handleOVKey('a', 0);
        Expect(rA2.candidateVisible && !rA2.candidates.empty() && rA2.candidates[0] == L"\u4E5D",
               "Section 20: Recently chosen candidate 九 moves to front immediately");
        sA->handleOVKey(OVKeyCode::Esc, 0);

        // Multi-word value with spaces ("Hong Kong") and 6-char radical length ("abcdef" -> 長碼)
        sA->handleOVKey('h', 0);
        sA->handleOVKey('k', 0);
        KeyKeyStepResult spVal = sA->handleOVKey(OVKeyCode::Space, 0);
        Expect(spVal.committedText == L"Hong Kong",
               "Section 20: Authentic .cin preserves multi-word values containing spaces (Hong Kong)");

        for (char ch : std::string("abcdef")) {
            sA->handleOVKey(static_cast<uint32_t>(ch), 0);
        }
        KeyKeyStepResult longCode = sA->handleOVKey(OVKeyCode::Space, 0);
        Expect(longCode.committedText == L"\u9577\u78BC",
               "Section 20: MaximumRadicalLength=20 accepts 6-char radical codes (長碼)");
        sA->deactivate();

        // Cross-process MRU persistence: rtB reloads SQLite data_version epoch and sees 九 in front!
        rtB.checkAndReloadConfigIfNeeded(true);
        auto sB = rtB.createSession();
        sB->activate();
        KeyKeyStepResult rB = sB->handleOVKey('a', 0);
        Expect(rB.candidateVisible && !rB.candidates.empty() && rB.candidates[0] == L"\u4E5D",
               "Section 20: Cross-process Runtime B loads MRU candidate 九 in front via SmartMandarinUserData.db");
        sB->handleOVKey(OVKeyCode::Esc, 0);

        // CP950 Big5 .cin end-to-end check
        Expect(rtB.setPrimaryInputMethod("Generic-Big5Test-cin"), "Section 20: Select CP950 Big5Test.cin");
        sB->handleOVKey('a', 0);
        KeyKeyStepResult big5Res = sB->handleOVKey(OVKeyCode::Space, 0);
        Expect(big5Res.committedText == L"\u9999\u6E2F",
               "Section 20: CP950 Big5 .cin decodes and commits 香港 cleanly");
        sB->deactivate();
    }

    // 21. 4-Phase Lovable Modernization: Golden Traditional Chinese Mandarin corpus accuracy, bilingual/numpad passthrough,
    //     Tab 斷詞, Ctrl+2 quick save, inline exclusion + PhraseBridge restore, McBopomofo import,
    //     UserCannedMessages hot-reload, Ctrl+Alt+G repeat commit, and offline OneKey palette.
    {
        std::filesystem::path modUser = tempUser / "ModernizationPhase1to4";
        std::filesystem::create_directories(modUser, ec);
        KeyKeyEngineRuntime modRt(dataDir, modUser.wstring(), "zh_TW", false);
        Expect(modRt.isInitialized(), "Section 21: Modernization runtime initialized");
        Expect(modRt.setPrimaryInputMethod("SmartMandarin"), "Section 21: Select SmartMandarin");

        auto s = modRt.createSession();
        s->activate();

        auto checkCompose = [&](const std::string& keys, const std::wstring& expected, const std::string& desc) {
            s->clearComposition();
            std::wstring comm;
            KeyKeyStepResult r;
            TypeKeys(*s, keys, comm, r);
            Expect(r.composingText == expected, "Section 21 Golden TC: " + desc);
            s->clearComposition();
        };

        // 21a. Region-neutral archaic/Simplified-leakage guard (吃>喫, 個>个, 為>爲) without Taiwan-MOE
        //      orthographic demotion of Hong Kong Traditional Chinese standard forms (裏, 着, 羣, 啓, 污).
        checkCompose("t ", L"\u5403", "ㄔ -> 吃 (not 喫)");
        checkCompose("5k4xu3", L"\u9019\u88E1", "ㄓㄜˋ ㄌㄧˇ -> 這裡");
        checkCompose("ek4", L"\u500B", "ㄍㄜˋ -> 個 (not 个)");
        checkCompose("jo6", L"\u70BA", "ㄨㄟˊ -> 為 (not 爲)");
        {
            // Verify Hong Kong standard glyphs 裏/着/羣 remain available as valid candidates (not deleted/MOE-purged).
            s->clearComposition();
            std::wstring comm;
            KeyKeyStepResult r;
            TypeKeys(*s, "xu3", comm, r);
            KeyKeyStepResult cands = s->handleOVKey(OVKeyCode::Down, 0);
            bool hasLiHk = false;
            for (const auto& c : cands.allCandidates) {
                if (c == L"\u88CF") { hasLiHk = true; break; }
            }
            Expect(hasLiHk, "Section 21a: ㄌㄧˇ retains Hong Kong Traditional form 裏");
            s->clearComposition();
        }

        // 21b. Homophone disambiguation & multi-syllable Traditional Chinese Mandarin sentences
        checkCompose("yji4rm,62u/4", L"\u505A\u6C7A\u5B9A", "ㄗㄨㄛˋ ㄐㄩㄝˊ ㄉㄧㄥˋ -> 做決定");
        checkCompose("yji41u4", L"\u4F5C\u5F0A", "ㄗㄨㄛˋ ㄅㄧˋ -> 作弊");
        checkCompose("y94ru, y94xu4", L"\u518D\u63A5\u518D\u53B2", "ㄗㄞˋ ㄐㄧㄝ ㄗㄞˋ ㄌㄧˋ -> 再接再厲");
        checkCompose("y9456rup4vu. ", L"\u5728\u8077\u9032\u4FEE", "ㄗㄞˋ ㄓˊ ㄐㄧㄣˋ ㄒㄧㄡ -> 在職進修");
        checkCompose("fu/3y94gji ", L"\u8ACB\u518D\u8AAA", "ㄑㄧㄥˇ ㄗㄞˋ ㄕㄨㄛ -> 請再說");
        checkCompose("y94ru8 ", L"\u5728\u5BB6", "ㄗㄞˋ ㄐㄧㄚ -> 在家");
        checkCompose("t/6g4gk4ru4", L"\u7A0B\u5F0F\u8A2D\u8A08", "ㄔㄥˊ ㄕˋ ㄕㄜˋ ㄐㄧˋ -> 程式設計");
        checkCompose("vmp6bp6fu3g4", L"\u5C0B\u4EBA\u555F\u4E8B", "ㄒㄩㄣˊ ㄖㄣˊ ㄑㄧˇ ㄕˋ -> 尋人啟事");
        checkCompose("1j62jo4", L"\u4E0D\u5C0D", "ㄅㄨˊ ㄉㄨㄟˋ -> 不對 (McBopomofo MIT corpus)");
        checkCompose("1j4gj4", L"\u90E8\u7F72", "ㄅㄨˋ ㄕㄨˋ -> 部署 (protected McBopomofo phrase)");
        checkCompose("w03196", L"\u5766\u767D", "ㄊㄢˇ ㄅㄞˊ -> 坦白 (curated MIT Mandarin phrase)");
        checkCompose("5. t;6", L"\u5468\u9577", "ㄓㄡ ㄔㄤˊ -> 周長 (curated MIT Mandarin phrase)");
        checkCompose("rup bj/6c93vul4", L"\u91D1\u878D\u6D77\u562F", "ㄐㄧㄣ ㄖㄨㄥˊ ㄏㄞˇ ㄒㄧㄠˋ -> 金融海嘯");
        checkCompose("rup bj/6z/ 1l4", L"\u91D1\u878D\u98A8\u66B4", "ㄐㄧㄣ ㄖㄨㄥˊ ㄈㄥ ㄅㄠˋ -> 金融風暴");
        {
            s->clearComposition();
            std::wstring comm;
            KeyKeyStepResult r;
            TypeKeys(*s, "w96j0 bp6", comm, r);
            KeyKeyStepResult cands = s->handleOVKey(OVKeyCode::Down, 0);
            bool hasTwRen = false;
            for (const auto& c : cands.allCandidates) {
                if (c == L"\u81FA\u7063\u4EBA") {
                    hasTwRen = true;
                    break;
                }
            }
            Expect(hasTwRen, "Section 21 Golden TC: ㄊㄞˊ ㄨㄢ ㄖㄣˊ retains 臺灣人 in candidate list");
            s->clearComposition();
        }

        // 21c. Mid-sentence bilingual + Numpad passthrough: 我用mac2026寫程式
        {
            std::wstring comm;
            KeyKeyStepResult r;
            TypeKeys(*s, "ji3m/4", comm, r);
            s->handleOVKey('M', OVKeyMask::Shift);
            s->handleOVKey('A', OVKeyMask::Shift);
            s->handleOVKey('C', OVKeyMask::Shift);
            s->handleOVKey('2', OVKeyMask::NumLock);
            s->handleOVKey('0', OVKeyMask::NumLock);
            s->handleOVKey('2', OVKeyMask::NumLock);
            s->handleOVKey('6', OVKeyMask::NumLock);
            TypeKeys(*s, "vu,3t/6g4", comm, r);
            KeyKeyStepResult fin = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(fin.committedText == L"\u6211\u7528mac2026\u5BEB\u7A0B\u5F0F",
                   "Section 21c: Mid-sentence bilingual + Numpad passthrough commits 我用mac2026寫程式");
        }

        // 21d. RepeatLastCommitTextKey & ChineseConverterToggleKey default disabled on fresh install:
        //      Ctrl+Alt+S/G pass through in Generic-NewYale-cin and English mode; SmartMandarin falls through to
        //      Yahoo KeyKey _ctrl_opt_g (】) instead of repeating, then repeats on opt-in `Ctrl+Alt+G`.
        {
            BYTE caKeys[256] = {};
            caKeys[VK_CONTROL] = 0x80;
            caKeys[VK_MENU] = 0x80;

            Expect(modRt.setPrimaryInputMethod("Generic-NewYale-cin"),
                   "Section 21d: Switch to Generic-NewYale-cin");
            KeyKeyStepResult nySimpTest = s->handleVirtualKey('S', 0, caKeys, false, true);
            KeyKeyStepResult nySimp = s->handleVirtualKey('S', 0, caKeys, false, false);
            KeyKeyStepResult nyRepTest = s->handleVirtualKey('G', 0, caKeys, false, true);
            KeyKeyStepResult nyRep = s->handleVirtualKey('G', 0, caKeys, false, false);
            Expect(!nySimpTest.handled && !nySimp.handled && nySimp.committedText.empty() &&
                   !nyRepTest.handled && !nyRep.handled && nyRep.committedText.empty(),
                   "Section 21d: Fresh default Ctrl+Alt+S/G pass through in Generic-NewYale-cin");

            Expect(modRt.setPrimaryInputMethod("SmartMandarin"),
                   "Section 21d: Restore SmartMandarin");
            s->setAlphanumericMode(true);
            KeyKeyStepResult enSimpTest = s->handleVirtualKey('S', 0, caKeys, false, true);
            KeyKeyStepResult enSimp = s->handleVirtualKey('S', 0, caKeys, false, false);
            KeyKeyStepResult enRepTest = s->handleVirtualKey('G', 0, caKeys, false, true);
            KeyKeyStepResult enRep = s->handleVirtualKey('G', 0, caKeys, false, false);
            Expect(!enSimpTest.handled && !enSimp.handled && enSimp.committedText.empty() &&
                   !enRepTest.handled && !enRep.handled && enRep.committedText.empty(),
                   "Section 21d: Fresh default Ctrl+Alt+S/G pass through in English mode");
            s->setAlphanumericMode(false);

            KeyKeyStepResult repDefTest = s->handleVirtualKey('G', 0, caKeys, false, true);
            KeyKeyStepResult repDef = s->handleVirtualKey('G', 0, caKeys, false, false);
            Expect(repDefTest.handled && repDef.handled && repDef.committedText.empty() &&
                   repDef.composingText == L"\u3011",
                   "Section 21d: Fresh default Ctrl+Alt+G in SmartMandarin does not repeat (falls through to _ctrl_opt_g 】)");
            s->clearComposition();

            {
                std::ofstream repPlist(modUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                repPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                         << "<plist version=\"1.0\"><dict>\n"
                         << "  <key>PrimaryInputMethod</key><string>SmartMandarin</string>\n"
                         << "  <key>RepeatLastCommitTextKey</key><string>g</string>\n"
                         << "</dict></plist>\n";
            }
            modRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rep = s->handleVirtualKey('G', 0, caKeys, false, false);
            Expect(rep.handled && rep.committedText == L"\u6211\u7528mac2026\u5BEB\u7A0B\u5F0F",
                   "Section 21d: Opt-in Ctrl+Alt+G repeats last committed text 我用mac2026寫程式");
        }

        // 21e. Tab 斷詞, Ctrl+2 quick save, inline Delete exclusion + PhraseBridge restoration
        {
            std::wstring comm;
            KeyKeyStepResult r;
            TypeKeys(*s, "su3cl3", comm, r);
            Expect(r.composingText == L"\u4F60\u597D", "Section 21e: su3cl3 composes 你好");

            // Ctrl+2 quick-saves 你好
            KeyKeyStepResult qsave = s->handleOVKey('2', OVKeyMask::Ctrl);
            Expect(qsave.toolTipText.find(L"\u4F60\u597D") != std::wstring::npos,
                   "Section 21e: Ctrl+2 saves 2-char phrase before cursor");

            // Open candidate window and press Delete to exclude 你好
            KeyKeyStepResult cand = s->handleOVKey(OVKeyCode::Down, 0);
            Expect(cand.candidateVisible && !cand.candidates.empty() && cand.candidates[0] == L"\u4F60\u597D",
                   "Section 21e: Candidate window highlights 你好");
            KeyKeyStepResult delRes = s->handleOVKey(OVKeyCode::Delete, 0);
            Expect(delRes.handled && delRes.toolTipText.find(L"\u4F60\u597D") != std::wstring::npos,
                   "Section 21e: Inline Delete excludes highlighted candidate 你好");
            s->clearComposition();

            std::wstring modDb = (modUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
            Expect(KeyKeyPhrase_GetExclusionCount(modDb.c_str()) == 1,
                   "Section 21e: Exclusion persisted to SmartMandarinUserData.db");
            Expect(KeyKeyPhrase_RemoveExclusion(modDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 1,
                   "Section 21e: PhraseBridge RemoveExclusion restores 你好");
            Expect(KeyKeyPhrase_GetExclusionCount(modDb.c_str()) == 0,
                   "Section 21e: Exclusion count returns to 0 after restore");

            // Tab 斷詞 splits multi-syllable 測試 silently (no unsolicited floating tooltip)
            TypeKeys(*s, "hk4g4", comm, r);
            Expect(r.composingText == L"\u6E2C\u8A66", "Section 21e: hk4g4 composes 測試");
            s->handleOVKey(OVKeyCode::Left, 0);
            KeyKeyStepResult tabBreak = s->handleOVKey(OVKeyCode::Tab, 0);
            Expect(tabBreak.handled && tabBreak.toolTipText.empty(),
                   "Section 21e: Tab inserts forced word boundary silently without floating tooltip");
            s->clearComposition();
        }

        // 21f. Universal McBopomofo/vChewing phrase import via PhraseBridge
        {
            std::wstring modDb = (modUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
            std::filesystem::path mcPath = modUser / "mcbopomofo.txt";
            {
                std::ofstream ofs(mcPath, std::ios::binary);
                ofs << "# format org.openvanilla.mcbopomofo.sorted\n"
                    << "\xE5\xB0\x8F\xE9\xBA\xA5\xE6\xB3\xA8\xE9\x9F\xB3 "
                    << "\xE3\x84\x92\xE3\x84\xA7\xE3\x84\xA0\xCB\x87-\xE3\x84\x87\xE3\x84\x9E\xCB\x8B-\xE3\x84\x93\xE3\x84\xA8\xCB\x8B-\xE3\x84\xA7\xE3\x84\xA3\n";
            }
            Expect(KeyKeyPhrase_ImportFile(modDb.c_str(), mcPath.wstring().c_str()) == 1 &&
                   KeyKeyPhrase_GetCount(modDb.c_str()) >= 1,
                   "Section 21f: PhraseBridge imports McBopomofo hyphenated data.txt cleanly");
        }

        // 21g. UserCannedMessages.plist live hot-reload into runtime.symbolCategories()
        {
            std::filesystem::path cannedPath = modUser / "UserCannedMessages.plist";
            {
                std::ofstream ofs(cannedPath, std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict><key>CannedMessages</key><array>\n"
                    << "<dict><key>Name</key><string>\xE6\x88\x91\xE7\x9A\x84\xE7\xBD\x90\xE9\xA0\xAD</string>"
                    << "<key>IsSymbolButtonList</key><string>false</string>"
                    << "<key>Messages</key><array><string>hello@keykeywin.dev</string></array></dict>\n"
                    << "</array></dict></plist>\n";
            }
            modRt.checkAndReloadConfigIfNeeded(true);
            auto cats = modRt.symbolCategories();
            bool foundUserCat = false;
            for (const auto& c : cats) {
                if (c.name == L"\u6211\u7684\u7F50\u982D" && !c.items.empty() && c.items[0] == L"hello@keykeywin.dev") {
                    foundUserCat = true;
                    break;
                }
            }
            Expect(foundUserCat, "Section 21g: UserCannedMessages.plist hot-reloads into symbolCategories()");

            // Signaled live hot-reload (no force=true, no intervening key): edit RepeatLastCommitTextKey='r'
            // and UserCannedMessages.plist, signal event, and immediately press Ctrl+Alt+R, Ctrl+Alt+, and Ctrl+Alt+..
            {
                std::ofstream pfs(modUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "<key>PrimaryInputMethod</key><string>SmartMandarin</string>\n"
                    << "<key>RepeatLastCommitTextKey</key><string>r</string>\n"
                    << "<key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                    << "</dict></plist>\n";
            }
            {
                std::ofstream cfs(cannedPath, std::ios::binary);
                cfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict><key>CannedMessages</key><array>\n"
                    << "<dict><key>Name</key><string>\xE6\x88\x91\xE7\x9A\x84\xE7\xBD\x90\xE9\xA0\xAD</string>"
                    << "<key>IsSymbolButtonList</key><string>false</string>"
                    << "<key>Messages</key><array><string>live-signal@keykeywin.dev</string></array></dict>\n"
                    << "</array></dict></plist>\n";
            }
            KeyKeyEngineRuntime::SignalConfigReloadEvent();

            BYTE caKeys[256] = {};
            caKeys[VK_CONTROL] = 0x80;
            caKeys[VK_MENU] = 0x80;
            KeyKeyStepResult repNew = s->handleVirtualKey('R', 0, caKeys, false, false);
            Expect(repNew.handled && repNew.committedText == L"\u6211\u7528mac2026\u5BEB\u7A0B\u5F0F",
                   "Section 21g: Signaled reload activates new RepeatLastCommitTextKey (Ctrl+Alt+R) on first press");

            // Update UserCannedMessages.plist again and verify Ctrl+Alt+, triggers signaled reload directly.
            {
                std::ofstream cfs(cannedPath, std::ios::binary);
                cfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict><key>CannedMessages</key><array>\n"
                    << "<dict><key>Name</key><string>\xE6\x88\x91\xE7\x9A\x84\xE7\xBD\x90\xE9\xA0\xAD</string>"
                    << "<key>IsSymbolButtonList</key><string>false</string>"
                    << "<key>Messages</key><array><string>symbol-hotkey@keykeywin.dev</string></array></dict>\n"
                    << "</array></dict></plist>\n";
            }
            KeyKeyEngineRuntime::SignalConfigReloadEvent();
            KeyKeyStepResult punctKey = s->handleVirtualKey(VK_OEM_COMMA, 0, caKeys, false, false);
            Expect(punctKey.handled && punctKey.openPunctuationKeyboard && !punctKey.openSymbolWindow,
                   "Section 21g: Ctrl+Alt+, opens PunctuationKeyboardWindow");
            KeyKeyStepResult symKey = s->handleVirtualKey(VK_OEM_PERIOD, 0, caKeys, false, false);
            Expect(symKey.handled && symKey.openSymbolWindow,
                   "Section 21g: Ctrl+Alt+. handles and opens SymbolWindow after signaled reload");
            bool foundSignaledSym = false;
            for (const auto& c : modRt.symbolCategories()) {
                if (c.name == L"\u6211\u7684\u7F50\u982D" && !c.items.empty() && c.items[0] == L"symbol-hotkey@keykeywin.dev") {
                    foundSignaledSym = true;
                    break;
                }
            }
            Expect(foundSignaledSym,
                   "Section 21g: Ctrl+Alt+, refreshes UserCannedMessages.plist live before opening SymbolWindow");
        }

        // 21h. Offline OneKey (`) command palette: `` -> `, `12345 -> financial numerals, `=25*4 -> 100, `u3007 -> 〇
        {
            KeyKeyStepResult o1 = s->handleOVKey('`', 0);
            Expect(o1.candidateVisible && o1.composingText == L"`", "Section 21h: Idle ` opens OneKey palette");
            KeyKeyStepResult o2 = s->handleOVKey('`', 0);
            Expect(o2.committedText == L"`" && !o2.candidateVisible, "Section 21h: Double-backtick commits literal `");

            s->handleOVKey('`', 0);
            for (char ch : std::string("12345")) s->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult numRes = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(numRes.committedText == L"\u58F9\u842C\u8CB3\u4EDF\u53C3\u4F70\u8086\u62FE\u4F0D",
                   "Section 21h: OneKey `12345 commits 壹萬貳仟參佰肆拾伍");

            s->handleOVKey('`', 0);
            for (char ch : std::string("=25*4")) s->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult calcRes = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(calcRes.committedText == L"100", "Section 21h: OneKey `=25*4 commits 100");

            s->handleOVKey('`', 0);
            for (char ch : std::string("u3007")) s->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult uniRes = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(uniRes.committedText == L"\u3007", "Section 21h: OneKey `u3007 commits 〇");

            s->handleOVKey('`', 0);
            for (char ch : std::string("u+3007")) s->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult uniPlusRes = s->handleOVKey(OVKeyCode::Return, 0);
            Expect(uniPlusRes.committedText == L"\u3007", "Section 21h: OneKey `u+3007 commits 〇 (not hijacked by calculator)");

            s->handleOVKey('`', 0);
            KeyKeyStepResult bSlashRes;
            for (char ch : std::string("b2/3")) bSlashRes = s->handleOVKey(static_cast<uint32_t>(ch), 0);
            bool hasDeng = false;
            for (const auto& c : bSlashRes.allCandidates) {
                if (c.find(L"\u7B49") == 0) { hasDeng = true; break; }
            }
            Expect(bSlashRes.candidateVisible && hasDeng,
                   "Section 21h: OneKey `b2/3 reverse-looks up ㄉㄥˇ (等) without calculator hijack");
            s->clearComposition();

            s->handleOVKey('`', 0);
            KeyKeyStepResult bDashRes;
            for (char ch : std::string("b-4")) bDashRes = s->handleOVKey(static_cast<uint32_t>(ch), 0);
            bool hasEr = false;
            for (const auto& c : bDashRes.allCandidates) {
                if (c.find(L"\u4E8C") == 0) { hasEr = true; break; }
            }
            Expect(bDashRes.candidateVisible && hasEr,
                   "Section 21h: OneKey `b-4 reverse-looks up ㄦˋ (二) without calculator hijack");
            s->clearComposition();
        }

        s->deactivate();
    }

    // 22. Hong Kong Focus, Zero-ROC Audit & First-Class Cantonese / Customized .cin Workflow
    {
        std::filesystem::path hkUser = tempUser / "HongKongCantoneseCin";
        std::filesystem::path hkGenDir = hkUser / "DataTables" / "Generic";
        std::filesystem::create_directories(hkGenDir, ec);

        // Install custom Cantonese .cin (multi-char phrases + HKSCS Plane-2 SIP 𨋢 U+282E2, %auto_compose true, NO custom plist!)
        {
            std::ofstream ofs(hkGenDir / "Cantonese.cin", std::ios::binary);
            ofs << "%gen_inp\n"
                << "%ename Cantonese\n"
                << "%tcname \xE5\xBB\xA3\xE6\x9D\xB1\xE8\xA9\xB1\n"
                << "%auto_compose true\n"
                << "%selkey 123456789\n"
                << "%keyname begin\n"
                << "m m\ng g\no o\ni i\nh h\ne e\nl l\np p\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "m \xE5\x94\x94\n"
                << "mg \xE4\xBA\x94\n"
                << "mgoi \xE5\x94\x94\xE8\xA9\xB2\n"
                << "heoi \xE5\x8E\xBB\n"
                << "heoi \xE5\xA2\x9F\n"
                << "lip \xF0\xA8\x8B\xA2\n"
                << "%chardef end\n";
        }

        // Opt in to OneKey (`) explicitly for Section 22a zero-ROC & HKSCS OneKey verification
        {
            std::ofstream pfs(hkUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime hkRt(dataDir, hkUser.wstring(), "zh_HK", false);
        Expect(hkRt.isInitialized(), "Section 22: zh_HK runtime initialized cleanly");
        bool hasCannedSymZh = false;
        for (const auto& c : hkRt.symbolCategories()) {
            if (c.name == L"\u5E38\u7528\u7B26\u865F") { hasCannedSymZh = true; break; }
        }
        Expect(hasCannedSymZh,
               "Section 22: zh_HK resolves Traditional Chinese CannedMessages symbol categories");
        Expect(hkRt.setPrimaryInputMethod("Generic-Cantonese-cin"),
               "Section 22: Select customized Cantonese.cin");
        Expect(hkRt.primaryInputMethodLocalizedName() == L"\u5EE3\u6771\u8A71",
               "Section 22: zh_HK displays %tcname 廣東話 for Cantonese.cin");

        auto hs = hkRt.createSession();
        hs->activate();

        // 22a. OneKey root, `d`, and `12345`: ZERO ROC (民國/中華民國), ZERO NTD (新台幣), HK DD/MM/YYYY + 港幣
        KeyKeyStepResult okRoot = hs->handleOVKey('`', 0);
        bool hasRoc = false;
        bool hasHkDate = false;
        for (const auto& c : okRoot.allCandidates) {
            if (c.find(L"\u6C11\u570B") != std::wstring::npos) hasRoc = true;
            if (c.find(L"DD/MM/YYYY") != std::wstring::npos) hasHkDate = true;
        }
        Expect(okRoot.candidateVisible && !hasRoc && hasHkDate,
               "Section 22a: OneKey root offers Hong Kong DD/MM/YYYY date and zero ROC dates");
        KeyKeyStepResult okD = hs->handleOVKey('d', 0);
        for (const auto& c : okD.allCandidates) {
            if (c.find(L"\u6C11\u570B") != std::wstring::npos) hasRoc = true;
        }
        Expect(okD.candidateVisible && !hasRoc,
               "Section 22a: OneKey `d` contains zero ROC dates");
        hs->handleOVKey(OVKeyCode::Esc, 0);

        hs->handleOVKey('`', 0);
        KeyKeyStepResult okNum;
        for (char ch : std::string("12345")) okNum = hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        bool hasHkd = false;
        bool hasNtd = false;
        for (const auto& c : okNum.allCandidates) {
            if (c == L"\u6E2F\u5E63\u58F9\u842C\u8CB3\u4EDF\u53C3\u4F70\u8086\u62FE\u4F0D\u5713\u6B63") hasHkd = true;
            if (c.find(L"\u65B0\u53F0\u5E63") != std::wstring::npos) hasNtd = true;
        }
        Expect(hasHkd && !hasNtd,
               "Section 22a: OneKey `12345` outputs Hong Kong Dollar 港幣壹萬貳仟參佰肆拾伍圓正 and zero NTD");
        hs->handleOVKey(OVKeyCode::Esc, 0);

        // 22b. Cantonese .cin default ComposeWhileTyping + dynamic frequency promotion (no custom plist), single-key Backspace, Shift+A passthrough, HKSCS 𨋢
        KeyKeyStepResult hCand;
        for (char ch : std::string("heoi")) hCand = hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(hCand.candidateVisible && hCand.candidates.size() == 2 && hCand.candidates[0] == L"\u53BB",
               "Section 22b: Cantonese.cin auto-composes live and lists [去, 墟]");
        KeyKeyStepResult bsOpen = hs->handleOVKey(OVKeyCode::Backspace, 0);
        Expect(bsOpen.composingText == L"heo",
               "Section 22b: Single Backspace inside Generic candidate popup pops last key to heo");
        hs->handleOVKey('i', 0);
        hs->handleOVKey(OVKeyCode::Space, 0);
        KeyKeyStepResult pick2 = hs->handleOVKey('2', 0);
        Expect(pick2.committedText == L"\u589F", "Section 22b: Picking #2 commits 墟");

        KeyKeyStepResult hCand2;
        for (char ch : std::string("heoi")) hCand2 = hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(hCand2.candidateVisible && hCand2.candidates[0] == L"\u589F",
               "Section 22b: Default-on dynamic frequency moves 墟 to front without manual plist setup");

        KeyKeyStepResult shiftA = hs->handleOVKey('A', OVKeyMask::Shift);
        Expect(shiftA.committedText == L"a" && !shiftA.candidateVisible,
               "Section 22b: Shift+A inside open Cantonese .cin candidate panel commits 'a' directly");

        for (char ch : std::string("lip")) hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult hkscsCommit = hs->handleOVKey(OVKeyCode::Space, 0);
        Expect(hkscsCommit.committedText == L"\U000282E2",
               "Section 22b: Cantonese .cin commits HKSCS Plane-2 SIP character 𨋢 (U+282E2)");

        hs->handleOVKey('`', 0);
        for (char ch : std::string("u282E2")) hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult uSip = hs->handleOVKey(OVKeyCode::Return, 0);
        Expect(uSip.committedText == L"\U000282E2",
               "Section 22b: OneKey `u282E2` commits HKSCS Plane-2 SIP character 𨋢");

        hs->handleOVKey('`', 0);
        KeyKeyStepResult wcCant;
        for (char ch : std::string("cmg*")) wcCant = hs->handleOVKey(static_cast<uint32_t>(ch), 0);
        bool foundMgoi = false;
        for (const auto& c : wcCant.allCandidates) {
            if (c.find(L"\u5514\u8A72") == 0 && c.find(L"mgoi") != std::wstring::npos) {
                foundMgoi = true;
                break;
            }
        }
        Expect(wcCant.candidateVisible && foundMgoi,
               "Section 22b: OneKey `cmg*` searches active Cantonese .cin with wildcard and custom code label");
        hs->handleOVKey(OVKeyCode::Esc, 0);

        hs->deactivate();
    }

    // 23. First-Class SmartCantonese (Yale Default, Jyutping, SidneyLau, EduHK) & Complete HK Suite
    {
        std::filesystem::path cantoUser = tempUser / "CantoneseSuite";
        std::filesystem::create_directories(cantoUser, ec);

        KeyKeyEngineRuntime cRt(dataDir, cantoUser.wstring(), "zh_HK", false);
        Expect(cRt.isInitialized(), "Section 23: Cantonese/HK runtime initialized");
        Expect(cRt.primaryInputMethod() == "SmartCantonese",
               "Section 23: Fresh runtime defaults PrimaryInputMethod to SmartCantonese");
        {
            std::wstring sysKlm = (std::filesystem::path(dataDir) / "Databases" / "KeyKeyLexicon.klm").wstring();
            wchar_t cantoLookup[256] = {};
            Expect(KeyKeyPhrase_GetReadingsForChar(sysKlm.c_str(), L"@CANTO:\u5514", cantoLookup, 256) == 1 &&
                   std::wstring(cantoLookup).find(L"\u7CB5:m") != std::wstring::npos,
                   "Section 23: PhraseBridge GetReadingsForChar(@CANTO:唔) reads KeyKeyLexicon.klm directly -> 粵:m");
            wchar_t bpmfLookup[256] = {};
            Expect(KeyKeyPhrase_GetReadingsForChar(sysKlm.c_str(), L"\u597D", bpmfLookup, 256) == 1 &&
                   std::wstring(bpmfLookup).find(L"\u310F\u3120\u02C7") != std::wstring::npos,
                   "Section 23: PhraseBridge GetReadingsForChar(好) reads KeyKeyLexicon.klm directly -> ㄏㄠˇ");
        }
        auto ims = cRt.availableInputMethods();
        Expect(ims.size() >= 10, "Section 23: At least 10 built-in HK/Traditional Chinese input methods registered");

        auto hasIm = [&](const std::string& id) {
            for (const auto& m : ims) {
                if (m.identifier == id) return true;
            }
            return false;
        };
        Expect(hasIm("SmartCantonese") && hasIm("Generic-Relaxhk-cin") && hasIm("Generic-NewYale-cin") &&
               hasIm("Generic-cj5-hk-cin") && hasIm("Generic-simplex5-hk-cin") && hasIm("Generic-stroke5-cin"),
               "Section 23: SmartCantonese, RelaxHK, NewYale, Cangjie5 HK, Quick5 HK, and 5-Stroke are all present");

        // 23a. SmartCantonese default Yale: continuous sentence, low-register -h, fuzzy, abbreviations, HK slang
        Expect(cRt.setPrimaryInputMethod("SmartCantonese"), "Section 23a: Switch to SmartCantonese");
        auto cs = cRt.createSession();
        cs->activate();

        auto typeAndCommit = [&](const std::string& seq) -> std::wstring {
            for (char ch : seq) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult ret = cs->handleOVKey(OVKeyCode::Return, 0);
            return ret.committedText;
        };

        Expect(typeAndCommit("ngohaiheunggongyan") == L"\u6211\u4FC2\u9999\u6E2F\u4EBA",
               "Section 23a: Yale continuous sentence ngohaiheunggongyan -> 我係香港人");
        Expect(typeAndCommit("yaht") == L"\u65E5",
               "Section 23a: Yale low-register yaht -> 日 (not 一)");
        Expect(typeAndCommit("yatv") == L"\u4E00",
               "Section 23a: Rime/TypeDuck non-numeric tone letter yatv -> 一");
        Expect(typeAndCommit("yatqq") == L"\u65E5",
               "Section 23a: Rime/TypeDuck non-numeric tone letter yatqq -> 日");
        Expect(typeAndCommit("mhgoisaai") == L"\u5514\u8A72\u6652",
               "Section 23a: Yale low-register mhgoisaai -> 唔該晒");

        // 23a-live: Authentic HK Cantonese live candidates on every keystroke, 1..9 & Space selection,
        //           progressive left-to-right multi-syllable selection, and durable SQLite WAL usage-frequency ranking.
        {
            KeyKeyStepResult sH = cs->handleOVKey('h', 0);
            Expect(sH.candidateVisible && !sH.candidates.empty(),
                   "Section 23a: Incomplete prefix 'h' opens live Cantonese completion candidates (zero flicker)");
            KeyKeyStepResult sEsc = cs->handleOVKey(OVKeyCode::Esc, 0);
            Expect(!sEsc.candidateVisible && sEsc.composingText.empty(),
                   "Section 23a: Single-press Esc cancels live Cantonese composition immediately");

            // Type `sik` -> live candidate panel must appear immediately with multiple homophones
            KeyKeyStepResult sSik;
            for (char ch : std::string("sik")) sSik = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
            const bool sikHasPage = sSik.candidateVisible && sSik.candidates.size() >= 3 &&
                                    sSik.allCandidates.size() >= 10 && sSik.pageCount >= 2;
            Expect(sikHasPage,
                   "Section 23a: Typing 'sik' opens live multi-page Cantonese homophone list immediately");
            if (sikHasPage) {
                std::wstring target3 = L"\u8B58"; // 識
                std::wstring target2 = L"\u60DC"; // 惜
                if (std::find(sSik.allCandidates.begin(), sSik.allCandidates.end(), target3) == sSik.allCandidates.end()) {
                    target3 = sSik.candidates[1];
                }
                if (std::find(sSik.allCandidates.begin(), sSik.allCandidates.end(), target2) == sSik.allCandidates.end() ||
                    target2 == target3) {
                    target2 = (sSik.candidates[2] != target3) ? sSik.candidates[2] : sSik.candidates[0];
                }
                cs->handleOVKey(OVKeyCode::Esc, 0);

                auto pickCantoneseWord = [&](KeyKeyEngineSession* sess, const std::string& keys, const std::wstring& want) -> bool {
                    KeyKeyStepResult cur;
                    for (char ch : keys) cur = sess->handleOVKey(static_cast<uint32_t>(ch), 0);
                    for (size_t guard = 0; guard < cur.pageCount + 1; ++guard) {
                        for (size_t i = 0; i < cur.candidates.size(); ++i) {
                            if (cur.candidates[i] == want) {
                                KeyKeyStepResult cm = sess->handleOVKey(static_cast<uint32_t>('1' + i), 0);
                                return cm.committedText == want && !cm.candidateVisible;
                            }
                        }
                        cur = sess->handleOVKey('=', 0);
                    }
                    sess->clearComposition();
                    return false;
                };

                bool freqPicksOk = true;
                for (int k = 0; k < 3; ++k) freqPicksOk = freqPicksOk && pickCantoneseWord(cs.get(), "sik", target3);
                for (int k = 0; k < 2; ++k) freqPicksOk = freqPicksOk && pickCantoneseWord(cs.get(), "sik", target2);
                Expect(freqPicksOk, "Section 23a: Direct 1..9 & '=' paging picks Cantonese homophones cleanly");

                // Re-open fresh KeyKeyEngineRuntime from disk to verify durable WAL usage-frequency ranking
                KeyKeyEngineRuntime freqReloadRt(dataDir, cantoUser.wstring(), "zh_HK", false);
                auto fs = freqReloadRt.createSession();
                fs->activate();
                KeyKeyStepResult sReload;
                for (char ch : std::string("sik")) sReload = fs->handleOVKey(static_cast<uint32_t>(ch), 0);
                Expect(sReload.candidateVisible && sReload.candidates.size() >= 2 &&
                       sReload.candidates[0] == target3 && sReload.candidates[1] == target2,
                       "Section 23a: Cantonese usage-frequency ranking persists across runtime restarts (3x > 2x)");
                // Default Space behavior (`UseSpaceAsFirstCandidateSelectionKey = false`, Cantonese multi-page):
                // Space advances pages (0 -> 1 -> ... -> 0) without committing; Enter commits #1 (`target3`).
                KeyKeyStepResult spNext = fs->handleOVKey(OVKeyCode::Space, 0);
                Expect(spNext.candidateVisible && spNext.currentPage == 1 && spNext.committedText.empty(),
                       "Section 23a: Default SmartCantonese Space flips to page 2 without committing");
                KeyKeyStepResult spWrap = spNext;
                for (size_t step = 1; step < sReload.pageCount; ++step) {
                    spWrap = fs->handleOVKey(OVKeyCode::Space, 0);
                }
                Expect(spWrap.candidateVisible && spWrap.currentPage == 0 && !spWrap.candidates.empty() &&
                       spWrap.candidates[0] == target3 && spWrap.committedText.empty(),
                       "Section 23a: Repeated Space cycles through all pages and wraps back to candidate page 1");
                KeyKeyStepResult entCommit = fs->handleOVKey(OVKeyCode::Return, 0);
                Expect(entCommit.committedText == target3 && !entCommit.candidateVisible,
                       "Section 23a: Enter commits highlighted #1 Cantonese candidate after Space paging");

                // Opt-in SendCandidate mode (`UseSpaceAsFirstCandidateSelectionKey = true`):
                // Space commits highlighted #1 candidate (`target3`) immediately at end of buffer.
                {
                    std::ofstream spfs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                    spfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                         << "<plist version=\"1.0\"><dict>\n"
                         << "  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string>\n"
                         << "</dict></plist>\n";
                }
                freqReloadRt.checkAndReloadConfigIfNeeded(true);
                KeyKeyStepResult sSendReload;
                for (char ch : std::string("sik")) sSendReload = fs->handleOVKey(static_cast<uint32_t>(ch), 0);
                Expect(sSendReload.candidateVisible && !sSendReload.candidates.empty() && sSendReload.candidates[0] == target3,
                       "Section 23a: Opt-in SendCandidate mode still highlights top candidate");
                KeyKeyStepResult spOptCommit = fs->handleOVKey(OVKeyCode::Space, 0);
                Expect(spOptCommit.committedText == target3 && !spOptCommit.candidateVisible,
                       "Section 23a: Opt-in UseSpaceAsFirstCandidateSelectionKey=true commits highlighted #1 candidate");
                std::filesystem::remove(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", ec);
                freqReloadRt.checkAndReloadConfigIfNeeded(true);

                // Progressive left-to-right selection: `sikfaan` -> pick single char `target3` -> advances to `faan` -> pick #1 -> auto-commits
                KeyKeyStepResult sSf;
                for (char ch : std::string("sikfaan")) sSf = fs->handleOVKey(static_cast<uint32_t>(ch), 0);
                Expect(sSf.candidateVisible && sSf.candidates.size() >= 2 && sSf.candidates[0] == L"\u98DF\u98EF",
                       "Section 23a: Multi-char phrase 食飯 still leads 'sikfaan' despite single-char frequency boost");
                size_t t3Idx = sSf.candidates.size();
                for (size_t i = 0; i < sSf.candidates.size(); ++i) {
                    if (sSf.candidates[i] == target3) {
                        t3Idx = i;
                        break;
                    }
                }
                Expect(t3Idx < sSf.candidates.size(), "Section 23a: High-frequency single char appears in 'sikfaan' candidates");
                if (t3Idx < sSf.candidates.size()) {
                    KeyKeyStepResult afterP1 = fs->handleOVKey(static_cast<uint32_t>('1' + t3Idx), 0);
                    const bool hasSecondSyl = afterP1.committedText.empty() &&
                                              afterP1.candidateVisible && !afterP1.candidates.empty();
                    Expect(hasSecondSyl,
                           "Section 23a: Selecting first syllable in 'sikfaan' advances live candidates to 'faan'");
                    if (hasSecondSyl) {
                        std::wstring secondSyl = afterP1.candidates[0];
                        KeyKeyStepResult afterP2 = fs->handleOVKey('1', 0);
                        Expect(afterP2.committedText == target3 + secondSyl && !afterP2.candidateVisible,
                               "Section 23a: Selecting final syllable auto-commits full progressive Cantonese word");
                    } else {
                        fs->clearComposition();
                    }
                } else {
                    fs->clearComposition();
                }

                // Verify inline punctuation clause (`sik,faan` + `1`) auto-commits cleanly without looping
                for (char ch : std::string("sik")) fs->handleOVKey(static_cast<uint32_t>(ch), 0);
                fs->handleOVKey(',', 0);
                KeyKeyStepResult sComma;
                for (char ch : std::string("faan")) sComma = fs->handleOVKey(static_cast<uint32_t>(ch), 0);
                if (sComma.candidateVisible && !sComma.candidates.empty()) {
                    std::wstring pickedFaan = sComma.candidates[0];
                    KeyKeyStepResult cComma = fs->handleOVKey('1', 0);
                    Expect(!cComma.candidateVisible && cComma.composingText.empty() &&
                           cComma.committedText.find(L"\uFF0C" + pickedFaan) != std::wstring::npos,
                           "Section 23a: Inline punctuation clause 'sik,faan' + '1' auto-commits cleanly without looping");
                } else {
                    Expect(false, "Section 23a: Inline punctuation clause 'sik,faan' must show live candidates");
                    fs->clearComposition();
                }
                fs->deactivate();
                cRt.checkAndReloadConfigIfNeeded(true);
            } else {
                cs->clearComposition();
            }
        }
        Expect(typeAndCommit("leuhnggo") == L"\u5169\u500B",
               "Section 23a: Yale low-register leuhnggo -> 兩個");
        // Fresh default NewYale enables lazy sounds and `@CI:` initial/mixed abbreviations out of the box
        Expect(typeAndCommit("lei") == L"\u4F60",
               "Section 23a: Fresh default NewYale maps spoken lei -> 你 out of the box");
        Expect(typeAndCommit("mgs") == L"\u5514\u8A72\u6652",
               "Section 23a: Fresh default @CI: abbreviation mgs -> 唔該晒");
        Expect(typeAndCommit("gdw") == L"\u5EE3\u6771\u8A71",
               "Section 23a: Fresh default @CI: abbreviation gdw -> 廣東話");
        Expect(typeAndCommit("gwdw") == L"\u5EE3\u6771\u8A71",
               "Section 23a: Fresh default @CI: digraph abbreviation gwdw -> 廣東話");
        Expect(typeAndCommit("jhy") == L"\u5F35\u5B78\u53CB",
               "Section 23a: Fresh default @CI: abbreviation jhy -> 張學友");
        // Yale with absent FuzzyLazySounds defaults true (`lei -> 你`), while explicit FuzzyLazySounds=false keeps lei distinct from 你
        {
            std::ofstream defaultYaleFs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            defaultYaleFs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          << "<plist version=\"1.0\"><dict>\n"
                          << "  <key>RomanizationScheme</key><string>Yale</string>\n"
                          << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("lei") == L"\u4F60",
               "Section 23a: Yale with default FuzzyLazySounds=true maps lei -> 你");
        {
            std::ofstream strictYaleFs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            strictYaleFs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                         << "<plist version=\"1.0\"><dict>\n"
                         << "  <key>RomanizationScheme</key><string>Yale</string>\n"
                         << "  <key>FuzzyLazySounds</key><string>false</string>\n"
                         << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("lei") != L"\u4F60",
               "Section 23a: Strict Yale with explicit FuzzyLazySounds=false does not map lei -> 你");
        // Explicit EnablePhonologicalAbbreviations=false with retired legacy EnableInitialAbbreviations=true still keeps @CI: OFF
        {
            std::ofstream optfs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            optfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                  << "  <key>EnablePhonologicalAbbreviations</key><string>false</string>\n"
                  << "  <key>EnableInitialAbbreviations</key><string>true</string>\n"
                  << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("lei") == L"\u4F60",
               "Section 23a: Opt-in HK lazy-sound fuzzy merger lei -> 你");
        Expect(typeAndCommit("mgs") != L"\u5514\u8A72\u6652",
               "Section 23a: Explicit OFF + legacy EnableInitialAbbreviations=true keeps mgs OFF");
        Expect(typeAndCommit("gdw") != L"\u5EE3\u6771\u8A71",
               "Section 23a: Explicit OFF + legacy EnableInitialAbbreviations=true keeps gdw OFF");
        Expect(typeAndCommit("jhy") != L"\u5F35\u5B78\u53CB",
               "Section 23a: Explicit OFF + legacy EnableInitialAbbreviations=true keeps jhy OFF");
        // Explicit EnablePhonologicalAbbreviations=true re-activates `@CI:` abbreviations
        {
            std::ofstream optOnFs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            optOnFs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                    << "  <key>EnablePhonologicalAbbreviations</key><string>true</string>\n"
                    << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("mgs") == L"\u5514\u8A72\u6652",
               "Section 23a: Opt-in experimental @CI: mgs -> 唔該晒");
        Expect(typeAndCommit("gdw") == L"\u5EE3\u6771\u8A71",
               "Section 23a: Opt-in experimental @CI: gdw -> 廣東話");
        Expect(typeAndCommit("gwdw") == L"\u5EE3\u6771\u8A71",
               "Section 23a: Opt-in experimental @CI: gwdw -> 廣東話");
        Expect(typeAndCommit("jhy") == L"\u5F35\u5B78\u53CB",
               "Section 23a: Opt-in experimental @CI: jhy -> 張學友");
        // Explicitly disable EnablePhonologicalAbbreviations=false for remaining Section 23a baseline checks
        {
            std::ofstream optResetFs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            optResetFs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       << "<plist version=\"1.0\"><dict>\n"
                       << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                       << "  <key>EnablePhonologicalAbbreviations</key><string>false</string>\n"
                       << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("daaplip") == L"\u642D\U000282E2",
               "Section 23a: HK colloquial lexicon daaplip -> 搭𨋢");
        Expect(typeAndCommit("gaaudim") == L"\u641E\u6382",
               "Section 23a: HK colloquial lexicon gaaudim -> 搞掂");
        Expect(typeAndCommit("gungheifaatchoi") == L"\u606D\u559C\u767C\u8CA1",
               "Section 23a: 4-syllable Cantonese idiom gungheifaatchoi -> 恭喜發財 (unpruned span==4)");
        Expect(typeAndCommit("abaah") == L"\u963F\u7238",
               "Section 23a: Yale low-register pinjam phrase abaah -> 阿爸 (@CP: phrase tone)");

        // Inline Ctrl+3 / Ctrl+4 Cantonese phrase save + Tab word break + Cantonese @C: exclusion restore + PhraseBridge CRUD
        for (char ch : std::string("ngohaiheunggongyan")) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult cQuick = cs->handleOVKey('3', OVKeyMask::Ctrl);
        Expect(cQuick.handled && cQuick.toolTipText.find(L"\u9999\u6E2F\u4EBA") != std::wstring::npos,
               "Section 23a: Ctrl+3 saves Cantonese phrase 香港人 inline");
        KeyKeyStepResult cQuick4 = cs->handleOVKey('4', OVKeyMask::Ctrl);
        Expect(cQuick4.handled && cQuick4.toolTipText.find(L"\u4FC2\u9999\u6E2F\u4EBA") != std::wstring::npos,
               "Section 23a: Ctrl+4 saves 4-char Cantonese phrase 係香港人 inline");
        KeyKeyStepResult cTab = cs->handleOVKey(OVKeyCode::Tab, 0);
        Expect(cTab.handled && cTab.toolTipText.empty(),
               "Section 23a: Tab inserts forced Cantonese word break silently without floating tooltip");
        cs->clearComposition();

        std::wstring cUserDb = (cantoUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
        Expect(KeyKeyPhrase_GetCount(cUserDb.c_str()) >= 2,
               "Section 23a: Inline Cantonese phrases saved in SmartMandarinUserData.db");
        Expect(KeyKeyPhrase_AddOrUpdate(cUserDb.c_str(), L"\u5514\u8A72\u6652", L"\u7CB5:m,goi,saai") == 1,
               "Section 23a: PhraseBridge accepts Cantonese reading 粵:m,goi,saai");
        Expect(KeyKeyPhrase_DeletePhrase(cUserDb.c_str(), L"\u5514\u8A72\u6652", L"\u7CB5:m,goi,saai") == 1,
               "Section 23a: PhraseBridge deletes Cantonese phrase cleanly");

        // Inline exclusion of Cantonese phrase candidate (`mgoisaai -> 唔該晒`) round-trips cleanly via `粵:m,goi,saai`
        KeyKeyStepResult mgsCand;
        for (char ch : std::string("mgoisaai")) mgsCand = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(mgsCand.candidateVisible && !mgsCand.candidates.empty() && mgsCand.candidates[0] == L"\u5514\u8A72\u6652",
               "Section 23a: mgoisaai live candidate panel highlights 唔該晒");
        // v1.0.11: Delete excludes candidates only when the Cantonese candidate panel is focused (Down+Up focuses index 0).
        cs->handleOVKey(OVKeyCode::Down, 0);
        cs->handleOVKey(OVKeyCode::Up, 0);
        KeyKeyStepResult mgsExcl = cs->handleOVKey(OVKeyCode::Delete, 0);
        Expect(mgsExcl.handled && KeyKeyPhrase_GetExclusionCount(cUserDb.c_str()) == 1,
               "Section 23a: Inline Delete excludes @C:m-goi-saai candidate 唔該晒");
        cs->clearComposition();
        {
            wchar_t exP[64] = {}, exR[64] = {};
            Expect(KeyKeyPhrase_GetExclusionRow(cUserDb.c_str(), 0, exP, 64, exR, 64) == 1 &&
                   std::wstring(exP) == L"\u5514\u8A72\u6652" && std::wstring(exR) == L"\u7CB5:m,goi,saai",
                   "Section 23a: PhraseBridge formats @C:m-goi-saai exclusion cleanly as 粵:m,goi,saai");
            Expect(KeyKeyPhrase_RemoveExclusion(cUserDb.c_str(), exP, exR) == 1 &&
                   KeyKeyPhrase_GetExclusionCount(cUserDb.c_str()) == 0,
                   "Section 23a: PhraseBridge restores @C:m-goi-saai exclusion via 粵:m,goi,saai");
        }

        // Opt in to OneKey (`) explicitly for Section 23a `y lookup check
        {
            std::ofstream pfs(cantoUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        // OneKey `y offline Cantonese lookup
        cs->handleOVKey('`', 0);
        KeyKeyStepResult okY;
        for (char ch : std::string("yheunggong")) okY = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(okY.candidateVisible && !okY.candidates.empty() && okY.candidates[0].find(L"\u9999\u6E2F") == 0,
               "Section 23a: OneKey `yheunggong lists 香港 with Yale/Jyutping metadata");
        KeyKeyStepResult okYCommit = cs->handleOVKey(OVKeyCode::Return, 0);
        Expect(okYCommit.committedText == L"\u9999\u6E2F", "Section 23a: OneKey `y commits 香港");

        // 23b. Scheme switching: Jyutping (with opt-in AllowNumericToneInput=true), SidneyLau, EduHK
        auto writeCantoScheme = [&](const std::string& scheme, bool allowNumericTones = false) {
            {
                std::ofstream ofs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>" << scheme << "</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                    << "  <key>AllowNumericToneInput</key><string>" << (allowNumericTones ? "true" : "false") << "</string>\n"
                    << "</dict></plist>\n";
            }
            cRt.checkAndReloadConfigIfNeeded(true);
        };
        writeCantoScheme("Jyutping", true);
        Expect(typeAndCommit("hoeng1gong2") == L"\u9999\u6E2F", "Section 23b: Jyutping hoeng1gong2 -> 香港 (opt-in numeric tones)");
        Expect(typeAndCommit("zhj") == L"\u5F35\u5B78\u53CB", "Section 23b: Default-ON Jyutping decodes zhj -> 張學友");
        {
            std::ofstream jpOffFs(cantoUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            jpOffFs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>Jyutping</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                    << "  <key>EnablePhonologicalAbbreviations</key><string>false</string>\n"
                    << "  <key>AllowNumericToneInput</key><string>true</string>\n"
                    << "</dict></plist>\n";
        }
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("zhj") != L"\u5F35\u5B78\u53CB", "Section 23b: Explicit EnablePhonologicalAbbreviations=false disables Jyutping zhj");
        writeCantoScheme("Jyutping", true);
        Expect(typeAndCommit("aa3baa4") == L"\u963F\u7238",
               "Section 23b: Jyutping pinjam phrase aa3baa4 -> 阿爸 (@CP: phrase tone)");

        // Retired abbreviation prefix rejected; exact-tone @CT: (`粵調:jat6`) still works cleanly
        Expect(KeyKeyPhrase_AddOrUpdate(cUserDb.c_str(), L"\u5514\u597D", L"ca:mh") == 0,
               "Section 23b: PhraseBridge rejects retired Cantonese abbreviation prefix ca:mh");
        Expect(KeyKeyPhrase_AddOrUpdate(cUserDb.c_str(), L"\u6675", L"\u7CB5\u8ABF:jat6") == 1,
               "Section 23b: PhraseBridge saves exact-tone Cantonese char 粵調:jat6 -> 晵");
        Expect(KeyKeyPhrase_AddExclusion(cUserDb.c_str(), L"\u65E5", L"\u7CB5\u8ABF:jat6") == 1,
               "Section 23b: PhraseBridge adds exact-tone exclusion 粵調:jat6 -> 日");
        cRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommit("jat6") == L"\u6675",
               "Section 23b: User-saved @CT:jat6 decodes 晵 while excluding 日");
        // Inline Delete on `@CT:jat6` user candidate `晵` must delete the exact `@CT:jat6` row so it does not return.
        KeyKeyStepResult ctCand;
        for (char ch : std::string("jat6")) ctCand = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(ctCand.candidateVisible && !ctCand.candidates.empty() && ctCand.candidates[0] == L"\u6675",
               "Section 23b: jat6 live candidate panel highlights user @CT:jat6 entry 晵");
        // v1.0.11: Focus candidate panel on index 0 before pressing Delete to remove user @CT:jat6 entry.
        cs->handleOVKey(OVKeyCode::Down, 0);
        cs->handleOVKey(OVKeyCode::Up, 0);
        KeyKeyStepResult ctDel = cs->handleOVKey(OVKeyCode::Delete, 0);
        Expect(ctDel.handled && ctDel.composingText != L"\u6675",
               "Section 23b: Inline Delete removes user @CT:jat6 entry 晵 from cache and DB");
        cs->clearComposition();
        Expect(KeyKeyPhrase_DeletePhrase(cUserDb.c_str(), L"\u6675", L"\u7CB5\u8ABF:jat6") == 0 &&
               KeyKeyPhrase_RemoveExclusion(cUserDb.c_str(), L"\u65E5", L"\u7CB5\u8ABF:jat6") == 1,
               "Section 23b: Confirmed @CT:jat6 deleted inline and cleaned up exclusion");
        cRt.checkAndReloadConfigIfNeeded(true);

        writeCantoScheme("SidneyLau");
        Expect(typeAndCommit("ngoh") == L"\u6211", "Section 23b: SidneyLau ngoh -> 我");
        Expect(typeAndCommit("heunggong") == L"\u9999\u6E2F", "Section 23b: SidneyLau heunggong -> 香港");

        writeCantoScheme("EduHK");
        Expect(typeAndCommit("koey") == L"\u4F62", "Section 23b: EduHK koey -> 佢");

        // 23c. Built-in Cangjie 5 HK, Quick 5 HK (default MRU), 5-Stroke dual keymaps, and Reverse Lookups
        Expect(cRt.setReverseLookup("ReverseLookup-Cantonese-Yale"), "Section 23c: Enable ReverseLookup-Cantonese-Yale");
        Expect(cRt.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 23c: Switch to Generic-cj5-hk-cin");
        for (char ch : std::string("hda")) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult cj5Commit = cs->handleOVKey(OVKeyCode::Space, 0);
        if (cj5Commit.candidateVisible) {
            cj5Commit = cs->handleOVKey('1', 0);
        }
        Expect(cj5Commit.committedText == L"\u9999", "Section 23c: Cangjie 5 HK hda commits 香");
        Expect(cj5Commit.toolTipText.find(L"\u8036\u9B6F\u53CD\u67E5") != std::wstring::npos &&
               cj5Commit.toolTipText.find(L"heung1") != std::wstring::npos,
               "Section 23c: ReverseLookup-Cantonese-Yale reports 耶魯反查 香 (heung1)");

        Expect(cRt.setReverseLookup("ReverseLookup-Cantonese-Jyutping"), "Section 23c: Enable ReverseLookup-Cantonese-Jyutping");
        Expect(cRt.setPrimaryInputMethod("Generic-simplex5-hk-cin"), "Section 23c: Switch to Generic-simplex5-hk-cin");
        cs->handleOVKey('h', 0);
        KeyKeyStepResult q5Open = cs->handleOVKey('a', 0);
        Expect(q5Open.candidateVisible && q5Open.candidates.size() >= 2,
               "Section 23c: Quick 5 HK ha opens multi-candidate page");
        std::wstring q5Second = q5Open.candidates[1];
        KeyKeyStepResult q5Pick2 = cs->handleOVKey('2', 0);
        Expect(q5Pick2.committedText == q5Second, "Section 23c: Quick 5 HK picks #2 candidate");
        Expect(q5Pick2.toolTipText.find(L"\u7CB5\u62FC\u53CD\u67E5") != std::wstring::npos,
               "Section 23c: ReverseLookup-Cantonese-Jyutping reports 粵拼反查");
        cs->handleOVKey('h', 0);
        KeyKeyStepResult q5Mru = cs->handleOVKey('a', 0);
        Expect(q5Mru.candidateVisible && !q5Mru.candidates.empty() && q5Mru.candidates[0] == q5Second,
               "Section 23c: Quick 5 HK default MRU puts recently chosen candidate in front");
        cs->handleOVKey(OVKeyCode::Esc, 0);

        Expect(cRt.setReverseLookup("ReverseLookup-Generic-cj5-hk-cin"), "Section 23c: Enable ReverseLookup-Generic-cj5-hk-cin");
        Expect(cRt.setPrimaryInputMethod("Generic-stroke5-cin"), "Section 23c: Switch to Generic-stroke5-cin");
        cs->handleOVKey('p', 0);
        cs->handleOVKey('n', 0);
        KeyKeyStepResult stHspnz = cs->handleOVKey(OVKeyCode::Space, 0);
        if (stHspnz.candidateVisible) stHspnz = cs->handleOVKey('1', 0);
        Expect(stHspnz.committedText == L"\u4EBA", "Section 23c: 5-Stroke hspnz pn commits 人");

        cs->handleOVKey('a', 0);
        cs->handleOVKey('d', 0);
        KeyKeyStepResult stWsadz = cs->handleOVKey(OVKeyCode::Space, 0);
        if (stWsadz.candidateVisible) stWsadz = cs->handleOVKey('1', 0);
        Expect(stWsadz.committedText == L"\u4EBA", "Section 23c: 5-Stroke Cantonese wsadz ad commits 人");
        Expect(stWsadz.toolTipText.find(L"\u5009\u9821\u4E94\u4EE3") != std::wstring::npos,
               "Section 23c: ReverseLookup-Generic-cj5-hk-cin reports 倉頡五代（香港）反查");

        cs->handleOVKey('l', 0);
        cs->handleOVKey('u', 0);
        KeyKeyStepResult stJklui = cs->handleOVKey(OVKeyCode::Space, 0);
        if (stJklui.candidateVisible) stJklui = cs->handleOVKey('1', 0);
        Expect(stJklui.committedText == L"\u4EBA", "Section 23c: 5-Stroke macOS/G6 jklui lu commits 人");

        {
            std::wstring wcComm;
            KeyKeyStepResult wcRes;
            TypeKeys(*cs, "ljkoijj", wcComm, wcRes);
            bool hasXiang = false;
            for (const auto& c : wcRes.allCandidates) {
                if (c == L"\u9999") {
                    hasXiang = true;
                    break;
                }
            }
            Expect(wcRes.composingText == L"\u4E3F\u4E00\u4E28\uFF0A\u4E5B\u4E00\u4E00" && hasXiang,
                   "Section 23c: 5-Stroke jkluio head3+o+tail3 (ljkoijj -> 丿一丨＊乛一一) surfaces 香");
            cs->handleOVKey(OVKeyCode::Esc, 0);
        }

        // 23c-gen3. Authentic Classic KeyKey Cangjie 3 (倉頡三代) & Quick 3 (速成三代):
        //           localized names, 3rd-gen decompositions, curated-base NFC deduplication,
        //           zero PUA tofu, `<head>*<tail>` paired Quick wildcard & commonness, and fixed Quick 3 order.
        {
            auto checkHasNoPua = [](const std::vector<std::wstring>& list) -> bool {
                for (const auto& s : list) {
                    for (size_t i = 0; i < s.size(); ++i) {
                        uint32_t cp = static_cast<uint32_t>(s[i]);
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size()) {
                            uint32_t lo = static_cast<uint32_t>(s[i + 1]);
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                ++i;
                            }
                        }
                        if ((cp >= 0xE000 && cp <= 0xF8FF) || (cp >= 0xF0000 && cp <= 0x10FFFF)) {
                            return false;
                        }
                    }
                }
                return true;
            };

            std::wstring cj3NameHk, q3NameHk;
            for (const auto& m : cRt.availableInputMethods()) {
                if (m.identifier == "Generic-cj-cin") cj3NameHk = m.localizedName;
                if (m.identifier == "Generic-simplex-cin") q3NameHk = m.localizedName;
            }
            Expect(cj3NameHk == L"\u5009\u9821\u4E09\u4EE3" && q3NameHk == L"\u901F\u6210\u4E09\u4EE3",
                   "Section 23c-gen3: zh_HK localized names are 倉頡三代 and 速成三代");
            {
                KeyKeyEngineRuntime enGen3Rt(dataDir, (tempUser / "Gen3EnCheck").wstring(), "en", false);
                std::wstring cj3NameEn, q3NameEn;
                for (const auto& m : enGen3Rt.availableInputMethods()) {
                    if (m.identifier == "Generic-cj-cin") cj3NameEn = m.localizedName;
                    if (m.identifier == "Generic-simplex-cin") q3NameEn = m.localizedName;
                }
                Expect(cj3NameEn == L"Cangjie 3" && q3NameEn == L"Quick 3",
                       "Section 23c-gen3: en localized names are Cangjie 3 and Quick 3");
            }

            Expect(cRt.setReverseLookup(""), "Section 23c-gen3: Clear reverse lookup before Gen 3 checks");
            Expect(cRt.setPrimaryInputMethod("Generic-cj-cin"), "Section 23c-gen3: Switch to Cangjie 3 (Generic-cj-cin)");
            auto cj3Query = [&](const std::string& code) -> KeyKeyStepResult {
                cs->clearComposition();
                for (char ch : code) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
                return cs->handleOVKey(OVKeyCode::Space, 0);
            };
            auto cj3Commit = [&](const std::string& code) -> std::wstring {
                KeyKeyStepResult r = cj3Query(code);
                if (r.candidateVisible) r = cs->handleOVKey('1', 0);
                return r.committedText;
            };

            Expect(cj3Commit("mwyl") == L"\u9762", "Section 23c-gen3: Cangjie 3 mwyl -> 面");
            {
                KeyKeyStepResult hiRes = cj3Query("hi");
                Expect(hiRes.candidateVisible && hiRes.candidates.size() >= 2 &&
                       hiRes.candidates[0] == L"\u4E48" && hiRes.candidates[1] == L"\u9B3C",
                       "Section 23c-gen3: Cangjie 3 hi -> [么, 鬼, ...] (classic 3rd-gen 鬼=hi)");
                KeyKeyStepResult hiPick2 = cs->handleOVKey('2', 0);
                Expect(hiPick2.committedText == L"\u9B3C", "Section 23c-gen3: Cangjie 3 hi #2 commits 鬼");
            }
            Expect(cj3Commit("igp") == L"\u61C9", "Section 23c-gen3: Cangjie 3 igp -> 應");
            Expect(cj3Commit("hqi") == L"\u6211", "Section 23c-gen3: Cangjie 3 hqi #1 -> 我");
            Expect(cj3Commit("zxcd") == L"\u300C", "Section 23c-gen3: Cangjie 3 zxcd -> 「");
            Expect(cj3Commit("oinr") == L"\u542B", "Section 23c-gen3: Cangjie 3 curated base oinr -> 含");

            // Single-char punctuation keys (`?`, `*`, `#`) in Cangjie 3 must commit/list punctuation, never wildcard-expand!
            cs->clearComposition();
            KeyKeyStepResult cj3Qmark = cs->handleOVKey('?', 0);
            Expect(cj3Qmark.committedText == L"\uFF1F" && !cj3Qmark.candidateVisible,
                   "Section 23c-gen3: Cangjie 3 '?' commits full-width ？ instead of wildcard expansion");
            KeyKeyStepResult cj3Star = cs->handleOVKey('*', 0);
            Expect(cj3Star.candidateVisible && !cj3Star.candidates.empty() && cj3Star.candidates[0] == L"\uFF0A",
                   "Section 23c-gen3: Cangjie 3 '*' lists punctuation [＊, †, ‡, §] instead of full-table wildcard scan");
            cs->clearComposition();
            KeyKeyStepResult cj3Hash = cs->handleOVKey('#', 0);
            Expect(cj3Hash.committedText == L"\uFF03" && !cj3Hash.candidateVisible,
                   "Section 23c-gen3: Cangjie 3 '#' commits full-width ＃ (preserved in cooker)");

            // Curated-base NFC deduplication + zero PUA tofu (`omnr` has 何 and NOT 含; `rvhqo` has no 跌; `ywgv` single 裏)
            KeyKeyStepResult omnrRes = cj3Query("omnr");
            bool omnrHasHe = (omnrRes.committedText == L"\u4F55");
            bool omnrHasHan = (omnrRes.committedText == L"\u542B");
            for (const auto& c : omnrRes.allCandidates) {
                if (c == L"\u4F55") omnrHasHe = true;
                if (c == L"\u542B") omnrHasHan = true;
            }
            Expect(omnrHasHe && !omnrHasHan && checkHasNoPua(omnrRes.allCandidates),
                   "Section 23c-gen3: Cangjie 3 omnr contains 何, excludes duplicate 含, and contains zero PUA tofu");
            cs->clearComposition();

            KeyKeyStepResult rvhqoRes = cj3Query("rvhqo");
            bool rvhqoHasDie = (rvhqoRes.committedText == L"\u8DCC");
            for (const auto& c : rvhqoRes.allCandidates) {
                if (c == L"\u8DCC") rvhqoHasDie = true;
            }
            Expect(!rvhqoHasDie, "Section 23c-gen3: Cangjie 3 rvhqo excludes CNS duplicate 跌 (curated base rmhqo wins)");
            cs->clearComposition();

            KeyKeyStepResult ywgvRes = cj3Query("ywgv");
            int liCount = (ywgvRes.committedText == L"\u88CF") ? 1 : 0;
            for (const auto& c : ywgvRes.allCandidates) {
                if (c == L"\u88CF") ++liCount;
            }
            Expect(liCount == 1, "Section 23c-gen3: Cangjie 3 ywgv contains 裏 exactly once (zero duplicate)");
            cs->clearComposition();

            // `<head>*<tail>` paired Quick wildcard (`o*f` -> 伙, 你, 係; `t*d` -> 茶 on page 1, 藥 in top 20)
            KeyKeyStepResult ofWc = cj3Query("o*f");
            Expect(ofWc.candidateVisible && ofWc.allCandidates.size() >= 3 &&
                   ofWc.allCandidates[0] == L"\u4F19" &&
                   ofWc.allCandidates[1] == L"\u4F60" &&
                   ofWc.allCandidates[2] == L"\u4FC2" &&
                   checkHasNoPua(ofWc.allCandidates),
                   "Section 23c-gen3: Cangjie 3 o*f wildcard prioritizes paired Quick 3 [伙, 你, 係]");
            cs->clearComposition();

            KeyKeyStepResult tdWc = cj3Query("t*d");
            bool tdHasChaPage1 = false;
            bool tdHasYaoTop20 = false;
            for (size_t i = 0; i < tdWc.allCandidates.size() && i < 20; ++i) {
                if (i < 9 && tdWc.allCandidates[i] == L"\u8336") tdHasChaPage1 = true;
                if (tdWc.allCandidates[i] == L"\u85E5") tdHasYaoTop20 = true;
            }
            Expect(tdWc.candidateVisible && tdHasChaPage1 && tdHasYaoTop20 && checkHasNoPua(tdWc.allCandidates),
                   "Section 23c-gen3: Cangjie 3 t*d wildcard surfaces 茶 on page 1 and 藥 within top 20 (zero truncation)");
            cs->clearComposition();

            // Quick 3 (Generic-simplex-cin): zero PUA tofu in `aa`, classic `hi` #1 == 凡, fixed order by default (`UseDynamicFrequency == false`)
            Expect(cRt.setPrimaryInputMethod("Generic-simplex-cin"), "Section 23c-gen3: Switch to Quick 3 (Generic-simplex-cin)");
            cs->handleOVKey('a', 0);
            KeyKeyStepResult q3Aa = cs->handleOVKey('a', 0);
            Expect(q3Aa.candidateVisible && !q3Aa.allCandidates.empty() && checkHasNoPua(q3Aa.allCandidates),
                   "Section 23c-gen3: Quick 3 aa contains zero Private Use Area tofu glyphs");
            cs->clearComposition();

            cs->handleOVKey('h', 0);
            KeyKeyStepResult q3Hi = cs->handleOVKey('i', 0);
            Expect(q3Hi.candidateVisible && q3Hi.candidates.size() >= 2 && q3Hi.candidates[0] == L"\u51E1",
                   "Section 23c-gen3: Quick 3 hi opens with classic OpenVanilla #1 candidate 凡");
            std::wstring q3HiSecond = q3Hi.candidates[1];
            KeyKeyStepResult q3Pick2 = cs->handleOVKey('2', 0);
            Expect(q3Pick2.committedText == q3HiSecond, "Section 23c-gen3: Quick 3 selects #2 candidate");
            cs->handleOVKey('h', 0);
            KeyKeyStepResult q3HiAgain = cs->handleOVKey('i', 0);
            Expect(q3HiAgain.candidateVisible && !q3HiAgain.candidates.empty() && q3HiAgain.candidates[0] == L"\u51E1",
                   "Section 23c-gen3: Quick 3 preserves classic fixed order by default (UseDynamicFrequency=false)");
            cs->clearComposition();
        }

        // 23c-relaxhk. Bundled Keith Li personal RelaxHK Cantonese (鬆馳耶魯, Generic-Relaxhk-cin):
        //              trilingual localized names, idle digit 1..6 passthrough, exact candidate order,
        //              Space paging, MRU promotion, lazy-sound variants, and reverse lookup.
        {
            std::wstring rhkHk, rhkCn, rhkEn;
            for (const auto& m : cRt.availableInputMethods()) {
                if (m.identifier == "Generic-Relaxhk-cin") rhkHk = m.localizedName;
            }
            {
                KeyKeyEngineRuntime cnRhkRt(dataDir, cantoUser.wstring(), "zh_CN", false);
                for (const auto& m : cnRhkRt.availableInputMethods()) {
                    if (m.identifier == "Generic-Relaxhk-cin") rhkCn = m.localizedName;
                }
                KeyKeyEngineRuntime enRhkRt(dataDir, cantoUser.wstring(), "en", false);
                for (const auto& m : enRhkRt.availableInputMethods()) {
                    if (m.identifier == "Generic-Relaxhk-cin") rhkEn = m.localizedName;
                }
            }
            Expect(rhkHk == L"\u9B06\u99B3\u8036\u9B6F" &&
                   rhkCn == L"\u677E\u9A70\u8036\u9C81" &&
                   rhkEn == L"RelaxHK",
                   "Section 23c-relaxhk: Localized names resolve cleanly (鬆馳耶魯 / 松驰耶鲁 / RelaxHK)");

            Expect(cRt.setReverseLookup("ReverseLookup-Generic-Relaxhk-cin"),
                   "Section 23c-relaxhk: Enable ReverseLookup-Generic-Relaxhk-cin");
            Expect(cRt.setPrimaryInputMethod("Generic-Relaxhk-cin"),
                   "Section 23c-relaxhk: Switch to Generic-Relaxhk-cin");

            // Idle digits 1..6 must pass through untouched despite legacy `%keyname`/`%endkey` digits
            bool idleDigitsClean = true;
            for (char d = '1'; d <= '6'; ++d) {
                KeyKeyStepResult st = cs->handleOVKey(static_cast<uint32_t>(d), 0);
                if (st.handled || st.beep || !st.composingText.empty() || !st.committedText.empty()) {
                    idleDigitsClean = false;
                }
            }
            Expect(idleDigitsClean,
                   "Section 23c-relaxhk: Idle digits 1..6 pass through untouched in RelaxHK");

            auto typeRelaxAndPick1 = [&](const std::string& keys) -> std::wstring {
                cs->clearComposition();
                for (char ch : keys) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
                KeyKeyStepResult pick = cs->handleOVKey('1', 0);
                return pick.committedText;
            };
            Expect(typeRelaxAndPick1("ngo") == L"\u6211",
                   "Section 23c-relaxhk: RelaxHK ngo + 1 commits 我 (#1 order preserved)");
            Expect(typeRelaxAndPick1("an") == L"\u9280" &&
                   typeRelaxAndPick1("oi") == L"\u5916" &&
                   typeRelaxAndPick1("booi") == L"\u80CC" &&
                   typeRelaxAndPick1("bui") == L"\u80CC" &&
                   typeRelaxAndPick1("chui") == L"\u53D6" &&
                   typeRelaxAndPick1("tsui") == L"\u53D6",
                   "Section 23c-relaxhk: Relaxed Cantonese lazy-sound variants (an/oi/booi/bui/chui/tsui) resolve cleanly");

            // Multi-page Space paging & MRU promotion on `sung` (送, 餸, 鬆, ...)
            KeyKeyStepResult sungP0;
            for (char ch : std::string("sung")) sungP0 = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
            Expect(sungP0.candidateVisible && sungP0.pageCount >= 2 &&
                   sungP0.candidates.size() >= 3 && sungP0.candidates[2] == L"\u9B06",
                   "Section 23c-relaxhk: RelaxHK sung opens multi-page candidates with 鬆 at #3");
            KeyKeyStepResult sungP1 = cs->handleOVKey(OVKeyCode::Space, 0);
            Expect(sungP1.candidateVisible && sungP1.currentPage == 1 && sungP1.committedText.empty(),
                   "Section 23c-relaxhk: Space advances RelaxHK candidate page");
            KeyKeyStepResult sungBack = cs->handleOVKey(OVKeyCode::PageUp, 0);
            Expect(sungBack.candidateVisible && sungBack.currentPage == 0,
                   "Section 23c-relaxhk: PageUp returns to page 0");
            KeyKeyStepResult sungPick3 = cs->handleOVKey('3', 0);
            Expect(sungPick3.committedText == L"\u9B06",
                   "Section 23c-relaxhk: Picking 3 commits 鬆");
            KeyKeyStepResult sungMru;
            for (char ch : std::string("sung")) sungMru = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
            Expect(sungMru.candidateVisible && !sungMru.candidates.empty() && sungMru.candidates[0] == L"\u9B06",
                   "Section 23c-relaxhk: Dynamic MRU promotes 鬆 to #1 for sung");
            cs->clearComposition();
            cRt.setReverseLookup("");
        }

        // 23c-newyale. Bundled multi-habit Hong Kong Cantonese table (新耶魯, Generic-NewYale-cin):
        //              trilingual localized names, reverse lookup, live auto-compose, Page-1 colloquial/morpheme/HK-variant rankings.
        {
            std::wstring nyHk, nyCn, nyEn;
            bool nySuppressedDefault = false;
            for (const auto& m : cRt.availableInputMethods()) {
                if (m.identifier == "Generic-NewYale-cin") {
                    nyHk = m.localizedName;
                    nySuppressedDefault = m.suppressed;
                }
            }
            {
                KeyKeyEngineRuntime cnNyRt(dataDir, cantoUser.wstring(), "zh_CN", false);
                for (const auto& m : cnNyRt.availableInputMethods()) {
                    if (m.identifier == "Generic-NewYale-cin") nyCn = m.localizedName;
                }
                KeyKeyEngineRuntime enNyRt(dataDir, cantoUser.wstring(), "en", false);
                for (const auto& m : enNyRt.availableInputMethods()) {
                    if (m.identifier == "Generic-NewYale-cin") nyEn = m.localizedName;
                }
            }
            Expect(nyHk == L"\u65B0\u8036\u9B6F\uFF08\u55AE\u5B57\u78BC\u8868\uFF09" &&
                   nyCn == L"\u65B0\u8036\u9C81\uFF08\u5355\u5B57\u7801\u8868\uFF09" &&
                   nyEn == L"NewYale (Single-Char Table)" &&
                   nySuppressedDefault,
                   "Section 23c-newyale: Localized names resolve cleanly and default-suppress Generic-NewYale-cin when absent");

            Expect(cRt.setReverseLookup("ReverseLookup-Generic-NewYale-cin"),
                   "Section 23c-newyale: Enable ReverseLookup-Generic-NewYale-cin");
            Expect(cRt.setPrimaryInputMethod("Generic-NewYale-cin"),
                   "Section 23c-newyale: Switch to Generic-NewYale-cin");

            auto page1Contains = [&](const std::string& keys, const std::wstring& target) -> bool {
                cs->clearComposition();
                KeyKeyStepResult r;
                for (char ch : keys) r = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
                if (!r.candidateVisible) return false;
                for (const auto& c : r.candidates) {
                    if (c == target) return true;
                }
                return false;
            };
            auto page1First = [&](const std::string& keys) -> std::wstring {
                cs->clearComposition();
                KeyKeyStepResult r;
                for (char ch : keys) r = cs->handleOVKey(static_cast<uint32_t>(ch), 0);
                return (r.candidateVisible && !r.candidates.empty()) ? r.candidates[0] : L"";
            };
            Expect(page1Contains("caang", L"\u6490") && page1Contains("chaang", L"\u6490"),
                   "Section 23c-newyale: caang and chaang surface 撐 on Page 1");
            Expect(page1Contains("moh", L"\u9EBC"),
                   "Section 23c-newyale: moh surfaces 麼 on Page 1");
            Expect(page1First("cong") == L"\u5E8A",
                   "Section 23c-newyale: cong surfaces 床 at #1");
            Expect(page1Contains("kwan", L"\u95DC") && page1Contains("kwan", L"\u7FA4"),
                   "Section 23c-newyale: kwan surfaces 關 and 群 on Page 1");
            Expect(page1Contains("jan", L"\u771F") && !page1Contains("jan", L"\u4EBA"),
                   "Section 23c-newyale: Generic-NewYale-cin jan puts Yale 真 on Page 1 and demotes Jyutping 人 off Page 1");
            Expect(page1First("ngo") == L"\u6211" && page1First("or") == L"\u6211" &&
                   page1First("ngoh") == L"\u6211" && page1First("ngor") == L"\u6211",
                   "Section 23c-newyale: ngo/or/ngoh/ngor equivalence surfaces 我 at #1");
            KeyKeyStepResult pickNgor = cs->handleOVKey('1', 0);
            Expect(pickNgor.committedText == L"\u6211",
                   "Section 23c-newyale: ngor + 1 commits 我");
            cs->clearComposition();

            // Verify cross-IM reverse lookup tooltip from SmartCantonese into NewYale (`我` -> `ngo` / `ngor`)
            Expect(cRt.setPrimaryInputMethod("SmartCantonese"),
                   "Section 23c-newyale: Switch to SmartCantonese for cross-IM ReverseLookup-Generic-NewYale-cin check");
            for (char ch : std::string("ngo")) cs->handleOVKey(static_cast<uint32_t>(ch), 0);
            KeyKeyStepResult revCommit = cs->handleOVKey(OVKeyCode::Return, 0);
            Expect(revCommit.committedText == L"\u6211" &&
                   revCommit.toolTipText.find(L"ngo") != std::wstring::npos,
                   "Section 23c-newyale: Cross-IM ReverseLookup-Generic-NewYale-cin emits non-empty NewYale reading tooltip");
            cs->clearComposition();
            cRt.setReverseLookup("");

            // Verify fresh SmartCantonese (no SmartCantonese.plist) defaults to NewYale multi-habit
            // with Jyutping demoted last, full multi-habit phrases, anti-split caang, moh, and all 7 benchmarks.
            std::filesystem::path nyDefaultUser = tempUser / "FreshNewYaleDefaultUser";
            std::filesystem::remove_all(nyDefaultUser, ec);
            std::filesystem::create_directories(nyDefaultUser, ec);
            {
                KeyKeyEngineRuntime nyRt(dataDir, nyDefaultUser.wstring(), "zh_HK", false);
                auto nySess = nyRt.createSession();
                Expect(static_cast<bool>(nySess),
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale session created");
                nySess->activate();
                auto typeNy = [&](const std::string& keys) -> KeyKeyStepResult {
                    nySess->clearComposition();
                    KeyKeyStepResult r;
                    for (char ch : keys) r = nySess->handleOVKey(static_cast<uint32_t>(ch), 0);
                    return r;
                };
                auto nyPage1Has = [&](const std::string& keys, const std::wstring& target) -> bool {
                    KeyKeyStepResult r = typeNy(keys);
                    if (!r.candidateVisible) return false;
                    for (size_t i = 0; i < r.candidates.size() && i < 10; ++i) {
                        if (r.candidates[i] == target) return true;
                    }
                    return false;
                };
                Expect(typeNy("orhaiheungkongyan").composingText == L"\u6211\u4FC2\u9999\u6E2F\u4EBA",
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale decodes orhaiheungkongyan -> 我係香港人");
                Expect(typeNy("janhai").composingText == L"\u771F\u4FC2",
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale decodes janhai -> 真係 (Yale before Jyutping)");
                KeyKeyStepResult nyCaang = typeNy("caang");
                Expect(nyCaang.composingText == L"\u6A59" && nyPage1Has("caang", L"\u6490"),
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale keeps caang -> 橙/撐 on Page 1 without gibberish split");
                Expect(nyPage1Has("moh", L"\u9EBC"),
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale keeps moh -> 麼 on Page 1");
                Expect(nyPage1Has("jan", L"\u771F") && !nyPage1Has("jan", L"\u4EBA"),
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale demotes Jyutping 人 off Page 1 on jan");
                Expect(nyPage1Has("kwan", L"\u95DC") && nyPage1Has("gwaan", L"\u95DC") && nyPage1Has("guan", L"\u95DC") &&
                       nyPage1Has("pak", L"\u67CF") && nyPage1Has("paak", L"\u67CF") &&
                       nyPage1Has("chi", L"\u5FD7") && nyPage1Has("ji", L"\u5FD7") && nyPage1Has("zi", L"\u5FD7") &&
                       nyPage1Has("ka", L"\u5BB6") && nyPage1Has("ga", L"\u5BB6") && nyPage1Has("gaa", L"\u5BB6") &&
                       nyPage1Has("pan", L"\u8CD3") && nyPage1Has("ban", L"\u8CD3") &&
                       nyPage1Has("kit", L"\u5091") && nyPage1Has("git", L"\u5091") &&
                       nyPage1Has("chun", L"\u4FCA") && nyPage1Has("jeun", L"\u4FCA") && nyPage1Has("jun", L"\u4FCA") && nyPage1Has("zeon", L"\u4FCA"),
                       "Section 23c-newyale: Fresh SmartCantonese default NewYale surfaces all 7 multi-habit benchmarks on Page 1");
                nySess->deactivate();
            }
            std::filesystem::remove_all(nyDefaultUser, ec);
        }

        Expect(cRt.appearanceSettings().playSoundOnTypingError,
               "Section 23d: Default ShouldPlaySoundOnTypingError is true");
        Expect(!cRt.appearanceSettings().showNotifyWindow,
               "Section 23d: Default ShouldUseNotifyWindow is false");
        Expect(cRt.appearanceSettings().showFloatingBar &&
               !cRt.appearanceSettings().floatingBarMiniMode &&
               cRt.appearanceSettings().floatingBarPosX == -1 &&
               cRt.appearanceSettings().floatingBarPosY == -1,
               "Section 23d: Default FloatingBar appearance settings (show=true, mini=false, pos=-1,-1)");
        {
            std::filesystem::path muteUser = tempUser / "MuteBeepUser";
            std::filesystem::create_directories(muteUser, ec);
            {
                std::ofstream f(muteUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>"
                  << "<key>ShouldPlaySoundOnTypingError</key><string>false</string>"
                  << "<key>ChineseConverterToggleKey</key><string></string>"
                  << "<key>ShouldUseNotifyWindow</key><string>true</string>"
                  << "<key>ShouldShowFloatingBar</key><string>false</string>"
                  << "<key>FloatingBarMiniMode</key><string>true</string>"
                  << "<key>FloatingBarPosX</key><string>420</string>"
                  << "<key>FloatingBarPosY</key><string>310</string>"
                  << "<key>UiLanguage</key><string>en</string>"
                  << "</dict></plist>\n";
            }
            KeyKeyEngineRuntime muteRt(dataDir, muteUser.wstring(), "en", false);
            Expect(muteRt.isInitialized() &&
                   !muteRt.appearanceSettings().playSoundOnTypingError &&
                   muteRt.appearanceSettings().chineseConverterToggleKey.empty() &&
                   muteRt.appearanceSettings().showNotifyWindow &&
                   !muteRt.appearanceSettings().showFloatingBar &&
                   muteRt.appearanceSettings().floatingBarMiniMode &&
                   muteRt.appearanceSettings().floatingBarPosX == 420 &&
                   muteRt.appearanceSettings().floatingBarPosY == 310,
                   "Section 23d: ShouldPlaySoundOnTypingError, disabled ChineseConverterToggleKey, NotifyWindow, and FloatingBar appearance fields round-trip cleanly");
            auto enSess = muteRt.createSession();
            enSess->activate();
            KeyKeyStepResult alphaEn = enSess->toggleAlphanumericModeWithToast();
            Expect(alphaEn.statusToastTitle.empty() && alphaEn.statusToastBody == L"English",
                   "Section 23d: Opt-in English mode toast is concise single-line pill with empty title");
            KeyKeyStepResult widthEn = enSess->toggleFullWidthModeWithToast();
            Expect(widthEn.statusToastTitle.empty() && widthEn.statusToastBody == L"Full-Width",
                   "Section 23d: Opt-in Full-Width toast is concise single-line pill with empty title");
            KeyKeyStepResult simpEn = enSess->toggleSimplifiedChineseWithToast();
            Expect(simpEn.statusToastTitle.empty() && simpEn.statusToastBody == L"Simplified Chinese",
                   "Section 23d: Opt-in Simplified toggle toast is concise single-line pill with empty title");
            enSess->deactivate();
        }

        cs->deactivate();
    }

    // 24. KeyKey Soul & Hong Kong Fidelity (CB-2..9, HNG-1..10, VFR-4) against cooked KeyKeyLexicon.klm
    {
        std::filesystem::path soulUser = tempUser / "SoulFidelityUser";
        std::filesystem::create_directories(soulUser / "DataTables" / "Generic", ec);
        // Custom .cin without %keyname + %max_keystroke + %auto_compose + %keep_key_case
        {
            std::ofstream cinF(soulUser / "DataTables" / "Generic" / "NoKeynameCase.cin", std::ios::binary);
            cinF << "%gen_inp\n%ename NoKeynameCase\n%max_keystroke 3\n%auto_compose\n%keep_key_case\n"
                 << "%chardef begin\n"
                 << "Ab \xE9\xA6\x99\xE6\xB8\xAF\n"
                 << "ab \xE5\xB0\x8F\xE5\xAF\xAB\n"
                 << "%chardef end\n";
        }
        {
            std::ofstream plist(soulUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                  << "  <key>UiLanguage</key><string>zh-HK</string>\n"
                  << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                  << "  <key>ActivatedAroundFilters</key><array>\n"
                  << "    <string>AssociatedPhrase</string>\n"
                  << "    <string>ReverseLookup-Cantonese-Yale</string>\n"
                  << "  </array>\n"
                  << "</dict></plist>\n";
        }

        KeyKeyEngineRuntime sRt(dataDir, soulUser.wstring(), "zh_HK", false);
        Expect(sRt.isInitialized(), "Section 24: Soul/HK fidelity runtime initialized");
        auto ss = sRt.createSession();
        ss->activate();

        auto typeAndCommitSoul = [&](const std::string& keys) -> std::wstring {
            ss->clearComposition();
            for (char ch : keys) {
                ss->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            KeyKeyStepResult res = ss->handleOVKey(OVKeyCode::Return, 0);
            // Dismiss any Associated Phrases panel that popped up after commit
            if (res.candidateVisible) {
                ss->handleOVKey(OVKeyCode::Esc, 0);
            }
            return res.committedText;
        };

        // 24a. CB-6a/b/c/d: HK modern 為 > 爲, YuetYam benzi normalization, BMP 嚟/俾 ahead of Ext-A
        Expect(typeAndCommitSoul("wai") == L"\u70BA", "Section 24a: Cantonese Yale wai -> modern HK 為 (not archaic 爲)");
        Expect(typeAndCommitSoul("yanwai") == L"\u56E0\u70BA", "Section 24a: Cantonese Yale yanwai -> 因為 (not 因爲)");
        Expect(typeAndCommitSoul("yiwai") == L"\u4EE5\u70BA", "Section 24a: Cantonese Yale yiwai -> 以為 (not 以爲)");
        Expect(typeAndCommitSoul("sailou") == L"\u7D30\u8DEF", "Section 24a: YuetYam benzi normalized sailou -> 細路");
        Expect(typeAndCommitSoul("yiga") == L"\u4F9D\u5BB6", "Section 24a: YuetYam benzi normalized yiga -> 依家");
        Expect(typeAndCommitSoul("ukkei") == L"\u5C4B\u4F01", "Section 24a: YuetYam benzi normalized ukkei -> 屋企");
        Expect(typeAndCommitSoul("faanukkei") == L"\u8FD4\u5C4B\u4F01", "Section 24a: YuetYam benzi normalized faanukkei -> 返屋企");
        Expect(typeAndCommitSoul("ngaak") == L"\u5443", "Section 24a: YuetYam benzi normalized ngaak -> 呃");
        Expect(typeAndCommitSoul("dim") == L"\u6382" || typeAndCommitSoul("dimqq") == L"\u6382", "Section 24a: HK colloquial dimqq -> 掂");
        Expect(typeAndCommitSoul("lai") == L"\u569F", "Section 24a: Everyday HK BMP lai -> 嚟 (ahead of Ext-A)");
        Expect(typeAndCommitSoul("bei") == L"\u4FFE", "Section 24a: Everyday HK BMP bei -> 俾 (ahead of Ext-A)");
        Expect(typeAndCommitSoul("lei") == L"\u4F60", "Section 24a: Fresh default NewYale maps spoken lei -> 你 out of the box");
        {
            std::ofstream syDef(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            syDef << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string></dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommitSoul("lei") == L"\u4F60", "Section 24a: Yale with default FuzzyLazySounds=true maps lei -> 你");
        {
            std::ofstream sy(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            sy << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string><key>FuzzyLazySounds</key><string>false</string></dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommitSoul("lei") != L"\u4F60", "Section 24a: Strict Yale with explicit FuzzyLazySounds=false keeps lei distinct from 你");
        {
            std::ofstream fz(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            fz << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string><key>FuzzyLazySounds</key><string>true</string></dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        Expect(typeAndCommitSoul("lei") == L"\u4F60", "Section 24a: Strict Yale opt-in HK lazy-sound lei -> 你 still ranks #1");
        Expect(typeAndCommitSoul("ngak") == L"\u5443", "Section 24a: Strict Yale opt-in HK lazy-sound ngak -> 呃 still resolves cleanly");
        std::filesystem::remove(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", ec);
        sRt.checkAndReloadConfigIfNeeded(true);

        // 24b. CB-5 + HNG-1 + HNG-10: Shift+Letter uppercase default, Shift+Enter raw ASCII, cursor-back Space,
        //      < / > -> 《 / 》 + punctuation Down, 4-char Reverse Lookup
        KeyKeyStepResult upH = ss->handleOVKey('H', OVKeyMask::Shift);
        Expect(upH.committedText == L"H", "Section 24b: SmartCantonese default Shift+Letter commits uppercase 'H'");
        for (char ch : std::string("heunggong")) ss->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult rawEnter = ss->handleOVKey(OVKeyCode::Return, OVKeyMask::Shift);
        Expect(rawEnter.committedText == L"heunggong", "Section 24b: SmartCantonese Shift+Enter commits raw ASCII heunggong");

        for (char ch : std::string("heunggong")) ss->handleOVKey(static_cast<uint32_t>(ch), 0);
        ss->handleOVKey(OVKeyCode::Left, 0);
        KeyKeyStepResult cbSpace = ss->handleOVKey(OVKeyCode::Space, 0);
        Expect(cbSpace.candidateVisible && !cbSpace.candidates.empty(),
               "Section 24b: SmartCantonese Left + Space opens candidate list when cursor is before end");
        ss->handleOVKey(OVKeyCode::Esc, 0);
        ss->handleOVKey(OVKeyCode::End, 0);
        KeyKeyStepResult bookOpen = ss->handleOVKey('<', OVKeyMask::Shift);
        Expect(bookOpen.composingText == L"\u9999\u6E2F\u300A", "Section 24b: SmartCantonese '<' inserts 《");
        KeyKeyStepResult punctDown = ss->handleOVKey(OVKeyCode::Down, 0);
        Expect(punctDown.candidateVisible && !punctDown.candidates.empty(),
               "Section 24b: SmartCantonese Down over punctuation literal opens alternatives");
        ss->handleOVKey(OVKeyCode::Esc, 0);
        KeyKeyStepResult bookClose = ss->handleOVKey('>', OVKeyMask::Shift);
        Expect(bookClose.composingText == L"\u9999\u6E2F\u300A\u300B", "Section 24b: SmartCantonese '>' inserts 》");
        ss->clearComposition();

        // 4-char Reverse Lookup tooltip (`恭喜發財` committed in Cangjie/Cantonese)
        // Enable Cangjie5 reverse lookup while in SmartCantonese to test 4-char idiom lookup
        Expect(sRt.setReverseLookup("ReverseLookup-Generic-cj5-hk-cin"), "Section 24b: Enable Cangjie5 reverse lookup");
        for (char ch : std::string("gungheifaatchoi")) ss->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult idiomCommit = ss->handleOVKey(OVKeyCode::Return, 0);
        if (idiomCommit.candidateVisible) ss->handleOVKey(OVKeyCode::Esc, 0);
        Expect(idiomCommit.committedText == L"\u606D\u559C\u767C\u8CA1" &&
               idiomCommit.toolTipText.find(L"\u606D\u559C\u767C\u8CA1") != std::wstring::npos,
               "Section 24b: 4-char idiom Reverse Lookup reports all 4 characters");

        // 24c. CB-4: Associated Phrases `!@#$%^&*(` keys + PageDown/PageUp paging
        ss->clearComposition();
        for (char ch : std::string("heunggong")) ss->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult assocOpen = ss->handleOVKey(OVKeyCode::Return, 0);
        Expect(assocOpen.committedText == L"\u9999\u6E2F" && assocOpen.candidateVisible &&
               !assocOpen.selectionKeys.empty() && assocOpen.selectionKeys[0] == L'!',
               "Section 24c: Associated Phrases publishes Shift+1..9 ('!@#$%^&*(') selection keys");
        if (assocOpen.pageCount >= 2) {
            KeyKeyStepResult assocP2 = ss->handleOVKey(OVKeyCode::PageDown, 0);
            Expect(assocP2.candidateVisible && assocP2.currentPage == 1,
                   "Section 24c: Associated Phrases PageDown flips to page 2 without dismissing panel");
            KeyKeyStepResult assocP1 = ss->handleOVKey(OVKeyCode::PageUp, 0);
            Expect(assocP1.candidateVisible && assocP1.currentPage == 0,
                   "Section 24c: Associated Phrases PageUp flips back to page 1");
        }
        ss->handleOVKey(OVKeyCode::Esc, 0);

        // 24d. CB-9: One-Key unlocked `·` bullets, Down lock (`1..`), Space commits root highlight
        KeyKeyStepResult okRoot = ss->handleOVKey('`', 0);
        Expect(okRoot.candidateVisible && !okRoot.selectionKeys.empty() && okRoot.selectionKeys[0] == L'\u00B7',
               "Section 24d: One-Key root uses '·' bullets before lock");
        KeyKeyStepResult okLock = ss->handleOVKey(OVKeyCode::Down, 0);
        Expect(okLock.candidateVisible && !okLock.selectionKeys.empty() && okLock.selectionKeys[0] == L'1',
               "Section 24d: One-Key Down locks menu and reveals 1..6 keys");
        ss->handleOVKey(OVKeyCode::Esc, 0);
        ss->handleOVKey('`', 0);
        KeyKeyStepResult okCommit = ss->handleOVKey(OVKeyCode::Space, 0);
        Expect(okCommit.handled && !okCommit.candidateVisible && !okCommit.committedText.empty(),
               "Section 24d: One-Key Space at root commits highlighted item directly");

        // 24e. HNG-2: SidneyLau `sh`/`ts` & EduHK `z`/bare `y`/`yut`
        auto setSoulScheme = [&](const std::string& scheme) {
            {
                std::ofstream ofs(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>" << scheme << "</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                    << "</dict></plist>\n";
            }
            sRt.checkAndReloadConfigIfNeeded(true);
        };
        auto hasCjkGlyph = [](const std::wstring& s) -> bool {
            for (wchar_t ch : s) {
                if (ch >= 0x4E00) return true;
            }
            return false;
        };
        setSoulScheme("SidneyLau");
        std::wstring slShing = typeAndCommitSoul("shing");
        std::wstring slTsin = typeAndCommitSoul("tsin");
        Expect(hasCjkGlyph(slShing) && hasCjkGlyph(slTsin),
               "Section 24e: SidneyLau sh/ts initials decode to Chinese characters (not ASCII echo)");
        setSoulScheme("EduHK");
        std::wstring eduZan = typeAndCommitSoul("zan");
        std::wstring eduYut = typeAndCommitSoul("yut");
        Expect(hasCjkGlyph(eduZan) && hasCjkGlyph(eduYut),
               "Section 24e: EduHK z alias and bare yut decode to Chinese characters");
        setSoulScheme("Yale");

        // 24f. CB-6a & VFR-4: Cangjie5 HK & Quick5 HK modern 為 > 爲 + 5-Stroke `'z'` -> `乛`
        Expect(sRt.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 24f: Switch to Generic-cj5-hk-cin");
        for (char ch : std::string("iknf")) ss->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult cjWai = ss->handleOVKey(OVKeyCode::Space, 0);
        if (cjWai.committedText.empty() && cjWai.candidateVisible) {
            Expect(!cjWai.candidates.empty() && cjWai.candidates[0] == L"\u70BA",
                   "Section 24f: Cangjie 5 HK iknf ranks modern 為 #1 ahead of archaic 爲");
            ss->handleOVKey(OVKeyCode::Esc, 0);
        } else {
            Expect(cjWai.committedText == L"\u70BA", "Section 24f: Cangjie 5 HK iknf commits modern 為");
            if (cjWai.candidateVisible) ss->handleOVKey(OVKeyCode::Esc, 0);
        }

        // CB-2 & CB-3: Generic Chinese-mode full-width punctuation + idle `?` -> `？` + open-panel punctuation auto-commit
        KeyKeyStepResult cjQmark = ss->handleOVKey('?', OVKeyMask::Shift);
        Expect(cjQmark.committedText == L"\uFF1F", "Section 24f: Cangjie 5 HK idle '?' commits full-width ？");
        KeyKeyStepResult cjBang = ss->handleOVKey('!', OVKeyMask::Shift);
        Expect(cjBang.committedText == L"\uFF01", "Section 24f: Cangjie 5 HK '!' commits full-width ！");
        KeyKeyStepResult cjLbr = ss->handleOVKey('[', 0);
        Expect(cjLbr.committedText == L"\u300C", "Section 24f: Cangjie 5 HK '[' commits 「");

        Expect(sRt.setPrimaryInputMethod("Generic-simplex5-hk-cin"), "Section 24f: Switch to Generic-simplex5-hk-cin");
        ss->handleOVKey('i', 0);
        KeyKeyStepResult q5If = ss->handleOVKey('f', 0);
        Expect(q5If.candidateVisible && !q5If.candidates.empty(), "Section 24f: Quick 5 HK 'if' opens candidates");
        auto itModern = std::find(q5If.allCandidates.begin(), q5If.allCandidates.end(), L"\u70BA");
        auto itArchaic = std::find(q5If.allCandidates.begin(), q5If.allCandidates.end(), L"\u7232");
        Expect(itModern != q5If.allCandidates.end() && (itArchaic == q5If.allCandidates.end() || itModern < itArchaic),
               "Section 24f: Quick 5 HK 'if' ranks modern 為 ahead of archaic 爲");
        if (!q5If.candidates.empty()) {
            std::wstring q5First = q5If.candidates[0];
            KeyKeyStepResult q5AutoPunct = ss->handleOVKey(',', 0);
            Expect(q5AutoPunct.committedText == q5First + L"\uFF0C" && !q5AutoPunct.candidateVisible,
                   "Section 24f: Quick 5 HK open-panel ',' auto-commits highlighted candidate + ，");
        }

        Expect(sRt.setPrimaryInputMethod("Generic-stroke5-cin"), "Section 24f: Switch to Generic-stroke5-cin");
        KeyKeyStepResult stZ = ss->handleOVKey('z', 0);
        Expect(stZ.composingText.find(L"\u4E5B") != std::wstring::npos &&
               stZ.composingText.find(L"\u30D5") == std::wstring::npos,
               "Section 24f: 5-Stroke turning stroke 'z' displays 乛 (never Katakana フ)");
        ss->clearComposition();

        // 24g. Issue #11 + CB-7, CB-8, HNG-5, HNG-6, HNG-3: Authentic OVIMGeneric idle Ctrl passthrough,
        //      phonetic IM Ctrl punctuation, Shift+MouseDown guard, CapsLock mid-Generic clean discard
        BYTE ks[256] = {};
        ks[VK_CONTROL] = 0x80;
        Expect(!ss->handleVirtualKey(VK_OEM_COMMA, 0, ks, false, true).handled &&
               !ss->handleVirtualKey(VK_OEM_COMMA, 0, ks, false, false).handled,
               "Section 24g: Idle Generic-stroke5-cin Ctrl+, passes through to host app (Issue #11)");
        BYTE ksCtrlShift[256] = {};
        ksCtrlShift[VK_CONTROL] = 0x80;
        ksCtrlShift[VK_SHIFT] = 0x80;
        Expect(!ss->handleVirtualKey(VK_OEM_2, 0, ksCtrlShift, false, true).handled &&
               !ss->handleVirtualKey(VK_OEM_2, 0, ksCtrlShift, false, false).handled,
               "Section 24g: Idle Generic-stroke5-cin Ctrl+Shift+/ passes through to host app (Issue #11)");

        Expect(sRt.setPrimaryInputMethod("SmartMandarin"), "Section 24g: Switch to SmartMandarin for CB-7 check");
        Expect(ss->handleVirtualKey(VK_OEM_COMMA, 0, ks, false, true).handled,
               "Section 24g: Idle SmartMandarin Ctrl+, is NOT passed through in Chinese mode (CB-7)");
        KeyKeyStepResult ctrlComma = ss->handleVirtualKey(VK_OEM_COMMA, 0, ks, false, false);
        Expect(ctrlComma.handled &&
               (ctrlComma.committedText == L"\uFF0C" || ctrlComma.composingText == L"\uFF0C"),
               "Section 24g: Idle SmartMandarin Ctrl+, produces full-width ， (CB-7)");
        ss->clearComposition();

        // CB-8: With opt-in Shift toggle enabled, bare Shift toggles English mode, while Shift + MouseDown must NOT toggle
        {
            std::ofstream plist(soulUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                  << "  <key>UiLanguage</key><string>zh-HK</string>\n"
                  << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                  << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                  << "  <key>ActivatedAroundFilters</key><array>\n"
                  << "    <string>AssociatedPhrase</string>\n"
                  << "    <string>ReverseLookup-Cantonese-Yale</string>\n"
                  << "  </array>\n"
                  << "</dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        std::memset(ks, 0, sizeof(ks));
        ks[VK_SHIFT] = 0x80;
        ss->handleVirtualKey(VK_SHIFT, 0, ks, false, false);
        ks[VK_SHIFT] = 0;
        ss->handleVirtualKey(VK_SHIFT, 0, ks, true, false);
        Expect(ss->isAlphanumericMode(),
               "Section 24g: Opt-in bare Shift tap toggles into English mode before CB-8 check");
        ss->setAlphanumericMode(false);
        std::memset(ks, 0, sizeof(ks));
        ks[VK_SHIFT] = 0x80;
        ss->handleVirtualKey(VK_SHIFT, 0, ks, false, false);
        ks[VK_LBUTTON] = 0x80;
        ks[VK_SHIFT] = 0;
        ss->handleVirtualKey(VK_SHIFT, 0, ks, true, false);
        Expect(!ss->isAlphanumericMode(),
               "Section 24g: Shift + VK_LBUTTON mouse click does NOT toggle Chinese/English mode (CB-8)");

        // HNG-6: CapsLock toggle while Generic radical buffered discards cleanly (never dumps raw radicals)
        std::memset(ks, 0, sizeof(ks));
        Expect(sRt.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 24g: Switch to Cangjie5 for CapsLock check");
        ss->handleOVKey('h', 0);
        ss->handleOVKey('d', 0);
        // Enable CapsLock alphanumeric mode and press VK_CAPITAL
        {
            std::ofstream plist(soulUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n"
                  << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>true</string>\n"
                  << "  <key>ToggleFullWidthWithShiftSpace</key><string>true</string>\n"
                  << "</dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        ks[VK_CAPITAL] = 0x81;
        KeyKeyStepResult capRes = ss->handleVirtualKey(VK_CAPITAL, 0, ks, false, false);
        Expect(capRes.committedText.empty() && capRes.composingText.empty() && !ss->isComposing(),
               "Section 24g: CapsLock mid-Generic discards buffered radicals cleanly without dumping 竹木");

        // HNG-5: Multi-char Full-Width commit converts ALL ASCII characters in handleVirtualKey,
        //        and Shift+Space mid-composition preserves active composition snapshot without clearing.
        Expect(sRt.setPrimaryInputMethod("SmartCantonese"), "Section 24g: Switch to SmartCantonese for multi-char Full-Width check");
        ss->setFullWidthMode(true);
        std::memset(ks, 0, sizeof(ks));
        ss->handleVirtualKey('H', 0, ks, false, false);
        ss->handleVirtualKey('K', 0, ks, false, false);
        ks[VK_SHIFT] = 0x80;
        KeyKeyStepResult shiftSpaceMid = ss->handleVirtualKey(VK_SPACE, 0, ks, false, false);
        Expect(shiftSpaceMid.handled && !shiftSpaceMid.stateChanged && !shiftSpaceMid.composingText.empty() && ss->isFullWidthMode(),
               "Section 24g: Shift+Space mid-composition is ignored while preserving non-empty composition snapshot");
        KeyKeyStepResult fwMulti = ss->handleVirtualKey(VK_RETURN, 0, ks, false, false);
        Expect(fwMulti.committedText == L"\uFF48\uFF4B",
               "Section 24g: Full-Width mode converts multi-character ASCII Shift+Enter commit hk -> ｈｋ");
        ss->setFullWidthMode(false);

        // HNG-3: Custom .cin without %keyname + %max_keystroke + %auto_compose + %keep_key_case
        Expect(sRt.setPrimaryInputMethod("Generic-NoKeynameCase-cin"),
               "Section 24g: Select custom .cin lacking %keyname");
        ss->handleOVKey('A', OVKeyMask::Shift);
        KeyKeyStepResult nkRes = ss->handleOVKey('b', 0);
        Expect(nkRes.candidateVisible && !nkRes.candidates.empty() && nkRes.candidates[0] == L"\u9999\u6E2F",
               "Section 24g: Custom .cin without %keyname synthesizes keys and honors %keep_key_case + %auto_compose");
        ss->clearComposition();

        // 24h. Tier 1 fidelity: zh-CN hyphen locale, authentic Sidney Lau `kui`/`gui`/`gooi`,
        //      SmartCantonese Shift+Enter edge cases, and punctuation candidate Delete/re-open
        {
            std::ofstream plist(soulUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                  << "  <key>UiLanguage</key><string>zh-CN</string>\n"
                  << "</dict></plist>\n";
        }
        {
            std::ofstream cantoPl(soulUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            cantoPl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>SidneyLau</string>\n"
                    << "  <key>ShiftKeyAlwaysCommitUppercaseCharacters</key><string>false</string>\n"
                    << "</dict></plist>\n";
        }
        sRt.checkAndReloadConfigIfNeeded(true);
        ss->deactivate();
        ss->activate();
        auto imsCn = sRt.availableInputMethods();
        bool foundCantoSc = false, foundTradSc = false;
        for (const auto& im : imsCn) {
            if (im.identifier == "SmartCantonese" && im.localizedName == L"\u667A\u6167\u7CA4\u8BED") foundCantoSc = true;
            if (im.identifier == "TraditionalMandarin" && im.localizedName == L"\u4F20\u7EDF\u6CE8\u97F3") foundTradSc = true;
        }
        Expect(foundCantoSc && foundTradSc,
               "Section 24h: UiLanguage='zh-CN' (hyphen) localizes SmartCantonese (智慧粤语) and TraditionalMandarin (传统注音)");

        // Authentic Sidney Lau typing: `kui` -> 佢, `gui` -> 句/居
        ss->handleOVKey('k', 0);
        ss->handleOVKey('u', 0);
        KeyKeyStepResult slKui = ss->handleOVKey('i', 0);
        Expect(slKui.composingText == L"\u4F62",
               "Section 24h: Authentic Sidney Lau `kui` decodes 佢");
        ss->clearComposition();
        ss->handleOVKey('g', 0);
        ss->handleOVKey('u', 0);
        ss->handleOVKey('i', 0);
        KeyKeyStepResult slGuiDown = ss->handleOVKey(OVKeyCode::Down, 0);
        bool hasGeoiChar = false;
        for (const auto& c : slGuiDown.candidates) {
            if (c == L"\u53E5" || c == L"\u5C45" || c == L"\u64DA") { hasGeoiChar = true; break; }
        }
        Expect(hasGeoiChar, "Section 24h: Authentic Sidney Lau `gui` surfaces geoi candidates (句/居/據)");
        ss->clearComposition();

        // Sidney Lau PhraseBridge reading auto-fill & round-trip for 句 (gui), 佢 (kui), 攰 (gooi)
        std::wstring slKlm = sRt.dataDirectory() + L"\\Databases\\KeyKeyLexicon.klm";
        wchar_t slBuf[256] = {};
        Expect(KeyKeyPhrase_GetReadingsForChar(slKlm.c_str(), L"@CANTO_SCHEME:SidneyLau:\u53E5", slBuf, 256) == 1 &&
               std::wstring(slBuf).find(L"gui") != std::wstring::npos,
               "Section 24h: Sidney Lau reading for 句 includes authentic `gui`");
        slBuf[0] = L'\0';
        Expect(KeyKeyPhrase_GetReadingsForChar(slKlm.c_str(), L"@CANTO_SCHEME:SidneyLau:\u4F62", slBuf, 256) == 1 &&
               std::wstring(slBuf).find(L"kui") != std::wstring::npos,
               "Section 24h: Sidney Lau reading for 佢 includes authentic `kui`");
        slBuf[0] = L'\0';
        Expect(KeyKeyPhrase_GetReadingsForChar(slKlm.c_str(), L"@CANTO_SCHEME:SidneyLau:\u6530", slBuf, 256) == 1 &&
               std::wstring(slBuf).find(L"gooi") != std::wstring::npos,
               "Section 24h: Sidney Lau reading for 攰 includes authentic `gooi`");

        // Shift+Letter preserves uppercase in Shift+Enter raw ASCII when ShiftKeyAlwaysCommitUppercaseCharacters=false
        ss->handleOVKey('k', 0);
        ss->handleOVKey('u', 0);
        ss->handleOVKey('i', 0);
        ss->handleOVKey('H', OVKeyMask::Shift);
        ss->handleOVKey('k', 0);
        KeyKeyStepResult slRawShiftEnter = ss->handleOVKey(OVKeyCode::Return, OVKeyMask::Shift);
        Expect(slRawShiftEnter.committedText == L"kuiHk",
               "Section 24h: SmartCantonese Shift+Enter preserves shifted uppercase H even when ShiftKeyAlwaysCommitUppercaseCharacters=false");

        // Shift+Enter while marking a phrase commits raw ASCII instead of saving phrase
        for (char c : std::string("heunggong")) ss->handleOVKey(static_cast<uint32_t>(c), 0);
        ss->handleOVKey(OVKeyCode::Left, OVKeyMask::Shift);
        KeyKeyStepResult markShiftEnter = ss->handleOVKey(OVKeyCode::Return, OVKeyMask::Shift);
        Expect(markShiftEnter.committedText == L"heunggong",
               "Section 24h: SmartCantonese Shift+Enter during Shift+Left mark commits raw ASCII");

        // Punctuation candidate Delete beeps with zero fake exclusion toast, and re-opening …… retains sibling 。
        for (char c : std::string("heung")) ss->handleOVKey(static_cast<uint32_t>(c), 0);
        ss->handleOVKey('.', 0);
        KeyKeyStepResult dotOpen = ss->handleOVKey(OVKeyCode::Down, 0);
        Expect(dotOpen.candidateVisible, "Section 24h: Down opens period punctuation alternatives");
        KeyKeyStepResult dotDel = ss->handleOVKey(OVKeyCode::Delete, 0);
        Expect(dotDel.beep && dotDel.toolTipText.empty(),
               "Section 24h: Delete on Cantonese punctuation candidate beeps without false exclusion tooltip");
        int ellipsisIdx = -1;
        for (size_t i = 0; i < dotOpen.candidates.size(); ++i) {
            if (dotOpen.candidates[i] == L"\u2026\u2026") { ellipsisIdx = static_cast<int>(i); break; }
        }
        Expect(ellipsisIdx >= 0, "Section 24h: Period candidate list includes ……");
        if (ellipsisIdx >= 0) {
            ss->handleOVKey(static_cast<uint32_t>('1' + ellipsisIdx), 0);
            KeyKeyStepResult reOpenEllipsis = ss->handleOVKey(OVKeyCode::Down, 0);
            bool hasFullStop = false;
            for (const auto& c : reOpenEllipsis.candidates) {
                if (c == L"\u3002") { hasFullStop = true; break; }
            }
            Expect(reOpenEllipsis.candidateVisible && hasFullStop,
                   "Section 24h: Re-opening Down after selecting …… retains sibling 。");
        }
        ss->clearComposition();

        ss->deactivate();
    }

    // 25. Pre-install gap closure regression tests:
    //     - Unified C++ locale predicates (en-HK/en-GB/zh-Hans/zh-SG)
    //     - Canonical ProfileList Roaming AppData under overridden USERPROFILE
    //     - Retroactive Low-IL (LW) on pre-existing root plist while DataTables remains Medium-IL (ME)
    //     - Unsignaled cross-instance module_plist hot-reload
    {
        Expect(KeyKeyEngineRuntime::IsEnglishUiLocaleTag("en") &&
               KeyKeyEngineRuntime::IsEnglishUiLocaleTag("en-HK") &&
               KeyKeyEngineRuntime::IsEnglishUiLocaleTag("en_GB") &&
               !KeyKeyEngineRuntime::IsEnglishUiLocaleTag("zh-HK"),
               "Section 25: IsEnglishUiLocaleTag normalizes en/en-HK/en_GB");
        Expect(KeyKeyEngineRuntime::IsSimplifiedChineseUiLocaleTag("zh-CN") &&
               KeyKeyEngineRuntime::IsSimplifiedChineseUiLocaleTag("zh_SG") &&
               KeyKeyEngineRuntime::IsSimplifiedChineseUiLocaleTag("zh-Hans-CN") &&
               !KeyKeyEngineRuntime::IsSimplifiedChineseUiLocaleTag("zh-HK"),
               "Section 25: IsSimplifiedChineseUiLocaleTag normalizes zh-CN/zh_SG/zh-Hans");

        // Canonical Roaming AppData remains stable even when USERPROFILE points to an isolated dir
        wchar_t prevUserProf[32768] = {};
        DWORD prevUserProfLen = GetEnvironmentVariableW(L"USERPROFILE", prevUserProf, ARRAYSIZE(prevUserProf));
        std::filesystem::path fakeProf = tempUser / "fake_userprofile_override";
        std::filesystem::create_directories(fakeProf, ec);
        SetEnvironmentVariableW(L"USERPROFILE", fakeProf.wstring().c_str());
        std::wstring canonicalRoaming = KeyKeyEngineRuntime::ResolveCanonicalRoamingAppData();
        if (prevUserProfLen > 0) {
            SetEnvironmentVariableW(L"USERPROFILE", prevUserProf);
        } else {
            SetEnvironmentVariableW(L"USERPROFILE", nullptr);
        }
        DWORD roamingAttrs = GetFileAttributesW(canonicalRoaming.c_str());
        Expect(!canonicalRoaming.empty() &&
               roamingAttrs != INVALID_FILE_ATTRIBUTES &&
               (roamingAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
               canonicalRoaming.find(L"fake_userprofile_override") == std::wstring::npos,
               "Section 25: ResolveCanonicalRoamingAppData ignores overridden USERPROFILE and resolves canonical ProfileList Roaming dir");

        // Retroactive Low-IL on pre-existing root plist & OVIMMandarinPackage files vs Medium-IL on DataTables\Generic\*.cin
        std::filesystem::path ilDir = tempUser / "RetroactiveLowIlUser";
        std::filesystem::create_directories(ilDir / "DataTables" / "Generic", ec);
        std::filesystem::create_directories(ilDir / "OVIMMandarinPackage", ec);
        std::filesystem::path preRootPlist = ilDir / "com.keykeywin.KeyKey.plist";
        std::filesystem::path preCin = ilDir / "DataTables" / "Generic" / "pre.cin";
        std::filesystem::path preMandDb = ilDir / "OVIMMandarinPackage" / "SmartMandarinUserData.db";
        {
            std::ofstream ofs1(preRootPlist, std::ios::binary);
            ofs1 << "<plist version=\"1.0\"><dict/></plist>\n";
            std::ofstream ofs2(preCin, std::ios::binary);
            ofs2 << "%gen_inp\n%ename Pre\n";
            std::ofstream ofs3(preMandDb, std::ios::binary);
            ofs3 << "stub-db";
        }
        Expect(KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(ilDir.wstring()),
               "Section 25: ConfigureUserDirectoryAppContainerAccess succeeds on pre-existing root plist, mandarin db & cin");
        auto readIntegritySddl = [](const std::filesystem::path& p) -> std::wstring {
            PSECURITY_DESCRIPTOR sd = nullptr;
            std::wstring out;
            if (GetNamedSecurityInfoW(p.c_str(), SE_FILE_OBJECT, LABEL_SECURITY_INFORMATION,
                                      nullptr, nullptr, nullptr, nullptr, &sd) == ERROR_SUCCESS && sd) {
                LPWSTR sddl = nullptr;
                if (ConvertSecurityDescriptorToStringSecurityDescriptorW(
                        sd, SDDL_REVISION_1, LABEL_SECURITY_INFORMATION, &sddl, nullptr) && sddl) {
                    out.assign(sddl);
                    LocalFree(sddl);
                }
                LocalFree(sd);
            }
            return out;
        };
        std::wstring rootIl = readIntegritySddl(preRootPlist);
        std::wstring cinIl = readIntegritySddl(preCin);
        std::wstring mandIl = readIntegritySddl(preMandDb);
        Expect(rootIl.find(L"LW") != std::wstring::npos || rootIl.find(L"S-1-16-4096") != std::wstring::npos,
               "Section 25: Pre-existing root plist retroactively receives Low Mandatory Integrity Level (LW)");
        Expect(mandIl.find(L"LW") != std::wstring::npos || mandIl.find(L"S-1-16-4096") != std::wstring::npos,
               "Section 25: Pre-existing OVIMMandarinPackage\\SmartMandarinUserData.db retroactively receives Low-IL (LW)");
        Expect(cinIl.find(L"ME") != std::wstring::npos || cinIl.find(L"S-1-16-8192") != std::wstring::npos,
               "Section 25: Pre-existing DataTables\\Generic\\pre.cin remains Medium Mandatory Integrity Level (ME)");

        // Unsignaled cross-instance module_plist hot-reload (simulating Process B after Process A reset named event)
        std::filesystem::path reloadUser = tempUser / "UnsignaledReloadUser";
        std::filesystem::create_directories(reloadUser, ec);
        std::filesystem::path cantoPlist = reloadUser / "com.keykeywin.KeyKey.SmartCantonese.plist";
        {
            std::ofstream ofs(cantoPlist, std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string></dict></plist>\n";
        }
        KeyKeyEngineRuntime rtB(dataDir, reloadUser.wstring(), "zh-HK", false);
        Expect(rtB.isInitialized(), "Section 25: Runtime B initialized for unsignaled reload check");
        auto sessB = rtB.createSession();
        sessB->activate();
        // Verify Yale 'heunggong' -> 香港 initially
        for (char ch : std::string("heunggong")) sessB->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(sessB->handleOVKey(OVKeyCode::Return, 0).committedText == L"\u9999\u6E2F",
               "Section 25: Runtime B initially types Yale heunggong -> 香港");
        // Externally switch SmartCantonese plist to Jyutping WITHOUT signaling Local\KeyKeyWinConfigReloadEvent
        {
            std::ofstream ofs(cantoPlist, std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Jyutping</string></dict></plist>\n";
        }
        Sleep(300); // > CONFIG_POLL_INTERVAL_MS (250ms)
        rtB.checkAndReloadConfigIfNeeded(false);
        for (char ch : std::string("hoenggong")) sessB->handleOVKey(static_cast<uint32_t>(ch), 0);
        Expect(sessB->handleOVKey(OVKeyCode::Return, 0).committedText == L"\u9999\u6E2F",
               "Section 25: Runtime B picks up SmartCantonese Jyutping change via unsignaled 250ms idle poll");
        sessB->deactivate();
    }

    // 26. Core KeyKey Parity (CoreKeyKeyParityV210):
    //     - OneKey disabled by default (` types literal backtick)
    //     - 10-key selection ("1234567890", '0' picks 10th candidate) & accumulated use_count frequency ranking
    //     - Caps Lock Chinese/English mode A..Z case-inversion (lowercase when Shift up, uppercase when Shift down)
    //     - Cangjie UseOverrideTable (mixedwidth / halfwidth) & CP950 BIG-5 filtering
    //     - Deduplicated 18 symbol categories + UserCannedMessages.txt (Label\tValue)
    {
        std::filesystem::path parityUser = tempUser / "CoreKeyKeyParity";
        std::filesystem::path parityGen = parityUser / "DataTables" / "Generic";
        std::filesystem::create_directories(parityGen, ec);
        {
            std::ofstream ofs(parityGen / "HK10.cin", std::ios::binary);
            ofs << "%gen_inp\n%ename HK10\n%cname HK10\n%auto_compose true\n"
                << "%keyname begin\ng g\no o\n%keyname end\n"
                << "%chardef begin\n"
                << "go \xE5\x80\x8B\ngo \xE5\x91\xA2\ngo \xE9\xAB\x98\ngo \xE6\xAD\x8C\ngo \xE5\x93\xA5\n"
                << "go \xE5\x91\x8A\ngo \xE5\xAE\xB6\ngo \xE9\x81\x8E\ngo \xE6\x9E\x9C\ngo \xE9\x8E\xAC\ngo \xE7\xB3\x95\n"
                << "%chardef end\n";
        }
        {
            std::ofstream ucm(parityUser / "UserCannedMessages.txt", std::ios::binary);
            ucm << "Office Email\tteam@keykeywin.hk\n"
                << "Plain Line\n";
        }

        KeyKeyEngineRuntime pRt(dataDir, parityUser.wstring(), "zh_HK", false);
        Expect(pRt.isInitialized(), "Section 26: CoreKeyKeyParity runtime initialized");
        Expect(pRt.appearanceSettings().oneKeyTrigger.empty(),
               "Section 26: OneKeyTriggerKey defaults to empty string (disabled)");

        auto ps = pRt.createSession();
        ps->activate();

        // Backtick must NOT trigger OneKey popup by default
        KeyKeyStepResult bt = ps->handleOVKey('`', 0);
        Expect(!bt.candidateVisible && bt.composingText.empty(),
               "Section 26: Idle backtick does not trigger OneKey popup when disabled by default");

        // Switch to HK10.cin (explicit %auto_compose true, omits %selkey and plist): live compose + 10-key 1..9,0 + '0' commits 10th item (鎬)
        Expect(pRt.setPrimaryInputMethod("Generic-HK10-cin"), "Section 26: Select HK10.cin");
        ps->handleOVKey('g', 0);
        KeyKeyStepResult goRes = ps->handleOVKey('o', 0);
        Expect(goRes.candidateVisible && goRes.candidates.size() == 10 &&
               goRes.selectionKeys.size() == 10 && goRes.selectionKeys[9] == L'0' &&
               goRes.candidates[9] == L"\u93AC" && !goRes.candidateInControl,
               "Section 26: Custom .cin with %auto_compose true uses live auto-compose + 10 keys 1..9,0 with 10th item 鎬");
        KeyKeyStepResult pickZero = ps->handleOVKey('0', 0);
        Expect(pickZero.committedText == L"\u93AC", "Section 26: Pressing '0' directly commits 10th candidate 鎬");

        // Accumulated frequency (use_count): pick 哥 2x, then 高 1x -> 哥 must stay ahead of 高!
        for (int n = 0; n < 2; ++n) {
            ps->handleOVKey('g', 0);
            KeyKeyStepResult r = ps->handleOVKey('o', 0);
            wchar_t keyForGe = 0;
            for (size_t i = 0; i < r.candidates.size(); ++i) {
                if (r.candidates[i] == L"\u54E5") { keyForGe = r.selectionKeys[i]; break; }
            }
            Expect(keyForGe != 0, "Section 26: Found selection key for 哥");
            ps->handleOVKey(static_cast<uint32_t>(keyForGe), 0);
        }
        {
            ps->handleOVKey('g', 0);
            KeyKeyStepResult r = ps->handleOVKey('o', 0);
            wchar_t keyForGao = 0;
            for (size_t i = 0; i < r.candidates.size(); ++i) {
                if (r.candidates[i] == L"\u9AD8") { keyForGao = r.selectionKeys[i]; break; }
            }
            Expect(keyForGao != 0, "Section 26: Found selection key for 高");
            ps->handleOVKey(static_cast<uint32_t>(keyForGao), 0);
        }
        ps->handleOVKey('g', 0);
        KeyKeyStepResult ranked = ps->handleOVKey('o', 0);
        Expect(ranked.candidates.size() >= 2 && ranked.candidates[0] == L"\u54E5" && ranked.candidates[1] == L"\u9AD8",
               "Section 26: Accumulated use_count ranks 哥 (2x) ahead of more-recent 高 (1x)");
        ps->clearComposition();

        // Caps Lock mode A..Z case-inversion: CapsLock ON + no Shift -> lowercase 'a'; CapsLock ON + Shift -> uppercase 'A'
        {
            std::ofstream pfs(parityUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n"
                << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>true</string>\n"
                << "</dict></plist>\n";
        }
        pRt.checkAndReloadConfigIfNeeded(true);
        BYTE ksCap[256] = {};
        ksCap[VK_CAPITAL] = 0x01; // Caps Lock toggled ON
        KeyKeyStepResult capLower = ps->handleVirtualKey('A', 0, ksCap, false, false);
        Expect(capLower.handled && capLower.committedText == L"a",
               "Section 26: CapsLock mode A..Z case-inversion emits lowercase 'a' when Shift is up");
        ksCap[VK_SHIFT] = 0x80;
        KeyKeyStepResult capUpper = ps->handleVirtualKey('A', 0, ksCap, false, false);
        Expect(capUpper.handled && capUpper.committedText == L"A",
               "Section 26: CapsLock mode A..Z case-inversion emits uppercase 'A' when Shift is down");
        ksCap[VK_SHIFT] = 0;
        KeyKeyStepResult capSync = ps->handleVirtualKey(VK_CAPITAL, 0, ksCap, false, false);
        Expect(!capSync.handled && capSync.stateChanged,
               "Section 26: VK_CAPITAL returns handled=false (OS LED) + stateChanged=true (live bar/tray sync)");

        // Cangjie UseOverrideTable (halfwidth vs fullwidth) & CP950 BIG-5 filtering
        {
            std::ofstream pfs(parityUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n"
                << "</dict></plist>\n";
            std::ofstream cjP(parityUser / "com.keykeywin.KeyKey.Generic-cj5-hk-cin.plist", std::ios::binary);
            cjP << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string>\n"
                << "  <key>UseCharactersSupportedByEncoding</key><string>BIG-5</string>\n"
                << "</dict></plist>\n";
        }
        pRt.checkAndReloadConfigIfNeeded(true);
        KeyKeyStepResult cjHalfComma = ps->handleOVKey(',', 0);
        Expect(cjHalfComma.committedText == L",",
               "Section 26: Cangjie UseOverrideTable=Punctuations-cj-halfwidth-cin commits half-width ','");

        // Deduplicated 18 symbol categories + UserCannedMessages.txt (Label\tValue)
        auto symCats = pRt.symbolCategories();
        Expect(symCats.size() == 18, "Section 26: Deduplicated symbol categories equal 18 (17 built-in + User Defined)");
        bool foundUserTxt = false;
        for (const auto& c : symCats) {
            for (size_t i = 0; i < c.items.size(); ++i) {
                if (c.items[i] == L"team@keykeywin.hk" &&
                    i < c.itemLabels.size() && c.itemLabels[i] == L"Office Email") {
                    foundUserTxt = true;
                }
            }
        }
        Expect(foundUserTxt, "Section 26: UserCannedMessages.txt Label\\tValue loaded into User Defined symbol category");

        ps->deactivate();
    }

    // 27. Non-Standard Mandarin Layout Punctuation (HanyuPinyin / Hsu / ETen26), Zero-PUA BPMF & SmartCantonese `;`
    {
        std::filesystem::path punctUser = tempUser / "MandarinPunctAndBpmfHygiene";
        std::filesystem::create_directories(punctUser, ec);

        auto writeLayoutPlists = [&](const std::string& im, const std::string& layout) {
            {
                std::ofstream pfs(punctUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>PrimaryInputMethod</key><string>" << im << "</string>\n"
                    << "</dict></plist>\n";
            }
            if (im == "SmartMandarin" || im == "TraditionalMandarin") {
                std::ofstream mfs(punctUser / ("com.keykeywin.KeyKey." + im + ".plist"), std::ios::binary);
                mfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>KeyboardLayout</key><string>" << layout << "</string>\n"
                    << "</dict></plist>\n";
            }
        };

        auto hasNoPuaTofu = [](const std::vector<std::wstring>& cands) -> bool {
            for (const auto& s : cands) {
                for (size_t i = 0; i < s.size(); ++i) {
                    uint32_t cp = s[i];
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size()) {
                        uint32_t lo = s[++i];
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    }
                    if ((cp >= 0xE000 && cp <= 0xF8FF) || (cp >= 0xF0000 && cp <= 0x10FFFF)) {
                        return false;
                    }
                }
            }
            return true;
        };

        writeLayoutPlists("SmartMandarin", "HanyuPinyin");
        KeyKeyEngineRuntime puncRt(dataDir, punctUser.wstring(), "zh_HK", false);
        Expect(puncRt.isInitialized(), "Section 27: MandarinPunctAndBpmfHygiene runtime initialized");
        auto s = puncRt.createSession();
        s->activate();

        for (const std::string& layout : std::vector<std::string>{"HanyuPinyin", "Hsu", "ETen26"}) {
            writeLayoutPlists("SmartMandarin", layout);
            puncRt.checkAndReloadConfigIfNeeded(true);
            s->clearComposition();
            KeyKeyStepResult r1 = s->handleOVKey(',', 0);
            KeyKeyStepResult r2 = s->handleOVKey('.', 0);
            KeyKeyStepResult r3 = s->handleOVKey(';', 0);
            Expect(r1.handled && r2.handled && r3.handled && r3.composingText == L"\uFF0C\u3002\uFF1B",
                   "Section 27: SmartMandarin (" + layout + ") unshifted , . ; produce Chinese ，。；");
            s->clearComposition();
        }

        // Standard layout must keep unshifted , . ; as Bopomofo phonetic keys (ㄝ ㄡ ㄤ)
        writeLayoutPlists("SmartMandarin", "Standard");
        puncRt.checkAndReloadConfigIfNeeded(true);
        s->clearComposition();
        KeyKeyStepResult stdComma = s->handleOVKey(',', 0);
        Expect(stdComma.handled && stdComma.composingText == L"\u311D",
               "Section 27: SmartMandarin (Standard) unshifted ',' stays Bopomofo ㄝ");
        s->clearComposition();
        KeyKeyStepResult stdDot = s->handleOVKey('.', 0);
        Expect(stdDot.handled && stdDot.composingText == L"\u3121",
               "Section 27: SmartMandarin (Standard) unshifted '.' stays Bopomofo ㄡ");
        s->clearComposition();
        KeyKeyStepResult stdSemi = s->handleOVKey(';', 0);
        Expect(stdSemi.handled && stdSemi.composingText == L"\u3124",
               "Section 27: SmartMandarin (Standard) unshifted ';' stays Bopomofo ㄤ");
        s->clearComposition();

        // TraditionalMandarin with HanyuPinyin / Hsu commits Chinese ，。； on unshifted , . ;
        for (const std::string& layout : std::vector<std::string>{"HanyuPinyin", "Hsu"}) {
            writeLayoutPlists("TraditionalMandarin", layout);
            puncRt.checkAndReloadConfigIfNeeded(true);
            s->clearComposition();
            KeyKeyStepResult t1 = s->handleOVKey(',', 0);
            KeyKeyStepResult t2 = s->handleOVKey('.', 0);
            KeyKeyStepResult t3 = s->handleOVKey(';', 0);
            Expect(t1.handled && t1.committedText == L"\uFF0C" &&
                   t2.handled && t2.committedText == L"\u3002" &&
                   t3.handled && t3.committedText == L"\uFF1B",
                   "Section 27: TraditionalMandarin (" + layout + ") commits Chinese ，。； on unshifted , . ;");
        }

        // TraditionalMandarin (Standard) Mandarin-bpmf-cin strips Plane-15 PUA tofu glyphs (`-` -> ㄦ)
        writeLayoutPlists("TraditionalMandarin", "Standard");
        puncRt.checkAndReloadConfigIfNeeded(true);
        s->clearComposition();
        s->handleOVKey('-', 0);
        KeyKeyStepResult erCands = s->handleOVKey(' ', 0);
        Expect(erCands.candidateVisible && !erCands.allCandidates.empty() && hasNoPuaTofu(erCands.allCandidates),
               "Section 27: TraditionalMandarin Mandarin-bpmf-cin contains zero PUA tofu glyphs for ㄦ");
        s->clearComposition();

        // SmartCantonese unshifted ';' commits Chinese ； cleanly (backing key `_punctuation_;`)
        writeLayoutPlists("SmartCantonese", "Standard");
        puncRt.checkAndReloadConfigIfNeeded(true);
        s->clearComposition();
        KeyKeyStepResult cantoSemi = s->handleOVKey(';', 0);
        Expect(cantoSemi.handled && cantoSemi.committedText == L"\uFF1B",
               "Section 27: SmartCantonese idle unshifted ';' commits Chinese ；");

        s->deactivate();
    }

    // 28. WinSpaceFastSwitchArchitecture: warm SharedInstance reuse, EvictSharedInstance KLM unmap,
    //     lazy symbolCategories, and read-only idle user DB startup
    {
        std::filesystem::path isoData = tempUser / "warm_evict_data";
        std::filesystem::path isoUser = tempUser / "warm_evict_user";
        std::filesystem::create_directories(isoData / "Databases", ec);
        std::filesystem::create_directories(isoUser, ec);

        std::filesystem::path srcKlm = std::filesystem::path(dataDir) / "Databases" / "KeyKeyLexicon.klm";
        std::filesystem::path dstKlm = isoData / "Databases" / "KeyKeyLexicon.klm";
        std::filesystem::copy_file(srcKlm, dstKlm, std::filesystem::copy_options::overwrite_existing, ec);
        Expect(!ec && std::filesystem::exists(dstKlm),
               "Section 28: Isolated KeyKeyLexicon.klm copied for warm cache and eviction verification");

        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", isoData.wstring().c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", isoUser.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        auto rt1 = KeyKeyEngineRuntime::SharedInstance();
        Expect(rt1 && rt1->isInitialized() && rt1->isMemoryMappedLexiconActive(),
               "Section 28: SharedInstance initializes isolated mmap lexicon cleanly");
        Expect(!std::filesystem::exists(isoUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db") &&
               !std::filesystem::exists(isoUser / "UserData.db"),
               "Section 28: Idle runtime startup creates neither SmartMandarinUserData.db nor UserData.db");

        auto rawPtr1 = rt1.get();
        rt1.reset(); // Release caller strong ref; process warm cache must retain runtime across idle gap.

        auto rt2 = KeyKeyEngineRuntime::SharedInstance();
        Expect(rt2 && rt2.get() == rawPtr1,
               "Section 28: Subsequent SharedInstance reuses warm cached runtime instead of cold-booting");
        auto lazyCats = rt2->symbolCategories();
        Expect(lazyCats.size() == 18,
               "Section 28: Lazy symbolCategories() loads all 18 symbol categories on demand");
        rt2.reset();

        // EvictSharedInstance must drop the warm cache and unmap dstKlm immediately for live upgrade/uninstall.
        KeyKeyEngineRuntime::EvictSharedInstance();
        std::error_code delEc;
        bool deleted = std::filesystem::remove(dstKlm, delEc);
        Expect(deleted && !delEc && !std::filesystem::exists(dstKlm),
               "Section 28: EvictSharedInstance immediately unmaps KeyKeyLexicon.klm so deletion succeeds with zero sharing violation");

        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);

        // 28b. IsUserDirectoryAppContainerConfigured detects partial subdir drift and un-labeled root files
        std::filesystem::path aclDir = tempUser / "acl_fastcheck_user";
        std::filesystem::create_directories(aclDir, ec);
        auto setLabelSddl = [](const std::wstring& path, const wchar_t* sddl) -> bool {
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
                return false;
            }
            BOOL present = FALSE;
            BOOL defaulted = FALSE;
            PACL sacl = nullptr;
            bool ok = false;
            if (GetSecurityDescriptorSacl(sd, &present, &sacl, &defaulted) && present) {
                ok = (SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                                            LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, sacl) == ERROR_SUCCESS);
            }
            LocalFree(sd);
            return ok;
        };

        Expect(!KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: Unconfigured user directory fails IsUserDirectoryAppContainerConfigured");
        Expect(KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(aclDir.wstring()),
               "Section 28b: ConfigureUserDirectoryAppContainerAccess succeeds on fresh user directory");
        Expect(KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: Fully configured user directory passes IsUserDirectoryAppContainerConfigured");

        // Drop a direct root file with Medium-IL label: fast check must detect it and repair back to Low-IL.
        std::filesystem::path restoredPlist = aclDir / "restored.plist";
        {
            std::ofstream ofs(restoredPlist, std::ios::binary);
            ofs << "<plist></plist>";
        }
        Expect(setLabelSddl(restoredPlist.wstring(), L"S:(ML;;NW;;;ME)"),
               "Section 28b: Applied Medium-IL label to newly dropped root file");
        Expect(!KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: IsUserDirectoryAppContainerConfigured detects Medium-IL direct root file");
        Expect(KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(aclDir.wstring()) &&
               KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: Repair re-labels direct root file to Low-IL and restores configured state");

        // Corrupt OVIMMandarinPackage mandatory label to Medium-IL: fast check must detect partial/stale state.
        std::filesystem::path mandDir = aclDir / "OVIMMandarinPackage";
        Expect(setLabelSddl(mandDir.wstring(), L"S:(ML;OICI;NW;;;ME)"),
               "Section 28b: Applied stale Medium-IL label to OVIMMandarinPackage");
        Expect(!KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: IsUserDirectoryAppContainerConfigured detects stale OVIMMandarinPackage label");
        Expect(KeyKeyEngineRuntime::ConfigureUserDirectoryAppContainerAccess(aclDir.wstring()) &&
               KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(aclDir.wstring()),
               "Section 28b: Repair restores OVIMMandarinPackage Low-IL and passes configured check");
    }

    // 29. Wave 1 Safety Regressions: SharedInstance no-cache-on-failure (B-04),
    //     multi-threaded probe/cache stress (B-05 + B-06#1), and CapsLock idle pass-through (B-09)
    {
        // 29a. B-04: Cold SharedInstance failure with missing KEYKEYWIN_DATA_DIR must NOT poison warm cache
        std::filesystem::path badData = tempUser / "nonexistent_data_dir_b04";
        std::filesystem::path okUser = tempUser / "b04_user";
        std::filesystem::create_directories(okUser, ec);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", badData.wstring().c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", okUser.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        auto failedRt = KeyKeyEngineRuntime::SharedInstance();
        Expect(!failedRt || !failedRt->isInitialized(),
               "Section 29a: SharedInstance fails cleanly when KEYKEYWIN_DATA_DIR is missing");
        failedRt.reset();

        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        auto recoveredRt = KeyKeyEngineRuntime::SharedInstance();
        Expect(recoveredRt && recoveredRt->isInitialized(),
               "Section 29a: Failed cold SharedInstance did not poison cache; restoring KEYKEYWIN_DATA_DIR succeeds immediately");
        recoveredRt.reset();
        KeyKeyEngineRuntime::EvictSharedInstance();

        // 29b. B-05 + B-06#1: 8-thread concurrent DirectoryIsWritable / SharedInstance / EvictSharedInstance
        std::filesystem::path stressUser = tempUser / "b05_stress_user";
        std::filesystem::create_directories(stressUser, ec);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", stressUser.wstring().c_str());

        std::atomic<int> badShared{0};
        std::atomic<int> probeFailures{0};
        std::vector<std::thread> workers;
        workers.reserve(8);
        for (int t = 0; t < 8; ++t) {
            workers.emplace_back([&, t]() {
                for (int i = 0; i < 25; ++i) {
                    if (!KeyKeyEngineRuntime::IsDirectoryWritableForTest(stressUser.wstring())) {
                        ++probeFailures;
                    }
                    auto rt = KeyKeyEngineRuntime::SharedInstance();
                    if (!rt || !rt->isInitialized()) {
                        ++badShared;
                    }
                    rt.reset();
                    if (((t + i) % 7) == 0) {
                        KeyKeyEngineRuntime::EvictSharedInstance();
                    }
                }
            });
        }
        for (auto& th : workers) {
            th.join();
        }
        KeyKeyEngineRuntime::EvictSharedInstance();
        bool leftoverProbe = false;
        for (const auto& entry : std::filesystem::directory_iterator(stressUser, ec)) {
            std::wstring name = entry.path().filename().wstring();
            if (name.rfind(L".keykey_probe_", 0) == 0) {
                leftoverProbe = true;
            }
        }
        Expect(badShared.load() == 0 && probeFailures.load() == 0 && !leftoverProbe,
               "Section 29b: 8-thread DirectoryIsWritable / SharedInstance / EvictSharedInstance stress passes with zero .keykey_probe_ leaks");

        // 29c. B-09: EnablesCapsLockAsAlphanumericModeToggle + InitialInputMode=English must derive
        //      shouldPassThroughWhenIdle() from effective isAlphanumericMode() (CapsLock LED), not stale m_alphanumericMode.
        std::filesystem::path capsUser = tempUser / "b09_caps_user";
        std::filesystem::create_directories(capsUser, ec);
        {
            std::ofstream plist(capsUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                  << "  <key>InitialInputMode</key><string>English</string>\n"
                  << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>true</string>\n"
                  << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime capsRt(dataDir, capsUser.wstring());
        const auto capsApp = capsRt.appearanceSettings();
        Expect(capsRt.isInitialized() &&
               capsApp.capsLockAlphanumeric &&
               capsApp.initialInputMode == "English",
               "Section 29c: CapsLock-toggle + InitialInputMode=English plist loaded cleanly (not ignored)");
        auto capsSess = capsRt.createSession();
        Expect(capsSess != nullptr, "Section 29c: CapsLock session created");
        if (capsSess) {
            capsSess->activate();
            const bool hostCapsOn = (GetKeyState(VK_CAPITAL) & 1) != 0;
            Expect(capsSess->isAlphanumericMode() == hostCapsOn,
                   "Section 29c: isAlphanumericMode() strictly tracks CapsLock toggle state");
            BYTE ctrlKeyState[256] = {};
            ctrlKeyState[VK_CONTROL] = 0x80;
            ctrlKeyState[VK_LCONTROL] = 0x80;
            if (hostCapsOn) {
                ctrlKeyState[VK_CAPITAL] = 0x01;
            }
            KeyKeyStepResult probeComma = capsSess->handleVirtualKey(VK_OEM_COMMA, 0, ctrlKeyState, false, true);
            Expect(probeComma.handled == !hostCapsOn,
                   "Section 29c: handleVirtualKey(Ctrl+,) pass-through matches CapsLock LED state, not stale m_alphanumericMode");
            if (!hostCapsOn) {
                KeyKeyStepResult comma = capsSess->handleVirtualKey(VK_OEM_COMMA, 0, ctrlKeyState, false, false);
                Expect(comma.handled && comma.committedText == L"\uFF0C",
                       "Section 29c: With CapsLock OFF and InitialInputMode=English, Ctrl+, emits full-width comma instead of passing through");
            }
            // Issue #11: Generic .cin tables pass idle Ctrl+, through regardless of CapsLock LED state.
            Expect(capsRt.setPrimaryInputMethod("Generic-NewYale-cin"),
                   "Section 29c: Switch to Generic-NewYale-cin");
            Expect(!capsSess->handleVirtualKey(VK_OEM_COMMA, 0, ctrlKeyState, false, true).handled &&
                   !capsSess->handleVirtualKey(VK_OEM_COMMA, 0, ctrlKeyState, false, false).handled,
                   "Section 29c: Generic-NewYale-cin passes idle Ctrl+, through regardless of CapsLock state");
            capsSess->deactivate();
        }

        // 29d. B-06#1: SharedInstance while Local\KeyKeyWin_EvictRuntimeEvent is signaled evicts previous
        //      warm instance outside cache.mutex without re-pinning the warm cache while signaled.
        {
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", okUser.wstring().c_str());
            KeyKeyEngineRuntime::EvictSharedInstance();
            auto warm1 = KeyKeyEngineRuntime::SharedInstance();
            const KeyKeyEngineRuntime* warm1Ptr = warm1.get();
            Expect(warm1 && warm1->isInitialized(), "Section 29d: Warm SharedInstance populated prior to signaled eviction");
            warm1.reset();

            std::wstring evictName29d = L"Local\\KeyKeyWin_CoreTestEvict_" + std::to_wstring(GetCurrentProcessId());
            SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", evictName29d.c_str());
            HANDLE hEvict = CreateEventW(nullptr, TRUE, TRUE, evictName29d.c_str());
            if (hEvict) {
                SetEvent(hEvict);
            }
            Expect(hEvict != nullptr, "Section 29d: Created signaled isolated eviction event");
            auto freshDuringEvict = KeyKeyEngineRuntime::SharedInstance();
            const KeyKeyEngineRuntime* freshPtr = freshDuringEvict.get();
            Expect(freshDuringEvict && freshDuringEvict->isInitialized() && freshPtr != warm1Ptr,
                   "Section 29d: SharedInstance during signaled eviction replaces warm instance outside cache.mutex");

            auto secondDuringEvict = KeyKeyEngineRuntime::SharedInstance();
            Expect(secondDuringEvict && secondDuringEvict->isInitialized() &&
                       freshDuringEvict.use_count() == 1 && secondDuringEvict.get() != freshDuringEvict.get(),
                   "Section 29d: SharedInstance refuses to pin warm cache while eviction event remains signaled");
            freshDuringEvict.reset();
            secondDuringEvict.reset();

            if (hEvict) {
                ResetEvent(hEvict);
                CloseHandle(hEvict);
            }
            SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", nullptr);
            KeyKeyEngineRuntime::EvictSharedInstance();
        }

        // 29e. Wave 2B B-01: AppContainer filesystem reload (.keykey_reload_gen) & eviction (.keykey_evict_active)
        //      markers work with ZERO Local\ named-event signaling (simulating \AppContainerNamedObjects\ isolation),
        //      and stale (>30s) .keykey_evict_active markers are ignored so eviction cannot wedge permanently.
        {
            std::filesystem::path acUser = tempUser / "wave2b_ac_markers";
            std::filesystem::create_directories(acUser, ec);
            {
                std::ofstream plist(acUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      << "<plist version=\"1.0\"><dict>\n"
                      << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                      << "  <key>Win11ThemeMode</key><string>Auto</string>\n"
                      << "</dict></plist>\n";
            }
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", acUser.wstring().c_str());
            KeyKeyEngineRuntime::EvictSharedInstance();

            auto rt = std::make_shared<KeyKeyEngineRuntime>(dataDir, acUser.wstring(), "", false);
            Expect(rt->isInitialized() && rt->appearanceSettings().themeMode == "Auto",
                   "Section 29e: Initialized runtime with Auto theme for .keykey_reload_gen test");
            // Prime throttle tick so a non-signaled checkAndReloadConfigIfNeeded(false) within <250ms would skip
            rt->checkAndReloadConfigIfNeeded(false);

            // Rewrite plist AND touch .keykey_reload_gen WITHOUT setting Local\KeyKeyWinConfigReloadEvent
            {
                std::ofstream plist(acUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      << "<plist version=\"1.0\"><dict>\n"
                      << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                      << "  <key>Win11ThemeMode</key><string>Classic</string>\n"
                      << "</dict></plist>\n";
            }
            {
                std::ofstream gen(acUser / ".keykey_reload_gen", std::ios::binary);
                gen << "999999:wave2b-ac-token-1";
            }
            rt->checkAndReloadConfigIfNeeded(false);
            Expect(rt->appearanceSettings().themeMode == "Classic",
                   "Section 29e: .keykey_reload_gen immediately reloads plist within <250ms without Local\\ event");
            rt.reset();

            // Fresh .keykey_evict_active triggers IsEvictionSignaled() & evicts SharedInstance without Local\ event
            KeyKeyEngineRuntime::EvictSharedInstance();
            auto warmAc = KeyKeyEngineRuntime::SharedInstance();
            const KeyKeyEngineRuntime* warmAcPtr = warmAc.get();
            Expect(warmAc && warmAc->isInitialized() && !KeyKeyEngineRuntime::IsEvictionSignaled(),
                   "Section 29e: Warm SharedInstance active with no eviction marker present");
            warmAc.reset();

            std::filesystem::path evictMarker = acUser / ".keykey_evict_active";
            {
                std::ofstream ev(evictMarker, std::ios::binary);
                ev << "1";
            }
            Expect(KeyKeyEngineRuntime::IsEvictionSignaled(),
                   "Section 29e: Fresh .keykey_evict_active triggers IsEvictionSignaled() without Local\\ event");
            auto afterMarker = KeyKeyEngineRuntime::SharedInstance();
            Expect(afterMarker && afterMarker->isInitialized() && afterMarker.get() != warmAcPtr,
                   "Section 29e: SharedInstance evicts warm instance on fresh .keykey_evict_active marker");
            afterMarker.reset();

            // Backdate .keykey_evict_active by 60 seconds -> must be treated as stale and ignored
            HANDLE hStale = CreateFileW(evictMarker.c_str(), FILE_WRITE_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hStale != INVALID_HANDLE_VALUE) {
                FILETIME ftNow = {};
                GetSystemTimeAsFileTime(&ftNow);
                ULARGE_INTEGER uli = {};
                uli.LowPart = ftNow.dwLowDateTime;
                uli.HighPart = ftNow.dwHighDateTime;
                uli.QuadPart -= 60ULL * 10000000ULL;
                FILETIME ftOld = {uli.LowPart, uli.HighPart};
                SetFileTime(hStale, nullptr, nullptr, &ftOld);
                CloseHandle(hStale);
            }
            Expect(!KeyKeyEngineRuntime::IsEvictionSignaled(),
                   "Section 29e: Stale (>30s) .keykey_evict_active marker is ignored so warm cache never wedges");
            std::filesystem::remove(evictMarker, ec);

            // Per-runtime permanent retirement marker (<moduleDir>\.keykey_evicted):
            // requires passing HMODULE (g_hInstance) and works with zero Local\ event or .keykey_evict_active.
            wchar_t selfExeBuf[MAX_PATH] = {};
            DWORD selfExeLen = GetModuleFileNameW(nullptr, selfExeBuf, MAX_PATH);
            std::filesystem::path runtimeDllSrc = (selfExeLen > 0 && selfExeLen < MAX_PATH)
                ? (std::filesystem::path(selfExeBuf).parent_path() / kKeyKeyTsfDllName)
                : std::filesystem::path();
            std::error_code dllEc;
            const bool runtimeDllFound =
                !runtimeDllSrc.empty() && std::filesystem::exists(runtimeDllSrc, dllEc) && !dllEc;
            Expect(runtimeDllFound,
                   std::string("Section 29e: Located adjacent ") + kKeyKeyTsfDllName +
                       " for <moduleDir>\\.keykey_evicted test");
            std::filesystem::path retiredDir = tempUser / "wave2b_retired_runtime";
            std::error_code retiredDirEc;
            std::filesystem::create_directories(retiredDir, retiredDirEc);
            std::filesystem::path retiredDll = retiredDir / kKeyKeyTsfDllName;
            std::error_code copyDllEc;
            const bool dllCopied = runtimeDllFound && !retiredDirEc &&
                std::filesystem::copy_file(
                    runtimeDllSrc, retiredDll, std::filesystem::copy_options::overwrite_existing, copyDllEc) &&
                !copyDllEc;
            Expect(dllCopied,
                   std::string("Section 29e: Copied ") + kKeyKeyTsfDllName +
                       " into isolated retired runtime directory" +
                       (copyDllEc ? (" (" + copyDllEc.message() + ")") : ""));
            HMODULE hRetiredMod = dllCopied ? LoadLibraryW(retiredDll.c_str()) : nullptr;
            const DWORD loadErr = hRetiredMod ? ERROR_SUCCESS : GetLastError();
            Expect(hRetiredMod != nullptr,
                   std::string("Section 29e: Loaded isolated runtime DLL copy for <moduleDir>\\.keykey_evicted verification") +
                       (hRetiredMod ? "" : (" (GetLastError=" + std::to_string(loadErr) + ")")));
            if (hRetiredMod) {
                Expect(!KeyKeyEngineRuntime::IsEvictionSignaled(hRetiredMod),
                       "Section 29e: IsEvictionSignaled(hModule) is false before <moduleDir>\\.keykey_evicted exists");
                auto warmBeforeRetire = KeyKeyEngineRuntime::SharedInstance(hRetiredMod);
                Expect(warmBeforeRetire && warmBeforeRetire->isInitialized(),
                       "Section 29e: Warm SharedInstance populated prior to <moduleDir>\\.keykey_evicted");
                {
                    std::ofstream retiredMarker(retiredDir / ".keykey_evicted", std::ios::binary);
                    retiredMarker << "retired";
                }
                Expect(!KeyKeyEngineRuntime::IsEvictionSignaled(nullptr),
                       "Section 29e: IsEvictionSignaled(nullptr) ignores <moduleDir>\\.keykey_evicted (proving g_hInstance is required)");
                Expect(KeyKeyEngineRuntime::IsEvictionSignaled(hRetiredMod),
                       "Section 29e: IsEvictionSignaled(hModule) detects <moduleDir>\\.keykey_evicted without Local\\ event");
                auto afterRetiredMarker = KeyKeyEngineRuntime::SharedInstance(hRetiredMod);
                Expect(afterRetiredMarker && afterRetiredMarker->isInitialized() &&
                           warmBeforeRetire.use_count() == 1 && afterRetiredMarker.get() != warmBeforeRetire.get(),
                       "Section 29e: SharedInstance(hModule) evicts warm cache on <moduleDir>\\.keykey_evicted");
                auto secondAfterRetired = KeyKeyEngineRuntime::SharedInstance(hRetiredMod);
                Expect(secondAfterRetired && secondAfterRetired->isInitialized() &&
                           afterRetiredMarker.use_count() == 1 && secondAfterRetired.get() != afterRetiredMarker.get(),
                       "Section 29e: SharedInstance(hModule) refuses to re-pin warm cache once <moduleDir>\\.keykey_evicted is present");
                secondAfterRetired.reset();
                afterRetiredMarker.reset();
                warmBeforeRetire.reset();
                FreeLibrary(hRetiredMod);
            }
            KeyKeyEngineRuntime::EvictSharedInstance();
        }

        // 29f. Wave 3 B-20 & B-22: AppContainer subfile ACL self-healing in DataTables\Generic &
        //      OVIMMandarinPackage, plus UTF-16 surrogate-safe PhraseBridge CopyWideString truncation.
        {
            std::filesystem::path b20User = tempUser / "wave3_b20_subfile";
            Expect(KeyKeyEngineRuntime::EnsureDirectoryAppContainerAccessible(b20User.wstring()),
                   "Section 29f: Initialized AppContainer ACLs on b20User");
            Expect(KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(b20User.wstring()),
                   "Section 29f: Freshly configured b20User reports configured=true");

            auto stripAppContainerDacl = [](const std::filesystem::path& filePath) -> bool {
                PSECURITY_DESCRIPTOR sd = nullptr;
                // Protected DACL granting Everyone FullControl while explicitly omitting S-1-15-2-1.
                if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                        L"D:P(A;;FA;;;WD)", SDDL_REVISION_1, &sd, nullptr) || !sd) {
                    return false;
                }
                BOOL daclPresent = FALSE;
                BOOL daclDefaulted = FALSE;
                PACL pDacl = nullptr;
                bool ok = false;
                if (GetSecurityDescriptorDacl(sd, &daclPresent, &pDacl, &daclDefaulted) && daclPresent) {
                    std::wstring p = filePath.wstring();
                    DWORD rc = SetNamedSecurityInfoW(
                        &p[0], SE_FILE_OBJECT,
                        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                        nullptr, nullptr, pDacl, nullptr);
                    ok = (rc == ERROR_SUCCESS);
                }
                LocalFree(sd);
                return ok;
            };

            std::filesystem::path droppedCin = b20User / "DataTables" / "Generic" / "manual_drop.cin";
            {
                std::ofstream f(droppedCin, std::ios::binary);
                f << "%gen_inp\n";
            }
            Expect(stripAppContainerDacl(droppedCin),
                   "Section 29f: Stripped S-1-15-2-1 from manually dropped DataTables\\Generic\\.cin");
            Expect(!KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(b20User.wstring()),
                   "Section 29f: IsUserDirectoryAppContainerConfigured detects unconfigured subfile in DataTables\\Generic (B-20)");
            Expect(KeyKeyEngineRuntime::EnsureDirectoryAppContainerAccessible(b20User.wstring()) &&
                       KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(b20User.wstring()),
                   "Section 29f: EnsureDirectoryAppContainerAccessible heals DataTables\\Generic subfile cleanly");

            std::filesystem::path droppedMand = b20User / "OVIMMandarinPackage" / "legacy.db";
            {
                std::ofstream f(droppedMand, std::ios::binary);
                f << "legacy";
            }
            Expect(stripAppContainerDacl(droppedMand),
                   "Section 29f: Stripped S-1-15-2-1 from manually dropped OVIMMandarinPackage subfile");
            Expect(!KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(b20User.wstring()),
                   "Section 29f: IsUserDirectoryAppContainerConfigured detects unconfigured subfile in OVIMMandarinPackage (B-20)");
            Expect(KeyKeyEngineRuntime::EnsureDirectoryAppContainerAccessible(b20User.wstring()) &&
                       KeyKeyEngineRuntime::IsUserDirectoryAppContainerConfigured(b20User.wstring()),
                   "Section 29f: EnsureDirectoryAppContainerAccessible heals OVIMMandarinPackage subfile cleanly");

            // B-22: Surrogate-safe CopyWideString on HKSCS Plane-2 glyph 𨋢 (U+282E2 = \uD860\uDEE2)
            std::filesystem::path b22Db = tempUser / "wave3_b22_surrogate.db";
            const std::wstring plane2Phrase = L"\u642D\U000282E2"; // 搭𨋢 (3 UTF-16 code units)
            Expect(KeyKeyPhrase_AddOrUpdate(b22Db.c_str(), plane2Phrase.c_str(), L"\u7CB5:daap,lip") != 0,
                   "Section 29f: Inserted HKSCS Plane-2 phrase 搭𨋢 into user phrase DB");
            wchar_t truncBuf[3] = {L'X', L'X', L'X'};
            wchar_t readBuf[64] = {};
            Expect(KeyKeyPhrase_GetRow(b22Db.c_str(), 0, truncBuf, 3, readBuf, 64) != 0 &&
                       std::wstring(truncBuf) == L"\u642D",
                   "Section 29f: CopyWideString(cap=3) backs off before high surrogate 0xD860 instead of splitting 𨋢 (B-22)");
            wchar_t fullBuf[4] = {};
            Expect(KeyKeyPhrase_GetRow(b22Db.c_str(), 0, fullBuf, 4, readBuf, 64) != 0 &&
                       std::wstring(fullBuf) == plane2Phrase,
                   "Section 29f: CopyWideString(cap=4) preserves complete Plane-2 surrogate pair 搭𨋢");

            // Section 29g: Bulk O(N) KeyKeyPhrase_GetAll / KeyKeyPhrase_FreeBuffer parity & error handling
            unsigned char* bulkPtr = nullptr;
            int bulkLen = 0;
            Expect(KeyKeyPhrase_GetAll(nullptr, &bulkPtr, &bulkLen) == -1 && bulkPtr == nullptr && bulkLen == 0,
                   "Section 29g: KeyKeyPhrase_GetAll rejects null path with -1");
            Expect(KeyKeyPhrase_GetAll(L"", &bulkPtr, &bulkLen) == -1 && bulkPtr == nullptr && bulkLen == 0,
                   "Section 29g: KeyKeyPhrase_GetAll rejects empty path with -1");

            std::filesystem::path missingBulkDb = tempUser / "bulk_missing.db";
            Expect(KeyKeyPhrase_GetAll(missingBulkDb.c_str(), &bulkPtr, &bulkLen) == 0 && bulkPtr == nullptr && bulkLen == 0,
                   "Section 29g: KeyKeyPhrase_GetAll returns 0 for missing DB");

            std::filesystem::path emptyBulkDb = tempUser / "bulk_empty.db";
            {
                sqlite3* rawDb = nullptr;
                int rc = sqlite3_open_v2(KeyKeyEngineRuntime::WideToUtf8(emptyBulkDb.wstring()).c_str(),
                                         &rawDb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
                Expect(rc == SQLITE_OK && rawDb != nullptr, "Section 29g: Created empty SQLite DB fixture");
                if (rawDb) sqlite3_close(rawDb);
            }
            Expect(KeyKeyPhrase_GetAll(emptyBulkDb.c_str(), &bulkPtr, &bulkLen) == 0 && bulkPtr == nullptr && bulkLen == 0,
                   "Section 29g: KeyKeyPhrase_GetAll returns 0 for empty DB without user_unigrams table");

            std::filesystem::path bulkDb = tempUser / "bulk_multi.db";
            Expect(KeyKeyPhrase_AddOrUpdate(bulkDb.c_str(), L"\u771F\u4FC2", L"\u7CB5:zan,hai") != 0 &&
                       KeyKeyPhrase_AddOrUpdate(bulkDb.c_str(), L"\u4F60\u597D", L"\u310B\u3127\u02C7,\u310F\u3120\u02C7") != 0 &&
                       KeyKeyPhrase_AddOrUpdate(bulkDb.c_str(), plane2Phrase.c_str(), L"\u7CB5:daap,lip") != 0,
                   "Section 29g: Seeded Cantonese, Bopomofo, and Plane-2 HKSCS rows");
            int expectedCount = KeyKeyPhrase_GetCount(bulkDb.c_str());
            int bulkCount = KeyKeyPhrase_GetAll(bulkDb.c_str(), &bulkPtr, &bulkLen);
            bool bulkMatched = (bulkCount == expectedCount && bulkCount == 3 && bulkPtr != nullptr && bulkLen > 0);
            if (bulkMatched) {
                size_t pos = 0;
                const size_t totalBytes = static_cast<size_t>(bulkLen);
                for (int i = 0; i < bulkCount; ++i) {
                    if (totalBytes - pos < 4) { bulkMatched = false; break; }
                    uint32_t pLen = 0;
                    std::memcpy(&pLen, bulkPtr + pos, 4);
                    pos += 4;
                    if (pLen > totalBytes - pos) { bulkMatched = false; break; }
                    std::wstring gotPhrase = KeyKeyEngineRuntime::Utf8ToWide(
                        std::string(reinterpret_cast<const char*>(bulkPtr + pos), pLen));
                    pos += pLen;
                    if (totalBytes - pos < 4) { bulkMatched = false; break; }
                    uint32_t rLen = 0;
                    std::memcpy(&rLen, bulkPtr + pos, 4);
                    pos += 4;
                    if (rLen > totalBytes - pos) { bulkMatched = false; break; }
                    std::wstring gotReading = KeyKeyEngineRuntime::Utf8ToWide(
                        std::string(reinterpret_cast<const char*>(bulkPtr + pos), rLen));
                    pos += rLen;

                    wchar_t expP[64] = {};
                    wchar_t expR[128] = {};
                    if (KeyKeyPhrase_GetRow(bulkDb.c_str(), i, expP, 64, expR, 128) != 1 ||
                        gotPhrase != expP || gotReading != expR) {
                        bulkMatched = false;
                        break;
                    }
                }
                if (pos != totalBytes) bulkMatched = false;
            }
            KeyKeyPhrase_FreeBuffer(bulkPtr);
            bulkPtr = nullptr;
            Expect(bulkMatched,
                   "Section 29g: KeyKeyPhrase_GetAll matches KeyKeyPhrase_GetCount/GetRow 1-to-1 including Plane-2 surrogate pair");

            std::filesystem::path corruptBulkDb = tempUser / "bulk_corrupt.db";
            {
                std::ofstream cf(corruptBulkDb, std::ios::binary);
                cf << "not a sqlite file at all";
            }
            Expect(KeyKeyPhrase_GetAll(corruptBulkDb.c_str(), &bulkPtr, &bulkLen) == -1 && bulkPtr == nullptr && bulkLen == 0,
                   "Section 29g: KeyKeyPhrase_GetAll returns -1 for corrupt DB");
        }

        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // Section 30: Original Yahoo! KeyKey 1.1.2528 CJ3 digit/numpad & handleVirtualKey testOnly parity
    {
        std::filesystem::path cj3User = tempUser / "cj3_yahoo_parity";
        std::filesystem::create_directories(cj3User, ec);
        {
            std::ofstream ofs(cj3User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj-cin</string>\n"
                << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime cj3Rt(dataDir, cj3User.wstring(), "zh_HK", false);
        auto cj3Sess = cj3Rt.createSession();
        cj3Sess->activate();

        BYTE plain[256] = {};
        BYTE ctrl[256] = {};
        ctrl[VK_CONTROL] = 0x80;

        // Idle Half-Width top-row digits, Numpad digits, and Ctrl+0/Ctrl+1 must return handled=false in testOnly and handle
        bool idleCj3Clean = true;
        for (UINT vk = '0'; vk <= '9'; ++vk) {
            if (cj3Sess->handleVirtualKey(vk, 0, plain, false, true).handled ||
                cj3Sess->handleVirtualKey(vk, 0, plain, false, false).handled) {
                idleCj3Clean = false;
            }
        }
        for (UINT vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk) {
            if (cj3Sess->handleVirtualKey(vk, 0, plain, false, true).handled ||
                cj3Sess->handleVirtualKey(vk, 0, plain, false, false).handled) {
                idleCj3Clean = false;
            }
        }
        if (cj3Sess->handleVirtualKey('0', 0, ctrl, false, true).handled ||
            cj3Sess->handleVirtualKey('1', 0, ctrl, false, true).handled) {
            idleCj3Clean = false;
        }
        Expect(idleCj3Clean,
               "Section 30: CJ3 idle Half-Width digits, Numpad digits, and Ctrl+0/Ctrl+1 pass through (handled=false) in testOnly and handle");

        // In CJ5 HK (which lacks '-'/'/' in %keyname), '-' and '/' also pass through in testOnly and handle
        Expect(cj3Rt.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 30: Switch to Generic-cj5-hk-cin");
        Expect(!cj3Sess->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, true).handled &&
               !cj3Sess->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, false).handled &&
               !cj3Sess->handleVirtualKey(VK_OEM_2, 0, plain, false, true).handled &&
               !cj3Sess->handleVirtualKey(VK_OEM_2, 0, plain, false, false).handled,
               "Section 30: CJ5 HK idle unhandled '-' and '/' pass through in testOnly and handle");
        Expect(cj3Rt.setPrimaryInputMethod("Generic-cj-cin"), "Section 30: Switch back to Generic-cj-cin");

        // Full-Width Chinese CJ3 commits full-width digits (U+FF10..FF19) and symbols
        cj3Sess->setFullWidthMode(true);
        std::wstring fwDigits;
        for (UINT vk : {UINT('2'), UINT('0'), UINT('2'), UINT('6')}) {
            Expect(cj3Sess->handleVirtualKey(vk, 0, plain, false, true).handled,
                   "Section 30: Full-Width CJ3 idle digit claims testOnly=true");
            KeyKeyStepResult r = cj3Sess->handleVirtualKey(vk, 0, plain, false, false);
            if (r.handled) fwDigits += r.committedText;
        }
        Expect(fwDigits == L"\uFF12\uFF10\uFF12\uFF16",
               "Section 30: Full-Width CJ3 commits ２０２６ for idle digits 2026");
        KeyKeyStepResult fwNp7 = cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, false);
        Expect(fwNp7.handled && fwNp7.committedText == L"\uFF17",
               "Section 30: Full-Width CJ3 commits ７ for idle Numpad 7");
        // In Generic-cj-cin, '-' is in %keyname/%endkey, whereas Numpad '-' (VK_SUBTRACT, MOD_NUMLOCK)
        // is declined by the .cin processor and converted via the Full-Width fallback.
        Expect(cj3Sess->handleVirtualKey(VK_SUBTRACT, 0, plain, false, true).handled,
               "Section 30: Full-Width CJ3 idle Numpad '-' claims testOnly=true");
        KeyKeyStepResult fwNpMinus = cj3Sess->handleVirtualKey(VK_SUBTRACT, 0, plain, false, false);
        Expect(fwNpMinus.handled && fwNpMinus.committedText == L"\uFF0D",
               "Section 30: Full-Width CJ3 commits － for idle Numpad '-'");
        // In Generic-cj5-hk-cin (where '-' is absent from %keyname), VK_OEM_MINUS also commits － via fallback.
        Expect(cj3Rt.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 30: Switch to CJ5 HK for Full-Width '-'");
        Expect(cj3Sess->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, true).handled,
               "Section 30: Full-Width CJ5 HK idle '-' claims testOnly=true");
        KeyKeyStepResult fwCj5Minus = cj3Sess->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, false);
        Expect(fwCj5Minus.handled && fwCj5Minus.committedText == L"\uFF0D",
               "Section 30: Full-Width CJ5 HK commits － for idle '-'");
        Expect(cj3Rt.setPrimaryInputMethod("Generic-cj-cin"), "Section 30: Switch back to CJ3 after Full-Width '-'");
        cj3Sess->setFullWidthMode(false);

        // Buffered 'a' (日, 2 entries: 日/曰 in cj-ext.cin) + top-row '3': strictly beeps, commits nothing,
        // keeps 日; Space opens [日, 曰] candidate popup and '1' commits 日.
        cj3Sess->handleVirtualKey('A', 0, plain, false, false);
        Expect(cj3Sess->handleVirtualKey('3', 0, plain, false, true).handled,
               "Section 30: CJ3 buffered 'a' + top-row '3' claims testOnly=true");
        KeyKeyStepResult bufTop3 = cj3Sess->handleVirtualKey('3', 0, plain, false, false);
        Expect(bufTop3.handled && bufTop3.beep && bufTop3.committedText.empty() && bufTop3.composingText == L"\u65E5",
               "Section 30: CJ3 buffered 'a' + top-row '3' beeps, commits nothing, and preserves 日");
        KeyKeyStepResult openRi = cj3Sess->handleVirtualKey(VK_SPACE, 0, plain, false, false);
        Expect(openRi.handled && openRi.candidateVisible && !openRi.candidates.empty() &&
               openRi.candidates[0] == L"\u65E5",
               "Section 30: CJ3 Space after buffered beep opens candidate popup starting with preserved 日");
        KeyKeyStepResult commitRi = cj3Sess->handleVirtualKey('1', 0, plain, false, false);
        Expect(commitRi.handled && commitRi.committedText == L"\u65E5",
               "Section 30: CJ3 selecting '1' after Space commits preserved 日");

        // Single-candidate 'm' (一) + top-row '3': beeps, preserves 一; Space commits 一 directly.
        cj3Sess->handleVirtualKey('M', 0, plain, false, false);
        KeyKeyStepResult bufMTop3 = cj3Sess->handleVirtualKey('3', 0, plain, false, false);
        Expect(bufMTop3.handled && bufMTop3.beep && bufMTop3.committedText.empty() && bufMTop3.composingText == L"\u4E00",
               "Section 30: CJ3 buffered 'm' + top-row '3' beeps, commits nothing, and preserves 一");
        KeyKeyStepResult commitYi = cj3Sess->handleVirtualKey(VK_SPACE, 0, plain, false, false);
        Expect(commitYi.handled && commitYi.committedText == L"\u4E00",
               "Section 30: CJ3 Space after single-candidate 'm' beep commits 一 directly");

        // Buffered 'a' (日) + physical Numpad 7: discards 日 without beeping and commits L"7"
        cj3Sess->handleVirtualKey('A', 0, plain, false, false);
        Expect(cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, true).handled,
               "Section 30: CJ3 buffered 'a' + VK_NUMPAD7 claims testOnly=true");
        KeyKeyStepResult bufNp7 = cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, false);
        Expect(bufNp7.handled && !bufNp7.beep && bufNp7.committedText == L"7" && bufNp7.composingText.empty(),
               "Section 30: CJ3 buffered 'a' + VK_NUMPAD7 discards 日 without beep and commits 7");

        // Authentic Yahoo! KeyKey 1.1.2528 parity (Issue #11):
        // Phonetic IMs (SmartMandarin, TraditionalMandarin, SmartCantonese) map idle Ctrl+? (Ctrl+Shift+/) -> ？
        // and pass idle Ctrl+/ through, while Generic .cin tables pass ALL idle Ctrl+punctuation shortcuts through
        // (matching OVIMGeneric.cpp:372) and beep without committing when buffered.
        BYTE ctrlShift[256] = {};
        ctrlShift[VK_CONTROL] = 0x80;
        ctrlShift[VK_SHIFT] = 0x80;
        BYTE shiftOnly[256] = {};
        shiftOnly[VK_SHIFT] = 0x80;
        for (const std::string& im : {"SmartMandarin", "TraditionalMandarin", "SmartCantonese"}) {
            Expect(cj3Rt.setPrimaryInputMethod(im), "Section 30: Switch to " + im + " for Ctrl+? / Ctrl+/ check");
            cj3Sess->clearComposition();
            KeyKeyStepResult qTest = cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrlShift, false, true);
            KeyKeyStepResult qAct = cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrlShift, false, false);
            std::wstring qOut = qAct.committedText;
            if (im == "SmartMandarin" && qOut.empty()) {
                qOut = qAct.composingText;
                KeyKeyStepResult qRet = cj3Sess->handleVirtualKey(VK_RETURN, 0, plain, false, false);
                Expect(qRet.committedText == L"\uFF1F", "Section 30: SmartMandarin Ctrl+? commits ？ on Return");
            }
            Expect(qTest.handled && qAct.handled && qOut == L"\uFF1F",
                   "Section 30: " + im + " idle Ctrl+? claims testOnly and produces ？");
            Expect(!cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrl, false, true).handled &&
                   !cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrl, false, false).handled,
                   "Section 30: " + im + " idle Ctrl+/ passes through in testOnly and handle");
        }
        for (const std::string& im : {"Generic-cj-cin", "Generic-cj5-hk-cin", "Generic-NewYale-cin", "Generic-Relaxhk-cin", "Generic-stroke5-cin"}) {
            Expect(cj3Rt.setPrimaryInputMethod(im), "Section 30: Switch to " + im + " for Issue #11 idle Ctrl passthrough check");
            cj3Sess->clearComposition();
            Expect(!cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrlShift, false, true).handled &&
                   !cj3Sess->handleVirtualKey(VK_OEM_2, 0, ctrlShift, false, false).handled,
                   "Section 30: " + im + " idle Ctrl+Shift+/ passes through in testOnly and handle");
            for (UINT vk : {static_cast<UINT>(VK_OEM_2), static_cast<UINT>(VK_OEM_COMMA),
                            static_cast<UINT>(VK_OEM_PERIOD), static_cast<UINT>(VK_OEM_4),
                            static_cast<UINT>(VK_OEM_6)}) {
                Expect(!cj3Sess->handleVirtualKey(vk, 0, ctrl, false, true).handled &&
                       !cj3Sess->handleVirtualKey(vk, 0, ctrl, false, false).handled,
                       "Section 30: " + im + " idle Ctrl+vk(" + std::to_string(vk) + ") passes through");
            }
        }
        Expect(cj3Rt.setPrimaryInputMethod("Generic-cj-cin"), "Section 30: Switch to Generic-cj-cin for buffered Ctrl check");
        cj3Sess->clearComposition();
        cj3Sess->handleVirtualKey('A', 0, plain, false, false);
        KeyKeyStepResult bufCtrlComma = cj3Sess->handleVirtualKey(VK_OEM_COMMA, 0, ctrl, false, false);
        Expect(bufCtrlComma.handled && bufCtrlComma.beep &&
               bufCtrlComma.committedText.empty() && !bufCtrlComma.composingText.empty(),
               "Section 30: Generic-cj-cin buffered Ctrl+, beeps and preserves composing buffer");
        cj3Sess->clearComposition();

        // TraditionalMandarin: idle Ctrl+0 opens _punctuation_list (>= 200 items) and Shift+A commits L"a"
        Expect(cj3Rt.setPrimaryInputMethod("TraditionalMandarin"), "Section 30: Switch to TraditionalMandarin");
        cj3Sess->clearComposition();
        Expect(cj3Sess->handleVirtualKey('0', 0, ctrl, false, true).handled,
               "Section 30: TraditionalMandarin idle Ctrl+0 claims testOnly=true");
        KeyKeyStepResult tmPunct = cj3Sess->handleVirtualKey('0', 0, ctrl, false, false);
        Expect(tmPunct.handled && tmPunct.candidateVisible && tmPunct.allCandidates.size() >= 200,
               "Section 30: TraditionalMandarin idle Ctrl+0 opens _punctuation_list (>= 200 candidates)");
        cj3Sess->handleVirtualKey(VK_ESCAPE, 0, plain, false, false);
        Expect(cj3Sess->handleVirtualKey('A', 0, shiftOnly, false, true).handled,
               "Section 30: TraditionalMandarin idle Shift+A claims testOnly=true");
        KeyKeyStepResult tmShiftA = cj3Sess->handleVirtualKey('A', 0, shiftOnly, false, false);
        Expect(tmShiftA.handled && tmShiftA.committedText == L"a",
               "Section 30: TraditionalMandarin idle Shift+A commits lowercase 'a'");

        // SmartCantonese & SmartMandarin (HanyuPinyin): idle Half-Width '2' and VK_NUMPAD7 pass through,
        // while Chinese Full-Width mode claims testOnly and commits ２ and ７.
        {
            std::ofstream smPl(cj3User / "com.keykeywin.KeyKey.SmartMandarin.plist", std::ios::binary);
            smPl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 << "<plist version=\"1.0\"><dict><key>KeyboardLayout</key><string>HanyuPinyin</string></dict></plist>\n";
        }
        cj3Rt.checkAndReloadConfigIfNeeded(true);
        for (const std::string& im : {"SmartCantonese", "SmartMandarin"}) {
            Expect(cj3Rt.setPrimaryInputMethod(im), "Section 30: Switch to " + im + " for idle Half/Full-Width check");
            cj3Sess->clearComposition();
            cj3Sess->setFullWidthMode(false);
            Expect(!cj3Sess->handleVirtualKey('2', 0, plain, false, true).handled &&
                   !cj3Sess->handleVirtualKey('2', 0, plain, false, false).handled &&
                   !cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, true).handled &&
                   !cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, false).handled,
                   "Section 30: " + im + " idle Half-Width '2' and VK_NUMPAD7 pass through");
            cj3Sess->setFullWidthMode(true);
            Expect(cj3Sess->handleVirtualKey('2', 0, plain, false, true).handled,
                   "Section 30: " + im + " idle Full-Width '2' claims testOnly=true");
            KeyKeyStepResult fw2 = cj3Sess->handleVirtualKey('2', 0, plain, false, false);
            Expect(cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, true).handled,
                   "Section 30: " + im + " idle Full-Width VK_NUMPAD7 claims testOnly=true");
            KeyKeyStepResult fw7 = cj3Sess->handleVirtualKey(VK_NUMPAD7, 0, plain, false, false);
            Expect(fw2.handled && fw2.committedText == L"\uFF12" &&
                   fw7.handled && fw7.committedText == L"\uFF17",
                   "Section 30: " + im + " idle Full-Width '2' and VK_NUMPAD7 commit ２ and ７");
            cj3Sess->setFullWidthMode(false);
        }

        cj3Sess->deactivate();
    }

    // 31. v1.0.11 Yahoo! KeyKey parity: custom .cin ComposeWhileTyping=false default, custom Cangjie Space commit,
    //     SmartCantonese keimo -> 奇摩 & unfocused Delete beep, cooked KeyKeyLexicon.klm mo/moh, and untouched Relaxhk.cin.
    {
        std::filesystem::path p11User = tempUser / "ParityV1011";
        std::filesystem::path p11Gen = p11User / "DataTables" / "Generic";
        std::filesystem::create_directories(p11Gen, ec);
        {
            std::ofstream ofs(p11Gen / "plain_custom.cin", std::ios::binary);
            ofs << "%gen_inp\n%ename PlainCustom\n%cname Plain\n%keyname begin\na a\nb b\n%keyname end\n%chardef begin\nab \xE7\x94\xB2\nab \xE4\xB9\x99\n%chardef end\n";
        }
        {
            std::ofstream ofs(p11Gen / "custom_cangjie.cin", std::ios::binary);
            ofs << "%gen_inp\n%ename CustomCangjie\n%cname \xE5\x80\x8B\xE4\xBA\xBA\xE5\x80\x89\xE9\xA0\xA1\n%keyname begin\na \xE6\x97\xA5\nb \xE6\x9C\x88\n%keyname end\n%chardef begin\na \xE6\x97\xA5\nab \xE7\x94\xB2\nab \xE4\xB9\x99\n%chardef end\n";
        }
        KeyKeyEngineRuntime p11Rt(dataDir, p11User.wstring(), "zh_HK", false);
        Expect(p11Rt.isInitialized(), "Section 31: v1.0.11 parity runtime initialized");
        auto s11 = p11Rt.createSession();
        s11->activate();

        // Plain custom .cin defaults ComposeWhileTyping=false
        Expect(p11Rt.setPrimaryInputMethod("Generic-plain_custom-cin"), "Section 31: select plain_custom.cin");
        s11->handleOVKey('a', 0);
        KeyKeyStepResult plainB = s11->handleOVKey('b', 0);
        Expect(!plainB.candidateVisible, "Section 31: custom .cin without %auto_compose defaults ComposeWhileTyping=false");
        Expect(s11->handleOVKey(OVKeyCode::Space, 0).candidateVisible, "Section 31: Space opens candidate panel");
        s11->handleOVKey(OVKeyCode::Esc, 0);

        // Custom Cangjie .cin commits #1 on 2nd Space for 1-page duplicates
        Expect(p11Rt.setPrimaryInputMethod("Generic-custom_cangjie-cin"), "Section 31: select custom_cangjie.cin");
        s11->handleOVKey('a', 0);
        s11->handleOVKey('b', 0);
        KeyKeyStepResult cjOpen = s11->handleOVKey(OVKeyCode::Space, 0);
        KeyKeyStepResult cjCommit = s11->handleOVKey(OVKeyCode::Space, 0);
        Expect(cjOpen.candidateVisible && cjCommit.committedText == L"\u7532",
               "Section 31: custom Cangjie .cin commits Candidate #1 (甲) on 2nd Space for 1-page duplicate list");

        // Relaxhk.cin (user's personal table) remains untouched: `mo` starts with 無 (/mou/) and does NOT include 麼,
        // while `moh` includes 麼 (U+9EBC).
        if (p11Rt.setPrimaryInputMethod("Generic-Relaxhk-cin")) {
            s11->clearComposition();
            KeyKeyStepResult rhkMo;
            for (char ch : std::string("mo")) rhkMo = s11->handleOVKey(static_cast<uint32_t>(ch), 0);
            bool rhkMoStartsWu = !rhkMo.allCandidates.empty() && rhkMo.allCandidates[0] == L"\u7121";
            bool rhkMoHasMe = std::find(rhkMo.allCandidates.begin(), rhkMo.allCandidates.end(), L"\u9EBC") != rhkMo.allCandidates.end();
            Expect(rhkMoStartsWu && !rhkMoHasMe, "Section 31: Untouched RelaxHK `mo` starts with 無 and excludes 麼");
            KeyKeyStepResult rhkMoh = s11->handleOVKey('h', 0);
            bool rhkMohHas = std::find(rhkMoh.allCandidates.begin(), rhkMoh.allCandidates.end(), L"\u9EBC") != rhkMoh.allCandidates.end();
            Expect(rhkMohHas, "Section 31: Untouched RelaxHK `moh` includes 麼");
            s11->clearComposition();
        }

        // SmartCantonese keimo -> 奇摩, unfocused Delete beep, and cooked lexicon mo/moh Page-1 麼
        Expect(p11Rt.setPrimaryInputMethod("SmartCantonese"), "Section 31: select SmartCantonese");
        s11->clearComposition();
        for (char ch : std::string("keimo")) s11->handleOVKey(static_cast<uint32_t>(ch), 0);
        KeyKeyStepResult uDel = s11->handleOVKey(OVKeyCode::Delete, 0);
        Expect(uDel.handled && uDel.beep && uDel.toolTipText.empty(),
               "Section 31: SmartCantonese unfocused Delete at end beeps without excluding candidate");
        s11->handleOVKey(OVKeyCode::Home, 0);
        KeyKeyStepResult kFoc = s11->handleOVKey(OVKeyCode::Down, 0);
        int keiIdx = -1;
        for (size_t i = 0; i < kFoc.candidates.size(); ++i) {
            if (kFoc.candidates[i] == L"\u5947") { keiIdx = static_cast<int>(i); break; }
        }
        if (keiIdx >= 0) {
            KeyKeyStepResult afterKei = s11->handleOVKey(static_cast<uint32_t>('1' + keiIdx), 0);
            int moIdx = -1;
            for (size_t i = 0; i < afterKei.candidates.size(); ++i) {
                if (afterKei.candidates[i] == L"\u6469") { moIdx = static_cast<int>(i); break; }
            }
            Expect(afterKei.candidateVisible && moIdx >= 0,
                   "Section 31: Selecting 奇 mid-buffer advances cursor and shows 摩");
            if (moIdx >= 0) {
                KeyKeyStepResult kDone = s11->handleOVKey(static_cast<uint32_t>('1' + moIdx), 0);
                Expect(kDone.committedText == L"\u5947\u6469", "Section 31: Selecting 摩 commits 奇摩");
            }
        }
        s11->clearComposition();

        // Full-corpus cooked lexicon check (when full YuetYam+Rime corpus > 100K unigrams is present)
        if (p11Rt.unigramCount() > 100000) {
            // Default SmartCantonese (NewYale): `moh` matches NewYale.cin with 麼 at #5 (< 6) alongside 磨/魔/摩.
            KeyKeyStepResult nyMoh;
            for (char ch : std::string("moh")) nyMoh = s11->handleOVKey(static_cast<uint32_t>(ch), 0);
            auto nyMohIt = std::find(nyMoh.candidates.begin(), nyMoh.candidates.end(), L"\u9EBC");
            bool nyHasMo1 = std::find(nyMoh.candidates.begin(), nyMoh.candidates.end(), L"\u78E8") != nyMoh.candidates.end();
            bool nyHasMo2 = std::find(nyMoh.candidates.begin(), nyMoh.candidates.end(), L"\u9B54") != nyMoh.candidates.end();
            bool nyHasMo3 = std::find(nyMoh.candidates.begin(), nyMoh.candidates.end(), L"\u6469") != nyMoh.candidates.end();
            Expect(nyMohIt != nyMoh.candidates.end() && (nyMohIt - nyMoh.candidates.begin()) < 6 &&
                   nyHasMo1 && nyHasMo2 && nyHasMo3,
                   "Section 31: Cooked default NewYale `moh` puts 麼 in top 6 and 磨/魔/摩/麼 on Page 1");
            s11->clearComposition();

            // Explicit Yale scheme: `mo` is solely /mo/ (puts 麼 in top 6) and `moh` keeps 磨/魔/摩/麼 on Page 1.
            {
                std::ofstream yPlist(p11User / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                yPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       << "<plist version=\"1.0\"><dict><key>RomanizationScheme</key><string>Yale</string></dict></plist>\n";
            }
            p11Rt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult yMo;
            for (char ch : std::string("mo")) yMo = s11->handleOVKey(static_cast<uint32_t>(ch), 0);
            auto yMoIt = std::find(yMo.candidates.begin(), yMo.candidates.end(), L"\u9EBC");
            Expect(yMoIt != yMo.candidates.end() && (yMoIt - yMo.candidates.begin()) < 6,
                   "Section 31: Cooked SmartCantonese Yale `mo` puts 麼 in top 6 of Page 1");
            KeyKeyStepResult yMoh = s11->handleOVKey('h', 0);
            bool hasMo1 = std::find(yMoh.candidates.begin(), yMoh.candidates.end(), L"\u78E8") != yMoh.candidates.end();
            bool hasMo2 = std::find(yMoh.candidates.begin(), yMoh.candidates.end(), L"\u9B54") != yMoh.candidates.end();
            bool hasMo3 = std::find(yMoh.candidates.begin(), yMoh.candidates.end(), L"\u6469") != yMoh.candidates.end();
            bool hasMo4 = std::find(yMoh.candidates.begin(), yMoh.candidates.end(), L"\u9EBC") != yMoh.candidates.end();
            Expect(hasMo1 && hasMo2 && hasMo3 && hasMo4,
                   "Section 31: Cooked Yale `moh` puts 磨/魔/摩/麼 on Page 1");
            s11->clearComposition();
            std::filesystem::remove(p11User / "com.keykeywin.KeyKey.SmartCantonese.plist", ec);
            p11Rt.checkAndReloadConfigIfNeeded(true);
        }
        s11->deactivate();
    }

    // 32. SmartCantonese Gboard / Rime alignment: fuzzy syllable integrity, 4-tier DAG,
    //     trailing partial-syllable prediction, FFI candidateHeader, default Space next-page,
    //     and untouched personal Relaxhk.cin.
    {
        std::filesystem::path grUser = tempUser / "SmartCantoGboardRime";
        std::filesystem::create_directories(grUser, ec);
        auto writeCantoScheme = [&](const std::string& scheme, bool fuzzy, int enableAbbrev = -1) {
            std::ofstream ofs(grUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>RomanizationScheme</key><string>" << scheme << "</string>\n"
                << "  <key>FuzzyLazySounds</key><string>" << (fuzzy ? "true" : "false") << "</string>\n";
            if (enableAbbrev >= 0) {
                ofs << "  <key>EnablePhonologicalAbbreviations</key><string>" << (enableAbbrev ? "true" : "false") << "</string>\n";
            }
            ofs << "</dict></plist>\n";
        };
        writeCantoScheme("Yale", true);
        KeyKeyEngineRuntime grRt(dataDir, grUser.wstring(), "zh_HK", false);
        Expect(grRt.isInitialized(), "Section 32: Gboard/Rime alignment runtime initialized");
        Expect(grRt.setPrimaryInputMethod("SmartCantonese"), "Section 32: select SmartCantonese");
        auto s32 = grRt.createSession();
        s32->activate();

        auto typeKeys = [&](const std::string& seq) -> KeyKeyStepResult {
            s32->clearComposition();
            KeyKeyStepResult last;
            for (char ch : seq) {
                last = s32->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
            }
            return last;
        };
        auto hasInTop = [](const std::vector<std::wstring>& cands, const std::wstring& target, size_t n) -> bool {
            const size_t lim = (std::min)(cands.size(), n);
            for (size_t i = 0; i < lim; ++i) {
                if (cands[i] == target) return true;
            }
            return false;
        };
        auto countCodePoints = [](const std::wstring& s) -> size_t {
            size_t count = 0;
            for (size_t i = 0; i < s.size(); ++i) {
                ++count;
                if (s[i] >= 0xD800 && s[i] <= 0xDBFF && i + 1 < s.size() &&
                    s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
                    ++i;
                }
            }
            return count;
        };

        if (grRt.unigramCount() > 100000) {
            for (const std::string& scheme : {"Yale", "Jyutping", "SidneyLau", "EduHK"}) {
                writeCantoScheme(scheme, true);
                grRt.checkAndReloadConfigIfNeeded(true);
                for (const std::string& inp : {"mo", "moh"}) {
                    KeyKeyStepResult r = typeKeys(inp);
                    Expect(r.composingText != L"\u5514\u6211",
                           "Section 32: " + scheme + " `" + inp + "` with fuzzy never hijacks to 唔我");
                    Expect(hasInTop(r.candidates, L"\u9EBC", 10),
                           "Section 32: " + scheme + " `" + inp + "` with fuzzy keeps 麼 in Page 1");
                }
            }

            writeCantoScheme("Jyutping", true);
            grRt.checkAndReloadConfigIfNeeded(true);
            for (const std::string& syl : {"haang", "cong", "jaang"}) {
                KeyKeyStepResult r = typeKeys(syl);
                Expect(countCodePoints(r.composingText) == 1 &&
                       r.composingText != L"\u4E0B\u5348" &&
                       r.composingText != L"\u932F\u8AA4" &&
                       r.composingText != L"\u4E5F\u5514",
                       "Section 32: Jyutping fuzzy `" + syl + "` stays 1-character");
            }
            KeyKeyStepResult rHaangApos = typeKeys("haa'ng");
            Expect(rHaangApos.composingText == L"\u4E0B\u5348" || hasInTop(rHaangApos.candidates, L"\u4E0B\u5348", 5),
                   "Section 32: Explicit `haa'ng` surfaces 下午");
            KeyKeyStepResult rMaam = typeKeys("maam");
            Expect(rMaam.composingText == L"\u5514\u5571" || hasInTop(rMaam.candidates, L"\u5514\u5571", 5),
                   "Section 32: Unattested lazy `maam` surfaces 唔啱");
            KeyKeyStepResult rNeih = typeKeys("neih");
            Expect(rNeih.composingText == L"\u4F60\u597D" || hasInTop(rNeih.candidates, L"\u4F60\u597D", 5),
                   "Section 32: Jyutping trailing-prefix `neih` surfaces 你好");
            for (const std::string& hk : {"hoengg", "heungg"}) {
                KeyKeyStepResult rHk = typeKeys(hk);
                Expect(rHk.composingText == L"\u9999\u6E2F" || hasInTop(rHk.candidates, L"\u9999\u6E2F", 5),
                       "Section 32: Jyutping trailing-prefix `" + hk + "` surfaces 香港");
            }
            KeyKeyStepResult rMgs = typeKeys("mgs");
            Expect(rMgs.composingText == L"\u5514\u8A72\u6652",
                   "Section 32: Default-ON Jyutping decodes `mgs` -> 唔該晒");
            writeCantoScheme("Jyutping", true, 0);
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rMgsOff = typeKeys("mgs");
            Expect(rMgsOff.composingText != L"\u5514\u8A72\u6652",
                   "Section 32: Explicit-OFF Jyutping disables `mgs`");
            writeCantoScheme("Jyutping", true);
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rNoh = typeKeys("noh");
            Expect(rNoh.composingText != L"\u5357\u6FB3\u9109" &&
                   (rNoh.candidates.empty() || rNoh.candidates[0] != L"\u5357\u6FB3\u9109"),
                   "Section 32: Phonetic `noh` is not hijacked to 南澳鄉");

            // Default Yale scheme (fuzzy=true) parity for all quoted cross-habit/prefix cases
            writeCantoScheme("Yale", true);
            grRt.checkAndReloadConfigIfNeeded(true);
            for (const std::string& syl : {"cong", "caang"}) {
                KeyKeyStepResult r = typeKeys(syl);
                Expect(countCodePoints(r.composingText) == 1 && r.composingText != L"\u932F\u8AA4",
                       "Section 32: Yale fuzzy `" + syl + "` stays 1-character");
            }
            KeyKeyStepResult rYaleCoNg = typeKeys("co'ng");
            Expect(rYaleCoNg.composingText == L"\u932F\u8AA4" || hasInTop(rYaleCoNg.candidates, L"\u932F\u8AA4", 5),
                   "Section 32: Yale explicit `co'ng` surfaces 錯誤");
            KeyKeyStepResult rYaleJhy = typeKeys("jhy");
            Expect(rYaleJhy.composingText == L"\u5F35\u5B78\u53CB",
                   "Section 32: Default-ON Yale decodes `jhy` -> 張學友");
            writeCantoScheme("Yale", true, 0);
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rYaleJhyOff = typeKeys("jhy");
            Expect(rYaleJhyOff.composingText != L"\u5F35\u5B78\u53CB",
                   "Section 32: Explicit-OFF Yale disables `jhy`");
            writeCantoScheme("Yale", true);
            grRt.checkAndReloadConfigIfNeeded(true);
            for (const std::string& hk : {"hoengg", "heungg"}) {
                KeyKeyStepResult rHk = typeKeys(hk);
                Expect(rHk.composingText == L"\u9999\u6E2F" || hasInTop(rHk.candidates, L"\u9999\u6E2F", 10),
                       "Section 32: Yale trailing-prefix `" + hk + "` surfaces 香港 on Page 1");
            }
            KeyKeyStepResult rYaleNeih = typeKeys("neih");
            Expect(rYaleNeih.composingText == L"\u4F60" &&
                   !rYaleNeih.candidates.empty() && rYaleNeih.candidates[0] == L"\u4F60" &&
                   hasInTop(rYaleNeih.candidates, L"\u4F60\u597D", 10),
                   "Section 32: Yale `neih` keeps #1 你 and surfaces 你好 on Page 1");

            // Progressive end-of-buffer pin + continue typing (`keiheunggong` -> pick 奇 -> type `yan` -> `奇香港人`)
            KeyKeyStepResult rKhg = typeKeys("keiheunggong");
            int keiKhgPos = -1;
            for (size_t i = 0; i < rKhg.candidates.size(); ++i) {
                if (rKhg.candidates[i] == L"\u5947") { keiKhgPos = static_cast<int>(i); break; }
            }
            Expect(keiKhgPos >= 0, "Section 32: `奇` appears on Page 1 for `keiheunggong`");
            if (keiKhgPos >= 0) {
                s32->handleOVKey(static_cast<uint32_t>('1' + keiKhgPos), 0);
                KeyKeyStepResult rCont;
                for (char ch : std::string("yan")) {
                    rCont = s32->handleOVKey(static_cast<uint32_t>(ch), 0);
                }
                Expect(rCont.composingText == L"\u5947\u9999\u6E2F\u4EBA",
                       "Section 32: Typing `yan` after end-of-buffer pin of `奇` appends to `奇香港人`");
            }
            // Verify Keith's saved plist (MoveCursorAfterSelection=false + UseSpaceAsFirstCandidateSelectionKey=false) on keimo
            {
                std::ofstream ofs(grUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>Yale</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>true</string>\n"
                    << "  <key>MoveCursorAfterSelection</key><string>false</string>\n"
                    << "  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\n"
                    << "</dict></plist>\n";
            }
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rKm = typeKeys("keimo");
            int kmKeiPos = -1;
            for (size_t i = 0; i < rKm.candidates.size(); ++i) {
                if (rKm.candidates[i] == L"\u5947") { kmKeiPos = static_cast<int>(i); break; }
            }
            Expect(kmKeiPos >= 0, "Section 32: Keith plist `keimo` shows `奇` on Page 1");
            if (kmKeiPos >= 0) {
                KeyKeyStepResult rKmPin = s32->handleOVKey(static_cast<uint32_t>('1' + kmKeiPos), 0);
                Expect(rKmPin.candidateHeader == L"\u5947 mo" && hasInTop(rKmPin.candidates, L"\u9EBC", 10),
                       "Section 32: Keith plist `MoveCursorAfterSelection=false` advances to `奇 mo` with `麼` on Page 1");
                KeyKeyStepResult rKmSp = s32->handleOVKey(OVKeyCode::Space, 0);
                Expect(rKmSp.committedText.empty() && rKmSp.candidateVisible && rKmSp.currentPage == 1,
                       "Section 32: Keith plist `UseSpaceAsFirstCandidateSelectionKey=false` pages on Space");
            }

            // v1.0.22: Cooked spoken-HK `@CI:` (Page-1 收工 + 1-pick MRU to #1), default NewYale lazy
            // onsets (`lh` -> 你好, `dlc` -> 凍檸茶, `od` -> 我哋), single-syllable safety (`fuk` -> 福,
            // `f'u'k` -> 返屋企), and independent opt-in `EnableMixedPhonologicalAbbreviations` (`混拼`).
            {
                std::ofstream ofs(grUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>NewYale</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>false</string>\n"
                    << "  <key>EnablePhonologicalAbbreviations</key><string>true</string>\n"
                    << "  <key>EnableMixedPhonologicalAbbreviations</key><string>false</string>\n"
                    << "</dict></plist>\n";
            }
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rSg = typeKeys("sg");
            int sgIdx = -1;
            for (size_t i = 0; i < rSg.candidates.size(); ++i) {
                if (rSg.candidates[i] == L"\u6536\u5DE5") { sgIdx = static_cast<int>(i); break; }
            }
            Expect(sgIdx >= 0 && sgIdx < 10, "Section 32 v1.0.22: Cooked @CI:sg includes 收工 on Page 1");
            if (sgIdx >= 0 && sgIdx < 10) {
                char selCh = (sgIdx == 9) ? '0' : static_cast<char>('1' + sgIdx);
                KeyKeyStepResult rPickSg = s32->handleOVKey(static_cast<uint32_t>(selCh), 0);
                Expect(rPickSg.committedText == L"\u6536\u5DE5", "Section 32 v1.0.22: Selecting 收工 on sg commits 收工");
                KeyKeyStepResult rSgAfter = typeKeys("sg");
                Expect(rSgAfter.composingText == L"\u6536\u5DE5" &&
                       !rSgAfter.candidates.empty() && rSgAfter.candidates[0] == L"\u6536\u5DE5",
                       "Section 32 v1.0.22: 1-pick MRU promotes 收工 to #1 on subsequent sg");
            }
            KeyKeyStepResult rLh = typeKeys("lh");
            Expect(rLh.composingText == L"\u4F60\u597D" || hasInTop(rLh.candidates, L"\u4F60\u597D", 10),
                   "Section 32 v1.0.22: Default NewYale lazy onset `lh` surfaces 你好 on Page 1");
            KeyKeyStepResult rDlc = typeKeys("dlc");
            Expect(rDlc.composingText == L"\u51CD\u6AB8\u8336" || hasInTop(rDlc.candidates, L"\u51CD\u6AB8\u8336", 10),
                   "Section 32 v1.0.22: Default NewYale lazy onset `dlc` surfaces 凍檸茶 on Page 1");
            KeyKeyStepResult rTst = typeKeys("tst");
            Expect(rTst.composingText == L"\u5C16\u6C99\u5480" && !rTst.candidates.empty() &&
                   rTst.candidates[0] == L"\u5C16\u6C99\u5480",
                   "Section 32 v1.0.22: Default NewYale HK habitual `tst` decodes 尖沙咀 at #1");
            KeyKeyStepResult rSsp = typeKeys("ssp");
            Expect(rSsp.composingText == L"\u6DF1\u6C34\u57D7" && !rSsp.candidates.empty() &&
                   rSsp.candidates[0] == L"\u6DF1\u6C34\u57D7",
                   "Section 32 v1.0.22: Default NewYale HK habitual `ssp` decodes 深水埗 at #1");
            KeyKeyStepResult rTko = typeKeys("tko");
            Expect(rTko.composingText == L"\u5C07\u8ECD\u6FB3" && !rTko.candidates.empty() &&
                   rTko.candidates[0] == L"\u5C07\u8ECD\u6FB3",
                   "Section 32 v1.0.22: Default NewYale HK habitual `tko` decodes 將軍澳 at #1");
            KeyKeyStepResult rTp = typeKeys("tp");
            Expect(rTp.composingText == L"\u5927\u57D4" || hasInTop(rTp.candidates, L"\u5927\u57D4", 10),
                   "Section 32 v1.0.22: Default NewYale HK habitual `tp` surfaces 大埔 on Page 1");
            KeyKeyStepResult rOd = typeKeys("od");
            Expect(rOd.composingText == L"\u6211\u54CB" || hasInTop(rOd.candidates, L"\u6211\u54CB", 10),
                   "Section 32 v1.0.22: Default NewYale lazy onset `od` surfaces 我哋 on Page 1");
            KeyKeyStepResult rOmApos = typeKeys("o'm");
            Expect(rOmApos.composingText == L"\u5916\u8CE3" || hasInTop(rOmApos.candidates, L"\u5916\u8CE3", 10),
                   "Section 32 v1.0.22: Default NewYale lazy onset `o'm` surfaces 外賣 on Page 1");
            KeyKeyStepResult rFuk = typeKeys("fuk");
            Expect(countCodePoints(rFuk.composingText) == 1 && hasInTop(rFuk.candidates, L"\u798F", 10) &&
                   !hasInTop(rFuk.candidates, L"\u8FD4\u5C4B\u4F01", 10),
                   "Section 32 v1.0.22: Single-syllable `fuk` stays 1-char with 福 on Page 1 (never 返屋企)");
            KeyKeyStepResult rFukApos = typeKeys("f'u'k");
            Expect(rFukApos.composingText == L"\u8FD4\u5C4B\u4F01",
                   "Section 32 v1.0.22: Explicit `f'u'k` decodes 返屋企");

            {
                std::ofstream ofs(grUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>RomanizationScheme</key><string>NewYale</string>\n"
                    << "  <key>FuzzyLazySounds</key><string>false</string>\n"
                    << "  <key>EnablePhonologicalAbbreviations</key><string>false</string>\n"
                    << "  <key>EnableMixedPhonologicalAbbreviations</key><string>true</string>\n"
                    << "</dict></plist>\n";
            }
            grRt.checkAndReloadConfigIfNeeded(true);
            KeyKeyStepResult rMixedMgs = typeKeys("mgs");
            Expect(rMixedMgs.composingText != L"\u5514\u8A72\u6652",
                   "Section 32 v1.0.22: Independent mixed-spelling switch leaves pure `mgs` OFF");
            for (const std::pair<std::string, std::wstring>& mc : std::vector<std::pair<std::string, std::wstring>>{
                     {"dunglc", L"\u51CD\u6AB8\u8336"},
                     {"dlcha", L"\u51CD\u6AB8\u8336"},
                     {"dunglcha", L"\u51CD\u6AB8\u8336"},
                     {"gwongdw", L"\u5EE3\u6771\u8A71"},
                     {"gwongdwaa", L"\u5EE3\u6771\u8A71"},
                     {"tsimst", L"\u5C16\u6C99\u5480"},
                     {"tstsui", L"\u5C16\u6C99\u5480"},
                     {"sfaan", L"\u98DF\u98EF"},
                 }) {
                KeyKeyStepResult rMix = typeKeys(mc.first);
                Expect(rMix.composingText == mc.second,
                       "Section 32 v1.0.22: Opt-in mixed `" + mc.first + "` composes expected phrase");
            }
        }

        // FFI candidateHeader (`kei mo` -> `奇 mo`) and default Space next-page
        writeCantoScheme("Yale", true);
        grRt.checkAndReloadConfigIfNeeded(true);
        KeyKeyStepResult rKeiMo = typeKeys("keimo");
        Expect(rKeiMo.candidateHeader == L"kei mo",
               "Section 32: FFI candidateHeader decodes `keimo` as `kei mo`");
        s32->handleOVKey(OVKeyCode::Home, 0);
        KeyKeyStepResult rFoc = s32->handleOVKey(OVKeyCode::Down, 0);
        int keiPos = -1;
        for (size_t i = 0; i < rFoc.candidates.size(); ++i) {
            if (rFoc.candidates[i] == L"\u5947") { keiPos = static_cast<int>(i); break; }
        }
        Expect(keiPos >= 0, "Section 32: `奇` appears on Page 1 for `kei`");
        if (keiPos >= 0) {
            KeyKeyStepResult rPinned = s32->handleOVKey(static_cast<uint32_t>('1' + keiPos), 0);
            Expect(rPinned.candidateHeader == L"\u5947 mo",
                   "Section 32: Pinning `奇` updates candidateHeader to `奇 mo`");
        }
        KeyKeyStepResult rMo = typeKeys("mo");
        Expect(rMo.candidateHeader == L"mo", "Section 32: `mo` candidateHeader is `mo`");
        KeyKeyStepResult rSpace = s32->handleOVKey(OVKeyCode::Space, 0);
        Expect(rSpace.committedText.empty() && rSpace.candidateVisible && rSpace.currentPage == 1 && rSpace.candidateHeader == L"mo",
               "Section 32: Default Space flips multi-page `mo` to page 2 while keeping candidateHeader");
        KeyKeyStepResult rRetMo = s32->handleOVKey(OVKeyCode::Return, 0);
        Expect(!rRetMo.committedText.empty() && rRetMo.candidateHeader.empty(),
               "Section 32: Return commits highlighted candidate and clears candidateHeader");

        // Personal Relaxhk.cin remains untouched (`mo` lacks `麼`, `moh` contains `麼`)
        Expect(grRt.setPrimaryInputMethod("Generic-Relaxhk-cin"), "Section 32: select Generic-Relaxhk-cin");
        KeyKeyStepResult rxMo = typeKeys("mo");
        if (!rxMo.candidateVisible && !rxMo.composingText.empty()) rxMo = s32->handleOVKey(OVKeyCode::Space, 0);
        Expect(!hasInTop(rxMo.candidates, L"\u9EBC", rxMo.candidates.size()) &&
               rxMo.committedText != L"\u9EBC",
               "Section 32: Personal Relaxhk.cin `mo` does not contain 麼");
        KeyKeyStepResult rxMoh = typeKeys("moh");
        if (!rxMoh.candidateVisible && !rxMoh.composingText.empty()) rxMoh = s32->handleOVKey(OVKeyCode::Space, 0);
        Expect(hasInTop(rxMoh.candidates, L"\u9EBC", rxMoh.candidates.size()) ||
               rxMoh.committedText == L"\u9EBC",
               "Section 32: Personal Relaxhk.cin `moh` keeps 麼");
        s32->clearComposition();
        s32->deactivate();
    }

    // 33. Chinese punctuation width parity: Generic full-width `~ -> ～` (keeping `-`/`/` passthrough),
    //     half-width `UseOverrideTable` across Simplex5-HK, Gen 3 CJ (idle + buffered `a,` -> `日,`),
    //     and SmartCantonese (bijection + inline `neihhou,` -> `你好,`).
    {
        std::filesystem::path ppUser = tempUser / "PunctParityV1012";
        std::filesystem::create_directories(ppUser, ec);
        KeyKeyEngineRuntime ppRt(dataDir, ppUser.wstring(), "zh_HK", false);
        Expect(ppRt.isInitialized(), "Section 33: Punctuation parity runtime initialized");
        auto s33 = ppRt.createSession();
        s33->activate();

        BYTE plain[256] = {};
        BYTE shiftOnly[256] = {};
        shiftOnly[VK_SHIFT] = 0x80;

        // 1. Default full-width across HK CJ5, HK Simplex5, and NewYale: `~ -> ～`, `, -> ，`, `. -> 。`;
        //    idle `-` and `/` pass through in Half-Width mode (`Section 30`).
        for (const std::string& im : {"Generic-cj5-hk-cin", "Generic-simplex5-hk-cin", "Generic-NewYale-cin"}) {
            Expect(ppRt.setPrimaryInputMethod(im), "Section 33: select " + im + " for default full-width check");
            s33->clearComposition();
            s33->setFullWidthMode(false);
            Expect(s33->handleVirtualKey(VK_OEM_3, 0, shiftOnly, false, true).handled,
                   "Section 33: " + im + " Shift+` (~) claims testOnly=true");
            KeyKeyStepResult tildeRes = s33->handleVirtualKey(VK_OEM_3, 0, shiftOnly, false, false);
            KeyKeyStepResult commaRes = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, false);
            KeyKeyStepResult periodRes = s33->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, false);
            Expect(tildeRes.handled && tildeRes.committedText == L"\uFF5E" &&
                   commaRes.handled && commaRes.committedText == L"\uFF0C" &&
                   periodRes.handled && periodRes.committedText == L"\u3002",
                   "Section 33: " + im + " default Chinese mode commits ～, ，, 。");
            Expect(!s33->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, true).handled &&
                   !s33->handleVirtualKey(VK_OEM_MINUS, 0, plain, false, false).handled &&
                   !s33->handleVirtualKey(VK_OEM_PLUS, 0, plain, false, true).handled &&
                   !s33->handleVirtualKey(VK_OEM_PLUS, 0, plain, false, false).handled &&
                   !s33->handleVirtualKey(VK_OEM_2, 0, plain, false, true).handled &&
                   !s33->handleVirtualKey(VK_OEM_2, 0, plain, false, false).handled &&
                   !s33->handleVirtualKey('2', 0, shiftOnly, false, true).handled &&
                   !s33->handleVirtualKey('2', 0, shiftOnly, false, false).handled,
                   "Section 33: " + im + " idle '-', '=', '/', and '@' pass through in Half-Width mode");
        }

        // 2. Enable Punctuations-cj-halfwidth-cin on Simplex5-HK, Gen 3 CJ, and SmartCantonese.
        for (const std::string& im : {"Generic-simplex5-hk-cin", "Generic-cj-cin", "SmartCantonese"}) {
            std::ofstream ofs(ppUser / ("com.keykeywin.KeyKey." + im + ".plist"), std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string>\n"
                << "</dict></plist>\n";
        }
        ppRt.checkAndReloadConfigIfNeeded(true);

        for (const std::string& im : {"Generic-simplex5-hk-cin", "Generic-cj-cin"}) {
            Expect(ppRt.setPrimaryInputMethod(im), "Section 33: select " + im + " for half-width override check");
            s33->clearComposition();
            KeyKeyStepResult cRes = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, false);
            KeyKeyStepResult pRes = s33->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, false);
            KeyKeyStepResult tRes = s33->handleVirtualKey(VK_OEM_3, 0, shiftOnly, false, false);
            Expect(cRes.handled && cRes.committedText == L"," &&
                   pRes.handled && pRes.committedText == L"." &&
                   tRes.handled && tRes.committedText == L"~",
                   "Section 33: " + im + " half-width override commits ',', '.', '~'");
            // Buffered radical 'a' (日) + ',' auto-commits 日, without beeping (Gen 3 & Gen 5 parity).
            s33->handleVirtualKey('A', 0, plain, false, false);
            KeyKeyStepResult bufComma = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, false);
            Expect(bufComma.handled && !bufComma.beep && bufComma.committedText == L"\u65E5,",
                   "Section 33: " + im + " buffered 'a' + ',' auto-commits 日, without beep");
        }

        // 3. SmartCantonese half-width override: idle bijection + inline `neihhou,` + Return -> `你好,`.
        Expect(ppRt.setPrimaryInputMethod("SmartCantonese"), "Section 33: select SmartCantonese for half-width override");
        s33->clearComposition();
        {
            KeyKeyStepResult tComma = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, true);
            KeyKeyStepResult aComma = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, false);
            KeyKeyStepResult tPeriod = s33->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, true);
            KeyKeyStepResult aPeriod = s33->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, false);
            KeyKeyStepResult tTilde = s33->handleVirtualKey(VK_OEM_3, 0, shiftOnly, false, true);
            KeyKeyStepResult aTilde = s33->handleVirtualKey(VK_OEM_3, 0, shiftOnly, false, false);
            KeyKeyStepResult tSlash = s33->handleVirtualKey(VK_OEM_2, 0, plain, false, true);
            KeyKeyStepResult aSlash = s33->handleVirtualKey(VK_OEM_2, 0, plain, false, false);
            Expect(tComma.handled == aComma.handled && aComma.handled && aComma.committedText == L"," &&
                   tPeriod.handled == aPeriod.handled && aPeriod.handled && aPeriod.committedText == L"." &&
                   tTilde.handled == aTilde.handled && aTilde.handled && aTilde.committedText == L"~" &&
                   tSlash.handled == aSlash.handled,
                   "Section 33: SmartCantonese half-width idle bijection and ',', '.', '~' commits");

            const char* seq = "neihhou";
            for (const char* p = seq; *p; ++p) {
                s33->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(*p)), 0);
            }
            KeyKeyStepResult inlineTest = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, true);
            KeyKeyStepResult inlineComma = s33->handleVirtualKey(VK_OEM_COMMA, 0, plain, false, false);
            Expect(inlineTest.handled && inlineComma.handled && inlineComma.composingText == L"\u4F60\u597D,",
                   "Section 33: SmartCantonese inline `neihhou,` composes 你好,");
            KeyKeyStepResult inlineRet = s33->handleVirtualKey(VK_RETURN, 0, plain, false, false);
            Expect(inlineRet.handled && inlineRet.committedText == L"\u4F60\u597D,",
                   "Section 33: SmartCantonese inline `neihhou,` commits 你好, on Return");
        }

        // 4. Exact-key Generic .cin preservation past 256 (`Generic-NewYale-cin` `yun` -> 473 entries,
        //    reaching `媛` U+5A9B at #259 via PageDown + '9' end-to-end across Rust -> FFI -> C++).
        Expect(ppRt.setPrimaryInputMethod("Generic-NewYale-cin"),
               "Section 33: select Generic-NewYale-cin for >256 exact-key reachability check");
        s33->clearComposition();
        {
            KeyKeyStepResult nyOpen;
            for (char ch : std::string("yun")) {
                nyOpen = s33->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
            }
            Expect(nyOpen.candidateVisible && nyOpen.allCandidates.size() == 473,
                   "Section 33: Generic-NewYale-cin `yun` exposes all 473 exact candidates across FFI (not truncated at 128/256)");
            size_t yuanIdx = std::wstring::npos;
            for (size_t i = 0; i < nyOpen.allCandidates.size(); ++i) {
                if (nyOpen.allCandidates[i] == L"\u5A9B") {
                    yuanIdx = i;
                    break;
                }
            }
            Expect(yuanIdx != std::wstring::npos && yuanIdx >= 256,
                   "Section 33: Generic-NewYale-cin `yun` contains 媛 (U+5A9B) past index 256");
            if (yuanIdx != std::wstring::npos) {
                const size_t perPage = nyOpen.candidatesPerPage > 0 ? nyOpen.candidatesPerPage : 10;
                const size_t targetPage = yuanIdx / perPage;
                const size_t slotInPage = yuanIdx % perPage;
                KeyKeyStepResult paged = nyOpen;
                for (size_t p = 0; p < targetPage; ++p) {
                    paged = s33->handleOVKey(OVKeyCode::PageDown, 0);
                }
                Expect(paged.currentPage == targetPage &&
                       slotInPage < paged.candidates.size() &&
                       paged.candidates[slotInPage] == L"\u5A9B",
                       "Section 33: Generic-NewYale-cin `yun` PageDown reaches page containing 媛");
                const uint32_t selDigit = static_cast<uint32_t>(slotInPage == 9 ? '0' : ('1' + slotInPage));
                KeyKeyStepResult commitYuan = s33->handleOVKey(selDigit, 0);
                Expect(commitYuan.handled && commitYuan.committedText == L"\u5A9B",
                       "Section 33: Generic-NewYale-cin `yun` selects and commits 媛 past #256");
            }
        }
        s33->clearComposition();
        s33->deactivate();
    }

    // 34. Opt-in G6 one-handed Numpad mode (`UseNumpadStrokeKeys`) for 5-Stroke (`Generic-stroke5-cin`):
    //     default OFF preserves idle Numpad passthrough; opt-in ON enables 78945=一丨丿丶乛, 6=*,
    //     .=delete/unlock, 0=lock/confirm, + / - / * / / paging, and 1..9 locked candidate selection
    //     end-to-end via Win32 VK_NUMPAD* -> handleVirtualKey -> Rust FFI.
    {
        std::filesystem::path g6User = tempUser / "Stroke5G6NumpadV1015";
        std::filesystem::create_directories(g6User, ec);
        KeyKeyEngineRuntime g6Rt(dataDir, g6User.wstring(), "zh_HK", false);
        Expect(g6Rt.isInitialized(), "Section 34: Stroke5 G6 Numpad runtime initialized");
        Expect(g6Rt.setPrimaryInputMethod("Generic-stroke5-cin"),
               "Section 34: select Generic-stroke5-cin");
        auto s34 = g6Rt.createSession();
        s34->activate();

        BYTE plain[256] = {};
        plain[VK_NUMLOCK] = 0x01;

        // 1. Default OFF: idle Numpad keys pass straight through (`testOnly` & real key).
        for (UINT vk : {UINT(VK_NUMPAD7), UINT(VK_NUMPAD8), UINT(VK_NUMPAD9), UINT(VK_NUMPAD4),
                        UINT(VK_NUMPAD5), UINT(VK_NUMPAD6), UINT(VK_NUMPAD0), UINT(VK_DECIMAL),
                        UINT(VK_ADD), UINT(VK_SUBTRACT)}) {
            KeyKeyStepResult t = s34->handleVirtualKey(vk, 0, plain, false, true);
            KeyKeyStepResult a = s34->handleVirtualKey(vk, 0, plain, false, false);
            Expect(!t.handled && !a.handled,
                   "Section 34: default OFF idle Numpad vk=" + std::to_string(vk) + " passes through");
        }

        // 2. Enable opt-in `UseNumpadStrokeKeys=true` on `Generic-stroke5-cin`.
        {
            std::ofstream ofs(g6User / "com.keykeywin.KeyKey.Generic-stroke5-cin.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>UseNumpadStrokeKeys</key><string>true</string>\n"
                << "</dict></plist>\n";
        }
        g6Rt.checkAndReloadConfigIfNeeded(true);

        // 2a. Idle bijection: non-stroke Numpad keys still pass through.
        for (UINT vk : {UINT(VK_NUMPAD0), UINT(VK_NUMPAD1), UINT(VK_NUMPAD2), UINT(VK_NUMPAD3),
                        UINT(VK_DECIMAL), UINT(VK_ADD), UINT(VK_SUBTRACT), UINT(VK_MULTIPLY), UINT(VK_DIVIDE)}) {
            KeyKeyStepResult t = s34->handleVirtualKey(vk, 0, plain, false, true);
            KeyKeyStepResult a = s34->handleVirtualKey(vk, 0, plain, false, false);
            Expect(!t.handled && !a.handled,
                   "Section 34: opt-in ON idle non-stroke Numpad vk=" + std::to_string(vk) + " passes through");
        }

        // 2b. `VK_NUMPAD9` + `VK_NUMPAD4` (`丿丶`) + `VK_RETURN` commits `人`.
        Expect(s34->handleVirtualKey(VK_NUMPAD9, 0, plain, false, true).handled,
               "Section 34: VK_NUMPAD9 claims testOnly=true when opt-in enabled");
        KeyKeyStepResult np9 = s34->handleVirtualKey(VK_NUMPAD9, 0, plain, false, false);
        KeyKeyStepResult np4 = s34->handleVirtualKey(VK_NUMPAD4, 0, plain, false, false);
        Expect(np9.handled && np4.handled && np4.composingText == L"\u4E3F\u4E36" &&
               np4.candidateVisible && !np4.candidateInControl,
               "Section 34: VK_NUMPAD9+4 composes 丿丶 with live candidates");
        KeyKeyStepResult npRet = s34->handleVirtualKey(VK_RETURN, 0, plain, false, false);
        Expect(npRet.handled && npRet.committedText == L"\u4EBA",
               "Section 34: VK_NUMPAD9+4 + VK_RETURN commits 人");

        // 2c. Wildcard `VK_NUMPAD6`: `9 7 8 6 5 7 7` (`丿一丨＊乛一一`) surfaces `香` (`\u9999`),
        //     and `VK_DECIMAL` pops the last stroke cleanly.
        KeyKeyStepResult wcStep;
        for (UINT vk : {UINT(VK_NUMPAD9), UINT(VK_NUMPAD7), UINT(VK_NUMPAD8), UINT(VK_NUMPAD6),
                        UINT(VK_NUMPAD5), UINT(VK_NUMPAD7), UINT(VK_NUMPAD7)}) {
            Expect(s34->handleVirtualKey(vk, 0, plain, false, true).handled,
                   "Section 34: wildcard stroke vk=" + std::to_string(vk) + " testOnly=true");
            wcStep = s34->handleVirtualKey(vk, 0, plain, false, false);
        }
        bool hasXiang = false;
        for (const auto& c : wcStep.allCandidates) {
            if (c == L"\u9999") {
                hasXiang = true;
                break;
            }
        }
        Expect(wcStep.composingText == L"\u4E3F\u4E00\u4E28\uFF0A\u4E5B\u4E00\u4E00" && hasXiang,
               "Section 34: VK_NUMPAD 9786577 composes 丿一丨＊乛一一 and surfaces 香");
        KeyKeyStepResult decPop = s34->handleVirtualKey(VK_DECIMAL, 0, plain, false, false);
        Expect(decPop.handled && decPop.composingText == L"\u4E3F\u4E00\u4E28\uFF0A\u4E5B\u4E00",
               "Section 34: VK_DECIMAL deletes last stroke");
        s34->handleVirtualKey(VK_ESCAPE, 0, plain, false, false);

        // 2d. `VK_NUMPAD0` locks candidate selection (`candidateInControl == true`), `VK_ADD`/`VK_SUBTRACT`
        //     page cleanly, `VK_DECIMAL` unlocks back to live compose, `VK_NUMPAD0` re-locks, and
        //     `VK_NUMPAD2` selects candidate #2.
        s34->handleVirtualKey(VK_NUMPAD9, 0, plain, false, false);
        KeyKeyStepResult livePn = s34->handleVirtualKey(VK_NUMPAD4, 0, plain, false, false);
        Expect(livePn.pageCount >= 2 && livePn.candidates.size() >= 2,
               "Section 34: VK_NUMPAD9+4 yields multi-page candidates");
        KeyKeyStepResult locked = s34->handleVirtualKey(VK_NUMPAD0, 0, plain, false, false);
        Expect(locked.handled && locked.candidateVisible && locked.candidateInControl && locked.currentPage == 0,
               "Section 34: VK_NUMPAD0 locks candidate selection (candidateInControl=true)");
        KeyKeyStepResult pgDown = s34->handleVirtualKey(VK_ADD, 0, plain, false, false);
        Expect(pgDown.handled && pgDown.currentPage == 1 && pgDown.candidateInControl,
               "Section 34: VK_ADD advances to page 1 while locked");
        KeyKeyStepResult pgUp = s34->handleVirtualKey(VK_SUBTRACT, 0, plain, false, false);
        Expect(pgUp.handled && pgUp.currentPage == 0 && pgUp.candidateInControl,
               "Section 34: VK_SUBTRACT returns to page 0 while locked");
        KeyKeyStepResult unlocked = s34->handleVirtualKey(VK_DECIMAL, 0, plain, false, false);
        Expect(unlocked.handled && unlocked.candidateVisible && !unlocked.candidateInControl &&
               unlocked.composingText == L"\u4E3F\u4E36",
               "Section 34: VK_DECIMAL unlocks locked panel back to live stroke editing");
        KeyKeyStepResult relocked = s34->handleVirtualKey(VK_NUMPAD0, 0, plain, false, false);
        std::wstring expectedCand2 = relocked.candidates.size() >= 2 ? relocked.candidates[1] : L"";
        KeyKeyStepResult sel2 = s34->handleVirtualKey(VK_NUMPAD2, 0, plain, false, false);
        Expect(sel2.handled && !expectedCand2.empty() && sel2.committedText == expectedCand2,
               "Section 34: VK_NUMPAD2 commits candidate #2 from locked panel");

        s34->clearComposition();
        s34->deactivate();
    }

    // 35. Cantonese-First AssociatedPhrase, NewYale ReverseLookup Self-Suppression & OneKey `c` Cantonese Metadata
    {
        std::filesystem::path c35User = tempUser / "CantoneseFirstAudit35";
        std::filesystem::create_directories(c35User, ec);
        {
            std::ofstream pfs(c35User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                << "  <key>ActivatedAroundFilters</key><array>\n"
                << "    <string>AssociatedPhrase</string>\n"
                << "    <string>ReverseLookup-Generic-NewYale-cin</string>\n"
                << "  </array>\n"
                << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime rt35(dataDir, c35User.wstring(), "zh_HK", false);
        Expect(rt35.isInitialized(), "Section 35: Cantonese-first audit runtime initialized");
        auto s35 = rt35.createSession();
        s35->activate();

        auto hasCandidate = [](const std::vector<std::wstring>& cands, const std::wstring& target) -> bool {
            for (const auto& c : cands) {
                if (c == target) return true;
            }
            return false;
        };

        if (rt35.unigramCount() > 100000) {
            // 35a. Cantonese-first AssociatedPhrase across HK colloquial starters (`唔`, `冇`, `傾`, `埋`, `執`, `搭`)
            //      plus NewYale self-lookup suppression inside default SmartCantonese (NewYale).
            auto commitAndCheckAssoc = [&](const std::string& keys, const std::wstring& expectCommit,
                                           const std::wstring& expectFirstTail, const std::string& label) {
                s35->clearComposition();
                KeyKeyStepResult typed;
                for (char ch : keys) {
                    typed = s35->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
                }
                KeyKeyStepResult res;
                if (typed.composingText == expectCommit) {
                    res = s35->handleOVKey(OVKeyCode::Return, 0);
                } else {
                    bool picked = false;
                    KeyKeyStepResult pageState = typed;
                    for (int pg = 0; pg < 5 && !picked; ++pg) {
                        for (size_t idx = 0; idx < pageState.candidates.size() && idx < 10; ++idx) {
                            if (pageState.candidates[idx] == expectCommit) {
                                uint32_t selKey = (idx == 9) ? static_cast<uint32_t>('0')
                                                             : static_cast<uint32_t>('1' + idx);
                                res = s35->handleOVKey(selKey, 0);
                                picked = true;
                                break;
                            }
                        }
                        if (!picked) {
                            pageState = s35->handleOVKey(OVKeyCode::PageDown, 0);
                        }
                    }
                    if (!picked) {
                        res = s35->handleOVKey(OVKeyCode::Return, 0);
                    }
                }
                Expect(res.committedText == expectCommit,
                       "Section 35a: " + label + " committed expected character");
                Expect(res.toolTipText.empty(),
                       "Section 35a: SmartCantonese (NewYale) suppresses redundant ReverseLookup-Generic-NewYale-cin for " + label);
                Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == expectFirstTail,
                       "Section 35a: AssociatedPhrase[" + label + "] #1 is expected HK Cantonese continuation");
                if (keys == "m") {
                    Expect(hasCandidate(res.candidates, L"\u8A72\u6652"),
                           "Section 35a: AssociatedPhrase[唔] Page 1 includes 該晒");
                    KeyKeyStepResult shiftPick = s35->handleOVKey('!', OVKeyMask::Shift);
                    Expect(shiftPick.handled && shiftPick.committedText == expectFirstTail,
                           "Section 35a: Shift+1 commits AssociatedPhrase[唔] #1 (該)");
                } else {
                    s35->handleOVKey(OVKeyCode::Esc, 0);
                }
            };

            commitAndCheckAssoc("m", L"\u5514", L"\u8A72", "m(唔->該)");
            commitAndCheckAssoc("mou", L"\u5187", L"\u554F\u984C", "mou(冇->問題)");
            commitAndCheckAssoc("king", L"\u50BE", L"\u5048", "king(傾->偈)");
            commitAndCheckAssoc("maai", L"\u57CB", L"\u55AE", "maai(埋->單)");
            commitAndCheckAssoc("jap", L"\u57F7", L"\u7B20", "jap(執->笠)");
            commitAndCheckAssoc("daap", L"\u642D", L"\U000282E2", "daap(搭->𨋢)");

            // 35b. Switching to Cangjie 5 HK keeps ReverseLookup-Generic-NewYale-cin active AND shows Cantonese associations.
            Expect(rt35.setPrimaryInputMethod("Generic-cj5-hk-cin"), "Section 35b: Switch to Generic-cj5-hk-cin");
            for (char ch : std::string("hda")) {
                s35->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            KeyKeyStepResult cjXiang = s35->handleOVKey(OVKeyCode::Space, 0);
            Expect(cjXiang.committedText == L"\u9999", "Section 35b: Cangjie 5 HK hda commits 香");
            Expect(cjXiang.toolTipText.find(L"\u65B0\u8036\u9B6F\u53CD\u67E5") != std::wstring::npos,
                   "Section 35b: Cangjie 5 HK displays 新耶魯反查 tooltip for 香");
            Expect(cjXiang.candidateVisible && !cjXiang.candidates.empty() && cjXiang.candidates[0] == L"\u6E2F",
                   "Section 35b: AssociatedPhrase[香] #1 is 港 in Cangjie 5 HK");
            s35->handleOVKey(OVKeyCode::Esc, 0);

            // Issue #20 (v1.0.25): Written TC + HK unified associated_phrases ranking & 72-item capacity:
            //   - `我` (`hqi`) surfaces both HK `哋` and written `們` on Page 1 (and `國` in full list).
            //   - `問` (`anr`) surfaces `題`, `卷`, `答`, `候` with zero unsolicited profanity leaks.
            for (char ch : std::string("hqi")) {
                s35->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            KeyKeyStepResult cjWo = s35->handleOVKey(OVKeyCode::Space, 0);
            if (cjWo.committedText.empty() && cjWo.candidateVisible) {
                cjWo = s35->handleOVKey('1', 0);
            }
            Expect(cjWo.committedText == L"\u6211", "Section 35b: Cangjie 5 HK hqi + Space commits 我");
            Expect(cjWo.candidateVisible &&
                       hasCandidate(cjWo.candidates, L"\u54CB") &&
                       hasCandidate(cjWo.candidates, L"\u5011") &&
                       hasCandidate(cjWo.allCandidates, L"\u570B"),
                   "Section 35b: AssociatedPhrase[我] surfaces both 哋 and 們 on Page 1 plus 國");
            s35->handleOVKey(OVKeyCode::Esc, 0);

            for (char ch : std::string("anr")) {
                s35->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            KeyKeyStepResult cjWen = s35->handleOVKey(OVKeyCode::Space, 0);
            Expect(cjWen.committedText == L"\u554F", "Section 35b: Cangjie 5 HK anr commits 問");
            Expect(cjWen.candidateVisible &&
                       hasCandidate(cjWen.allCandidates, L"\u984C") &&
                       hasCandidate(cjWen.allCandidates, L"\u5377") &&
                       hasCandidate(cjWen.allCandidates, L"\u7B54") &&
                       hasCandidate(cjWen.allCandidates, L"\u5019") &&
                       !hasCandidate(cjWen.allCandidates, L"\u5019\u4F60\u8001\u6BCD") &&
                       !hasCandidate(cjWen.allCandidates, L"\u5019\u4F60\u8001\u8C46") &&
                       !hasCandidate(cjWen.allCandidates, L"\u4F60\u6B7B\u672A"),
                   "Section 35b: AssociatedPhrase[問] surfaces 題/卷/答/候 with zero profanity leaks");
            s35->handleOVKey(OVKeyCode::Esc, 0);

            // 35b-2 (v1.0.26): Switch AssociatedPhraseMode -> Written, verify pure formal written
            // Traditional Chinese continuations (and formal 斗笠 preserved), then test CustomAssociatedPhrases.txt
            // prepend/dedup precedence + live hot-reload + delete/reset back to Cantonese.
            {
                auto writeLoaderPlist35 = [&](const std::string& assocMode) {
                    std::ofstream pfs(c35User / "com.keykeywin.KeyKey.plist", std::ios::binary);
                    pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        << "<plist version=\"1.0\"><dict>\n"
                        << "  <key>PrimaryInputMethod</key><string>Generic-cj5-hk-cin</string>\n"
                        << "  <key>OneKeyTriggerKey</key><string>`</string>\n"
                        << "  <key>AssociatedPhraseMode</key><string>" << assocMode << "</string>\n"
                        << "  <key>ActivatedAroundFilters</key><array>\n"
                        << "    <string>AssociatedPhrase</string>\n"
                        << "    <string>ReverseLookup-Generic-NewYale-cin</string>\n"
                        << "  </array>\n"
                        << "</dict></plist>\n";
                };

                writeLoaderPlist35("Written");
                rt35.checkAndReloadConfigIfNeeded(true);

                auto commitCj5AndGetAssoc = [&](const std::string& cjCode, const std::wstring& expectedChar) {
                    s35->handleOVKey(OVKeyCode::Esc, 0);
                    for (char ch : cjCode) {
                        s35->handleOVKey(static_cast<uint32_t>(ch), 0);
                    }
                    KeyKeyStepResult res = s35->handleOVKey(OVKeyCode::Space, 0);
                    if (res.committedText.empty() && res.candidateVisible) {
                        res = s35->handleOVKey('1', 0);
                    }
                    Expect(res.committedText == expectedChar,
                           std::string("Section 35b-2: Cangjie 5 HK ") + cjCode + " commits expected starter");
                    return res;
                };

                KeyKeyStepResult wWo = commitCj5AndGetAssoc("hqi", L"\u6211"); // 我
                Expect(wWo.candidateVisible && !wWo.candidates.empty() &&
                           wWo.candidates[0] == L"\u5011" &&
                           hasCandidate(wWo.candidates, L"\u570B") &&
                           !hasCandidate(wWo.allCandidates, L"\u54CB") &&
                           !hasCandidate(wWo.allCandidates, L"\u4FC2") &&
                           !hasCandidate(wWo.allCandidates, L"\u5605"),
                       "Section 35b-2: Written mode[我] leads with 們, includes 國, excludes 哋/係/嘅");

                KeyKeyStepResult wDui = commitCj5AndGetAssoc("tgdi", L"\u5C0D"); // 對
                Expect(wDui.candidateVisible && !wDui.candidates.empty() &&
                           wDui.candidates[0] == L"\u65BC" &&
                           hasCandidate(wDui.candidates, L"\u8C61") &&
                           hasCandidate(wDui.candidates, L"\u65B9") &&
                           !hasCandidate(wDui.allCandidates, L"\u5514\u4F4F"),
                       "Section 35b-2: Written mode[對] leads with 於/象/方 and excludes 唔住");

                KeyKeyStepResult wDim = commitCj5AndGetAssoc("wfyr", L"\u9EDE"); // 點
                Expect(wDim.candidateVisible &&
                           hasCandidate(wDim.candidates, L"\u982D") &&
                           hasCandidate(wDim.candidates, L"\u5FC3") &&
                           !hasCandidate(wDim.allCandidates, L"\u89E3") &&
                           !hasCandidate(wDim.allCandidates, L"\u6A23") &&
                           !hasCandidate(wDim.allCandidates, L"\u7B97"),
                       "Section 35b-2: Written mode[點] surfaces 頭/心 and excludes colloquial 解/樣/算");

                KeyKeyStepResult wCha = commitCj5AndGetAssoc("tod", L"\u8336"); // 茶
                Expect(wCha.candidateVisible && !wCha.candidates.empty() &&
                           wCha.candidates[0] == L"\u8449" &&
                           hasCandidate(wCha.candidates, L"\u58FA") &&
                           !hasCandidate(wCha.candidates, L"\u9910\u5EF3") &&
                           !hasCandidate(wCha.candidates, L"\u6A13") &&
                           !hasCandidate(wCha.allCandidates, L"\u8A18"),
                       "Section 35b-2: Written mode[茶] leads Page 1 with 葉/壺, removes Cantonese Page-1 anchors 餐廳/樓, and excludes 記");

                KeyKeyStepResult wHai = commitCj5AndGetAssoc("ohvf", L"\u4FC2"); // 係
                Expect(wHai.candidateVisible &&
                           hasCandidate(wHai.candidates, L"\u6578") &&
                           hasCandidate(wHai.candidates, L"\u70BA") &&
                           !hasCandidate(wHai.allCandidates, L"\u54AA") &&
                           !hasCandidate(wHai.allCandidates, L"\u5481") &&
                           !hasCandidate(wHai.allCandidates, L"\u5514\u4FC2") &&
                           !hasCandidate(wHai.allCandidates, L"\u56C9"),
                       "Section 35b-2: Written mode[係] surfaces formal 數/為 and excludes 咪/咁/唔係/囉");

                KeyKeyStepResult wTai = commitCj5AndGetAssoc("bucnh", L"\u7747"); // 睇
                Expect(!hasCandidate(wTai.allCandidates, L"\u5413") &&
                           !hasCandidate(wTai.allCandidates, L"\u5514\u5230"),
                       "Section 35b-2: Written mode[睇] suppresses colloquial Cantonese 吓/唔到");

                KeyKeyStepResult wDou = commitCj5AndGetAssoc("yj", L"\u6597"); // 斗
                Expect(wDou.candidateVisible && hasCandidate(wDou.allCandidates, L"\u7B20"),
                       "Section 35b-2: Written mode[斗] preserves formal written 斗笠");

                struct WrittenCheck {
                    const char* cjCode;
                    const wchar_t* head;
                    const wchar_t* expectedTail;
                    const char* label;
                };
                const WrittenCheck formalChecks[] = {
                    {"vihi",  L"\u5E7E", L"\u4E4E", "幾->乎"},
                    {"onf",   L"\u4F60", L"\u597D", "你->好"},
                    {"mmok",  L"\u653F", L"\u5E9C", "政->府"},
                    {"nonhe", L"\u767C", L"\u5C55", "發->展"},
                    {"vfmvm", L"\u7D93", L"\u6FDF", "經->濟"},
                    {"ifg",   L"\u793E", L"\u6703", "社->會"},
                    {"hbnd",  L"\u5B78", L"\u751F", "學->生"},
                    {"ci",    L"\u516C", L"\u53F8", "公->司"},
                    {"hda",   L"\u9999", L"\u6E2F", "香->港"},
                    {"mblwu", L"\u96FB", L"\u8166", "電->腦"},
                    {"anr",   L"\u554F", L"\u984C", "問->題"},
                };
                for (const auto& fc : formalChecks) {
                    KeyKeyStepResult r = commitCj5AndGetAssoc(fc.cjCode, fc.head);
                    Expect(r.candidateVisible && hasCandidate(r.candidates, fc.expectedTail),
                           std::string("Section 35b-2: Written mode formal starter ") + fc.label);
                }

                // CustomAssociatedPhrases.txt live hot-reload + prepend precedence + delete/reset.
                std::filesystem::path customAssocFile = c35User / "CustomAssociatedPhrases.txt";
                {
                    std::ofstream cfs(customAssocFile, std::ios::binary);
                    cfs << "\xE6\x88\x91\t\xE5\x9C\x8B,\xE5\xAE\xB6\n"
                        << "\xE6\x88\x91\xE5\x80\x91\n";
                }
                rt35.checkAndReloadConfigIfNeeded(true);
                KeyKeyStepResult custWo = commitCj5AndGetAssoc("hqi", L"\u6211");
                Expect(custWo.candidateVisible && custWo.candidates.size() >= 4 &&
                           custWo.candidates[0] == L"\u570B" &&
                           custWo.candidates[1] == L"\u5BB6" &&
                           custWo.candidates[2] == L"\u5011" &&
                           !hasCandidate(custWo.allCandidates, L"\u54CB"),
                       "Section 35b-2: CustomAssociatedPhrases.txt prepends 國/家/們 in exact user order over Written mode");

                std::filesystem::remove(customAssocFile, ec);
                writeLoaderPlist35("Cantonese");
                rt35.checkAndReloadConfigIfNeeded(true);
                KeyKeyStepResult restoredWo = commitCj5AndGetAssoc("hqi", L"\u6211");
                Expect(restoredWo.candidateVisible && !restoredWo.candidates.empty() &&
                           restoredWo.candidates[0] == L"\u54CB" &&
                           hasCandidate(restoredWo.candidates, L"\u5011"),
                       "Section 35b-2: Clearing CustomAssociatedPhrases.txt and switching back to Cantonese restores 哋/們");
                s35->handleOVKey(OVKeyCode::Esc, 0);
            }

            // 35c. OneKey `chda` surfaces Cangjie 3 (fallback Gen 5) + Quick 3 + Cantonese Yale metadata,
            //      and OneKey `cdlwv` from SmartCantonese resolves classic Cangjie 3 `樓`.
            s35->handleOVKey('`', 0);
            KeyKeyStepResult okC;
            for (char ch : std::string("chda")) {
                okC = s35->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            Expect(okC.candidateVisible && !okC.candidates.empty() &&
                   okC.candidates[0].find(L"\u9999") == 0 &&
                   okC.candidates[0].find(L"\u5009\u9821:\u7AF9\u6728\u65E5") != std::wstring::npos &&
                   okC.candidates[0].find(L"\u8036\u9B6F:") != std::wstring::npos,
                   "Section 35c: OneKey `chda` lists 香 with Cangjie and Cantonese Yale reading metadata");
            s35->handleOVKey(OVKeyCode::Esc, 0);

            Expect(rt35.setPrimaryInputMethod("SmartCantonese"), "Section 35c-2: Switch to SmartCantonese for OneKey CJ3 fallback");
            s35->handleOVKey('`', 0);
            KeyKeyStepResult okCj3;
            for (char ch : std::string("cdlwv")) {
                okCj3 = s35->handleOVKey(static_cast<uint32_t>(ch), 0);
            }
            Expect(okCj3.candidateVisible && !okCj3.candidates.empty() &&
                   okCj3.candidates[0].find(L"\u6A13") == 0,
                   "Section 35c-2: OneKey `cdlwv` falls back to Cangjie 3 first and surfaces 樓");
            s35->handleOVKey(OVKeyCode::Esc, 0);
        }

        s35->clearComposition();
        s35->deactivate();
    }

    RunSection36CantoneseInitialAbbrevTests(dataDir, tempUser);

    // 37. v1.0.19: SmartCantonese & Universal Numpad Selection/Paging (#18) + Big5+HKSCS Filter (#16)
    {
        std::filesystem::path c37User = tempUser / "V1019NumpadAndHkscs37";
        std::filesystem::create_directories(c37User, ec);
        {
            std::ofstream pfs(c37User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "</dict></plist>\n";
        }
        {
            std::ofstream scfs(c37User / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            scfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 << "<plist version=\"1.0\"><dict>\n"
                 << "  <key>RomanizationScheme</key><string>NewYale</string>\n"
                 << "  <key>AllowNumericToneInput</key><string>true</string>\n"
                 << "  <key>CandidateSelectionKeys</key><string>1234567890</string>\n"
                 << "</dict></plist>\n";
        }

        BYTE numLockKeys[256] = {};
        numLockKeys[VK_NUMLOCK] = 0x01;

        KeyKeyEngineRuntime rt37(dataDir, c37User.wstring(), "zh_HK", false);
        Expect(rt37.isInitialized(), "Section 37: v1.0.19 runtime initialized");
        auto s37 = rt37.createSession();
        s37->activate();

        // 37a. Idle VK_NUMPAD1 passes through untouched.
        Expect(!s37->handleVirtualKey(VK_NUMPAD1, 0, numLockKeys, false, true).handled,
               "Section 37a: Idle VK_NUMPAD1 passes through in SmartCantonese");

        // 37b. SmartCantonese open panel with AllowNumericToneInput=true:
        //      VK_ADD/VK_SUBTRACT page cleanly and VK_NUMPAD1 selects candidate #1 (bijection matches testOnly=true).
        KeyKeyStepResult neiStep;
        for (UINT vk : {UINT('N'), UINT('E'), UINT('I')}) {
            neiStep = s37->handleVirtualKey(vk, 0, numLockKeys, false, false);
        }
        Expect(neiStep.candidateVisible && neiStep.pageCount >= 2 && !neiStep.candidates.empty(),
               "Section 37b: SmartCantonese 'nei' opens multi-page candidate panel");
        std::wstring expectedCand1 = neiStep.candidates.empty() ? L"" : neiStep.candidates[0];
        Expect(s37->handleVirtualKey(VK_ADD, 0, numLockKeys, false, true).handled,
               "Section 37b: VK_ADD testOnly=true returns handled when SmartCantonese panel open");
        KeyKeyStepResult scPage1 = s37->handleVirtualKey(VK_ADD, 0, numLockKeys, false, false);
        Expect(scPage1.handled && scPage1.currentPage == 1 && scPage1.candidateVisible,
               "Section 37b: VK_ADD advances SmartCantonese candidate panel to page 1");
        Expect(s37->handleVirtualKey(VK_SUBTRACT, 0, numLockKeys, false, true).handled,
               "Section 37b: VK_SUBTRACT testOnly=true returns handled when SmartCantonese panel open");
        KeyKeyStepResult scPage0 = s37->handleVirtualKey(VK_SUBTRACT, 0, numLockKeys, false, false);
        Expect(scPage0.handled && scPage0.currentPage == 0 && scPage0.candidateVisible,
               "Section 37b: VK_SUBTRACT returns SmartCantonese candidate panel to page 0");
        Expect(s37->handleVirtualKey(VK_NUMPAD1, 0, numLockKeys, false, true).handled,
               "Section 37b: VK_NUMPAD1 testOnly=true claims key in SmartCantonese even with AllowNumericToneInput=true");
        KeyKeyStepResult scPick1 = s37->handleVirtualKey(VK_NUMPAD1, 0, numLockKeys, false, false);
        Expect(scPick1.handled && !expectedCand1.empty() && scPick1.committedText == expectedCand1,
               "Section 37b: VK_NUMPAD1 selects and commits candidate #1 in SmartCantonese");

        // 37c. Universal open-panel Numpad +/- paging & VK_NUMPAD1 selection in Generic Quick 5 HK.
        Expect(rt37.setPrimaryInputMethod("Generic-simplex5-hk-cin"), "Section 37c: Switch to Generic-simplex5-hk-cin");
        s37->handleVirtualKey('A', 0, numLockKeys, false, false);
        KeyKeyStepResult q5Aa = s37->handleVirtualKey('A', 0, numLockKeys, false, false);
        Expect(q5Aa.candidateVisible && q5Aa.pageCount >= 2 && !q5Aa.candidates.empty(),
               "Section 37c: Quick 5 HK 'aa' opens multi-page candidate panel");
        KeyKeyStepResult q5Next = s37->handleVirtualKey(VK_ADD, 0, numLockKeys, false, false);
        Expect(q5Next.handled && q5Next.currentPage == 1,
               "Section 37c: VK_ADD advances Quick 5 HK candidate panel to page 1");
        KeyKeyStepResult q5Prev = s37->handleVirtualKey(VK_SUBTRACT, 0, numLockKeys, false, false);
        Expect(q5Prev.handled && q5Prev.currentPage == 0,
               "Section 37c: VK_SUBTRACT returns Quick 5 HK candidate panel to page 0");
        std::wstring q5Cand1 = q5Prev.candidates.empty() ? L"" : q5Prev.candidates[0];
        KeyKeyStepResult q5Pick1 = s37->handleVirtualKey(VK_NUMPAD1, 0, numLockKeys, false, false);
        Expect(q5Pick1.handled && !q5Cand1.empty() && q5Pick1.committedText == q5Cand1,
               "Section 37c: VK_NUMPAD1 commits Quick 5 HK candidate #1");

        // 37d. Big5 + HKSCS-2016 ("BIG5-HKSCS") vs "BIG-5" vs "" filtering on Quick 5 HK and Cangjie 5 HK.
        if (rt37.unigramCount() > 100000) {
            auto queryGenericCands = [&](const std::string& imId, const std::string& encoding, const std::string& keys) {
                std::filesystem::path subUser = c37User / ("enc_" + imId + "_" + (encoding.empty() ? "all" : encoding));
                std::filesystem::create_directories(subUser, ec);
                {
                    std::ofstream pfs(subUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                    pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        << "<plist version=\"1.0\"><dict>\n"
                        << "  <key>PrimaryInputMethod</key><string>" << imId << "</string>\n"
                        << "</dict></plist>\n";
                }
                {
                    std::ofstream mfs(subUser / ("com.keykeywin.KeyKey." + imId + ".plist"), std::ios::binary);
                    mfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        << "<plist version=\"1.0\"><dict>\n"
                        << "  <key>UseCharactersSupportedByEncoding</key><string>" << encoding << "</string>\n"
                        << "</dict></plist>\n";
                }
                KeyKeyEngineRuntime rtEnc(dataDir, subUser.wstring(), "zh_HK", false);
                auto sesEnc = rtEnc.createSession();
                sesEnc->activate();
                KeyKeyStepResult step;
                for (char ch : keys) {
                    step = sesEnc->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
                }
                if (!step.candidateVisible && step.composingText.size() > 0) {
                    step = sesEnc->handleOVKey(OVKeyCode::Space, 0);
                }
                std::vector<std::wstring> out = step.allCandidates;
                if (out.empty() && !step.committedText.empty()) {
                    out.push_back(step.committedText);
                }
                sesEnc->deactivate();
                return out;
            };
            auto containsCand = [](const std::vector<std::wstring>& v, const std::wstring& target) -> bool {
                for (const auto& s : v) {
                    if (s == target) return true;
                }
                return false;
            };

            auto q5AllAa = queryGenericCands("Generic-simplex5-hk-cin", "", "aa");
            auto q5HkscsAa = queryGenericCands("Generic-simplex5-hk-cin", "BIG5-HKSCS", "aa");
            auto q5Big5Aa = queryGenericCands("Generic-simplex5-hk-cin", "BIG-5", "aa");
            Expect(q5AllAa.size() > q5HkscsAa.size() && q5HkscsAa.size() >= q5Big5Aa.size() && !q5Big5Aa.empty(),
                   "Section 37d: Quick 5 HK 'aa' BIG5-HKSCS hides rare Ext-B+ clutter while staying >= BIG-5");

            auto q5HkscsPl = queryGenericCands("Generic-simplex5-hk-cin", "BIG5-HKSCS", "pl");
            auto q5Big5Pl = queryGenericCands("Generic-simplex5-hk-cin", "BIG-5", "pl");
            Expect(containsCand(q5HkscsPl, L"\u90A8") && !containsCand(q5Big5Pl, L"\u90A8"),
                   "Section 37d: Quick 5 HK 'pl' keeps 邨 under BIG5-HKSCS while BIG-5 hides it");

            auto q5HkscsRi = queryGenericCands("Generic-simplex5-hk-cin", "BIG5-HKSCS", "ri");
            auto q5HkscsTu = queryGenericCands("Generic-simplex5-hk-cin", "BIG5-HKSCS", "tu");
            auto q5HkscsJt = queryGenericCands("Generic-simplex5-hk-cin", "BIG5-HKSCS", "jt");
            Expect(containsCand(q5HkscsRi, L"\u5572") &&
                   containsCand(q5HkscsTu, L"\u7740") &&
                   containsCand(q5HkscsJt, L"\U000282E2"),
                   "Section 37d: Quick 5 HK BIG5-HKSCS preserves everyday HK chars 啲, 着, and SMP 𨋢");

            auto cj5HkscsAa = queryGenericCands("Generic-cj5-hk-cin", "BIG5-HKSCS", "aa");
            Expect(containsCand(cj5HkscsAa, L"\u660C") && !containsCand(cj5HkscsAa, L"\U0002D957"),
                   "Section 37d: Cangjie 5 HK 'aa' under BIG5-HKSCS keeps 昌 and filters rare Ext-F 𭥗");

            // 37e. v1.2.1 canonical 12-item built-in IM order (`SmartCantonese` -> `BlendedMixed` ->
            //      `Generic-NewYale-cin` -> `Generic-Relaxhk-cin` -> Quick/CJ 3 -> Quick/CJ 5 HK -> ...);
            //      no-plist default on all 4 built-in CJ/Quick modules is BIG5-HKSCS; Quick 3 HKSCS backfill
            //      covers Plane-2 HK chars while preserving hi #1 == 凡; explicit "" restores All Unicode.
            {
                auto ims37 = rt37.availableInputMethods();
                const std::vector<std::string> expectedOrder37 = {
                    "SmartCantonese",
                    "BlendedMixed",
                    "Generic-NewYale-cin",
                    "Generic-Relaxhk-cin",
                    "Generic-simplex-cin",
                    "Generic-cj-cin",
                    "Generic-simplex5-hk-cin",
                    "Generic-cj5-hk-cin",
                    "Generic-stroke5-cin",
                    "HanyuPinyin",
                    "SmartMandarin",
                    "TraditionalMandarin"
                };
                bool exactOrder37 = (ims37.size() >= expectedOrder37.size());
                for (size_t oi = 0; exactOrder37 && oi < expectedOrder37.size(); ++oi) {
                    if (ims37[oi].identifier != expectedOrder37[oi]) {
                        exactOrder37 = false;
                    }
                }
                Expect(exactOrder37,
                       "Section 37e: availableInputMethods matches exact v1.2.1 canonical 12-item Cantonese-first order");

                auto queryGenericCandsNoPlist = [&](const std::string& imId, const std::string& keys) {
                    std::filesystem::path subUser = c37User / ("noplist_" + imId + "_" + keys);
                    std::filesystem::create_directories(subUser, ec);
                    {
                        std::ofstream pfs(subUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                        pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                            << "<plist version=\"1.0\"><dict>\n"
                            << "  <key>PrimaryInputMethod</key><string>" << imId << "</string>\n"
                            << "</dict></plist>\n";
                    }
                    KeyKeyEngineRuntime rtDef(dataDir, subUser.wstring(), "zh_HK", false);
                    auto sesDef = rtDef.createSession();
                    sesDef->activate();
                    KeyKeyStepResult step;
                    for (char ch : keys) {
                        step = sesDef->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
                    }
                    if (!step.candidateVisible && step.composingText.size() > 0) {
                        step = sesDef->handleOVKey(OVKeyCode::Space, 0);
                    }
                    std::vector<std::wstring> out = step.allCandidates;
                    if (out.empty() && !step.committedText.empty()) {
                        out.push_back(step.committedText);
                    }
                    sesDef->deactivate();
                    return out;
                };

                // Default no-plist on Quick 5 HK & CJ5 HK matches BIG5-HKSCS (strictly smaller than explicit "")
                auto q5DefAa = queryGenericCandsNoPlist("Generic-simplex5-hk-cin", "aa");
                Expect(q5DefAa.size() == q5HkscsAa.size() && q5AllAa.size() > q5DefAa.size(),
                       "Section 37e: Quick 5 HK no-plist defaults to BIG5-HKSCS while explicit '' yields All Unicode");
                auto cj5DefAa = queryGenericCandsNoPlist("Generic-cj5-hk-cin", "aa");
                auto cj5AllAa = queryGenericCands("Generic-cj5-hk-cin", "", "aa");
                Expect(containsCand(cj5DefAa, L"\u660C") && !containsCand(cj5DefAa, L"\U0002D957") &&
                           cj5AllAa.size() > cj5DefAa.size(),
                       "Section 37e: Cangjie 5 HK no-plist defaults to BIG5-HKSCS and explicit '' restores All Unicode");
                auto cj5Dllv = queryGenericCandsNoPlist("Generic-cj5-hk-cin", "dllv");
                auto cj5Dlav = queryGenericCandsNoPlist("Generic-cj5-hk-cin", "dlav");
                auto cj5Mwsl = queryGenericCandsNoPlist("Generic-cj5-hk-cin", "mwsl");
                Expect(containsCand(cj5Dllv, L"\u6A13") && containsCand(cj5Dlav, L"\u6A13") &&
                           containsCand(cj5Mwsl, L"\u9762"),
                       "Section 37e: Cangjie 5 HK composes dllv/dlav -> 樓 and mwsl -> 面 under default BIG5-HKSCS");

                // Default no-plist on Cangjie 3 (classic codes + HK chars + HKSCS filter on `oo` which has rare Ext-B 𠆧/𠓜)
                auto cj3Dlwv = queryGenericCandsNoPlist("Generic-cj-cin", "dlwv");
                auto cj3Mwyl = queryGenericCandsNoPlist("Generic-cj-cin", "mwyl");
                auto cj3Rhhe = queryGenericCandsNoPlist("Generic-cj-cin", "rhhe");
                auto cj3Jjyt = queryGenericCandsNoPlist("Generic-cj-cin", "jjyt");
                auto cj3DefOo = queryGenericCandsNoPlist("Generic-cj-cin", "oo");
                auto cj3AllOo = queryGenericCands("Generic-cj-cin", "", "oo");
                Expect(containsCand(cj3Dlwv, L"\u6A13") && containsCand(cj3Mwyl, L"\u9762") &&
                           containsCand(cj3Rhhe, L"\u569F") && containsCand(cj3Jjyt, L"\U000282E2") &&
                           cj3AllOo.size() > cj3DefOo.size(),
                       "Section 37e: Cangjie 3 no-plist defaults to BIG5-HKSCS and composes dlwv->樓, mwyl->面, rhhe->嚟, jjyt->𨋢");

                // Default no-plist on Quick 3 (classic slot preservation + backfilled Plane-2 HK chars + HKSCS filter)
                auto q3Hi = queryGenericCandsNoPlist("Generic-simplex-cin", "hi");
                auto q3Dv = queryGenericCandsNoPlist("Generic-simplex-cin", "dv");
                auto q3Ml = queryGenericCandsNoPlist("Generic-simplex-cin", "ml");
                auto q3Re = queryGenericCandsNoPlist("Generic-simplex-cin", "re");
                auto q3Jt = queryGenericCandsNoPlist("Generic-simplex-cin", "jt");
                auto q3Rv = queryGenericCandsNoPlist("Generic-simplex-cin", "rv");
                auto q3Ru = queryGenericCandsNoPlist("Generic-simplex-cin", "ru");
                auto q3Be = queryGenericCandsNoPlist("Generic-simplex-cin", "be");
                auto q3Rl = queryGenericCandsNoPlist("Generic-simplex-cin", "rl");
                auto q3DefAa = queryGenericCandsNoPlist("Generic-simplex-cin", "aa");
                auto q3AllAa = queryGenericCands("Generic-simplex-cin", "", "aa");
                Expect(!q3Hi.empty() && q3Hi[0] == L"\u51E1" &&
                           containsCand(q3Dv, L"\u6A13") && containsCand(q3Ml, L"\u9762") &&
                           containsCand(q3Re, L"\u569F") && containsCand(q3Jt, L"\U000282E2") &&
                           containsCand(q3Rv, L"\U00020D71") && containsCand(q3Ru, L"\U000210C1") &&
                           containsCand(q3Be, L"\U0002512B") && containsCand(q3Rl, L"\U00020BB6") &&
                           q3AllAa.size() > q3DefAa.size(),
                       "Section 37e: Quick 3 preserves hi #1 == 凡, backfills Plane-2 HK chars (𨋢/𠵱/𡃁/𥄫/𠮶), and defaults to BIG5-HKSCS");

                // v1.0.30: Quick 3 & Quick 5 HK both rank classic Quick `z*` punctuation/symbols first under
                // default BIG5-HKSCS AND explicit All Unicode (never buried behind U+F900/U+2F800 compat glyphs).
                for (const std::string& qIm : {"Generic-simplex-cin", "Generic-simplex5-hk-cin"}) {
                    auto zDefZb = queryGenericCandsNoPlist(qIm, "zb");
                    auto zDefZc = queryGenericCandsNoPlist(qIm, "zc");
                    auto zDefZd = queryGenericCandsNoPlist(qIm, "zd");
                    auto zDefZe = queryGenericCandsNoPlist(qIm, "ze");
                    auto zDefZh = queryGenericCandsNoPlist(qIm, "zh");
                    auto zDefZi = queryGenericCandsNoPlist(qIm, "zi");
                    auto zDefZj = queryGenericCandsNoPlist(qIm, "zj");
                    auto zDefZx = queryGenericCandsNoPlist(qIm, "zx");
                    auto zAllZc = queryGenericCands(qIm, "", "zc");
                    auto zAllZb = queryGenericCands(qIm, "", "zb");
                    Expect(!zDefZb.empty() && zDefZb[0] == L"\uFF0C" &&
                               !zAllZb.empty() && zAllZb[0] == L"\uFF0C",
                           "Section 37e (v1.0.30): " + qIm + " ranks ， (#1) on zb under default BIG5-HKSCS and All Unicode");
                    Expect(zDefZc.size() >= 3 &&
                               zDefZc[0] == L"\u3001" && zDefZc[1] == L"\uFE34" &&
                               zDefZc[2] == L"\uFE40" &&
                               zAllZc.size() >= 4 &&
                               zAllZc[0] == L"\u3001" && zAllZc[1] == L"\uFE34" &&
                               zAllZc[2] == L"\uFE40" && zAllZc[3] == L"\u2460",
                           "Section 37e (v1.0.30): " + qIm + " ranks 、 ︴ ﹀ first on zc under default BIG5-HKSCS and 、 ︴ ﹀ ① under All Unicode");
                    Expect(zDefZd.size() >= 3 &&
                               zDefZd[0] == L"\u3002" && zDefZd[1] == L"\uFE4F" && zDefZd[2] == L"\u300C",
                           "Section 37e (v1.0.30): " + qIm + " ranks 。 ﹏ 「 first on zd");
                    Expect(zDefZe.size() >= 3 &&
                               zDefZe[0] == L"\uFF0E" && zDefZe[1] == L"\uFF08" && zDefZe[2] == L"\u300D",
                           "Section 37e (v1.0.30): " + qIm + " ranks ． （ 」 first on ze");
                    Expect(!zDefZh.empty() && zDefZh[0] == L"\uFF1A" &&
                               !zDefZi.empty() && zDefZi[0] == L"\uFF1F" &&
                               !zDefZj.empty() && zDefZj[0] == L"\uFF01" &&
                               !zDefZx.empty() && zDefZx[0] == L"\uFE31",
                           "Section 37e (v1.0.30): " + qIm + " ranks ： ？ ！ ︱ first on zh/zi/zj/zx");
                }
            }
        }

        s37->clearComposition();
        s37->deactivate();
    }

    // 38. v1.0.20 (Issue #19): Generic .cin structural punctuation radicals (`[]-=`;',./\`) via Win32 VK_OEM_*
    //     under half-width `UseOverrideTable`, `OneKeyTriggerKey = "`"`, partial `%keyname`, and `%selkey !@#$%^&*()`.
    {
        std::filesystem::path c38User = tempUser / "GenericPunctRadicalsV1020";
        std::filesystem::path c38Gen = c38User / "DataTables" / "Generic";
        std::filesystem::create_directories(c38Gen, ec);
        {
            std::ofstream cfs(c38Gen / "punctrad.cin", std::ios::binary);
            cfs << "%ename PunctRadV1020\n"
                << "%cname \xE7\xAC\xA6\xE8\x99\x9F\xE5\xAD\x97\xE6\xA0\xB9\n"
                << "%selkey !@#$%^&*()\n"
                << "%keyname begin\n"
                << "a \xE4\xBA\xBA\n"
                << "o \xE5\x8F\xA3\n"
                << "0 \xE5\x8D\x81\n"
                << "9 \xE4\xB9\x9D\n"
                << "%keyname end\n"
                << "%chardef begin\n"
                << "[n \xCE\xA0\n"
                << "]e \xCE\xA3\n"
                << "a- \xE4\xBE\x86\n"
                << "a- \xE5\x80\x86\n"
                << "=l \xE4\xB9\x9C\n"
                << "`5 \xE4\xB8\xBB\n"
                << "9` \xE4\xB8\xB8\n"
                << "o;t \xE5\x97\x8E\n"
                << ",' \xE2\x80\x98\n"
                << ".1. \xC3\xB7\n"
                << "/.. \xE5\xA6\xB3\n"
                << "0\\ \xE4\xB8\x88\n"
                << "%chardef end\n";
        }
        {
            std::ofstream pfs(c38User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-punctrad-cin</string>\n"
                << "  <key>OneKeyTriggerKey</key><string>`</string>\n"
                << "</dict></plist>\n";
        }
        {
            std::ofstream mfs(c38User / "com.keykeywin.KeyKey.Generic-punctrad-cin.plist", std::ios::binary);
            mfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>UseOverrideTable</key><string>Punctuations-cj-halfwidth-cin</string>\n"
                << "  <key>ComposeWhileTyping</key><false/>\n"
                << "</dict></plist>\n";
        }

        KeyKeyEngineRuntime rt38(dataDir, c38User.wstring(), "zh_HK", false);
        Expect(rt38.isInitialized(), "Section 38: v1.0.20 runtime initialized");
        auto s38 = rt38.createSession();
        s38->activate();

        BYTE plain[256] = {};
        BYTE shiftOnly[256] = {};
        shiftOnly[VK_SHIFT] = 0x80;

        auto pressVkChecked = [&](UINT vk, const BYTE* ks) -> KeyKeyStepResult {
            KeyKeyStepResult t = s38->handleVirtualKey(vk, 0, ks, false, true);
            KeyKeyStepResult a = s38->handleVirtualKey(vk, 0, ks, false, false);
            Expect(t.handled == a.handled, "Section 38: testOnly bijection holds for VK_OEM_* punctuation radical");
            return a;
        };

        // Compose every one of the 11 punctuation radicals via real Win32 VK_OEM_* codes:
        struct VkSeqCase {
            std::vector<UINT> vks;
            std::wstring expected;
            const char* label;
        };
        const std::vector<VkSeqCase> cases = {
            {{VK_OEM_4, 'N'}, L"\u03A0", "[n -> Π"},
            {{VK_OEM_6, 'E'}, L"\u03A3", "]e -> Σ"},
            {{VK_OEM_PLUS, 'L'}, L"\u4E5C", "=l -> 乜"},
            {{VK_OEM_3, '5'}, L"\u4E3B", "`5 -> 主 (with OneKeyTriggerKey=`)"},
            {{'9', VK_OEM_3}, L"\u4E38", "9` -> 丸"},
            {{'O', VK_OEM_1, 'T'}, L"\u55CE", "o;t -> 嗎"},
            {{VK_OEM_COMMA, VK_OEM_7}, L"\u2018", ",' -> ‘"},
            {{VK_OEM_PERIOD, '1', VK_OEM_PERIOD}, L"\u00F7", ".1. -> ÷"},
            {{VK_OEM_2, VK_OEM_PERIOD, VK_OEM_PERIOD}, L"\u59B3", "/.. -> 妳"},
            {{'0', VK_OEM_5}, L"\u4E08", "0\\ -> 丈"},
        };
        for (const auto& tc : cases) {
            for (UINT vk : tc.vks) {
                KeyKeyStepResult step = pressVkChecked(vk, plain);
                Expect(step.handled && step.committedText.empty() && !step.composingText.empty(),
                       std::string("Section 38: buffered VK sequence for ") + tc.label);
            }
            KeyKeyStepResult done = pressVkChecked(VK_SPACE, plain);
            Expect(done.handled && done.committedText == tc.expected,
                   std::string("Section 38: Space commits exact candidate for ") + tc.label);
        }

        // Multi-candidate `a-` + Space -> Shift+2 (`@`) selects #2 (`倆`).
        pressVkChecked('A', plain);
        pressVkChecked(VK_OEM_MINUS, plain);
        KeyKeyStepResult multiOpen = pressVkChecked(VK_SPACE, plain);
        Expect(multiOpen.candidateVisible && multiOpen.candidates.size() == 2 &&
               multiOpen.selectionKeys.size() == 2 && multiOpen.selectionKeys[1] == L'@',
               "Section 38: `a-` opens %selkey !@#$%^&*() candidate panel");
        KeyKeyStepResult pickAt = pressVkChecked('2', shiftOnly);
        Expect(pickAt.handled && pickAt.committedText == L"\u5006",
               "Section 38: Shift+2 (`@`) selects 2nd candidate 倆");

        // Non-radical Shift+; (`:`) still emits half-width `:` via UseOverrideTable.
        KeyKeyStepResult colonRes = pressVkChecked(VK_OEM_1, shiftOnly);
        Expect(colonRes.handled && colonRes.committedText == L":",
               "Section 38: non-radical Shift+; (`:`) still commits half-width ':' via UseOverrideTable");

        s38->clearComposition();
        s38->deactivate();
    }

    // 39. v1.0.28 (Issues #24 & #26): AssociatedPhrase cleanup across Chi->Eng / IM toggles
    //     + Caps Lock uppercase & Generic ShiftKeyAlwaysCommitUppercaseCharacters across engines.
    {
        std::filesystem::path c39User = tempUser / "OpenIssuesV1028";
        std::filesystem::create_directories(c39User, ec);
        {
            std::ofstream pfs(c39User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj-cin</string>\n"
                << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>false</string>\n"
                << "  <key>ActivatedAroundFilters</key><array>\n"
                << "    <string>AssociatedPhrase</string>\n"
                << "  </array>\n"
                << "</dict></plist>\n";
        }
        {
            std::ofstream scfs(c39User / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            scfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 << "<plist version=\"1.0\"><dict>\n"
                 << "  <key>RomanizationScheme</key><string>Jyutping</string>\n"
                 << "</dict></plist>\n";
        }

        KeyKeyEngineRuntime rt39(dataDir, c39User.wstring(), "zh_HK", false);
        Expect(rt39.isInitialized(), "Section 39: v1.0.28 runtime initialized");
        auto s39 = rt39.createSession();
        s39->activate();

        BYTE plain[256] = {};
        BYTE shiftOnly[256] = {};
        shiftOnly[VK_SHIFT] = 0x80;
        BYTE capsOn[256] = {};
        capsOn[VK_CAPITAL] = 0x01;
        BYTE capsAndShift[256] = {};
        capsAndShift[VK_CAPITAL] = 0x01;
        capsAndShift[VK_SHIFT] = 0x80;

        auto pressVkChecked = [&](UINT vk, const BYTE* ks) -> KeyKeyStepResult {
            KeyKeyStepResult t = s39->handleVirtualKey(vk, 0, ks, false, true);
            KeyKeyStepResult a = s39->handleVirtualKey(vk, 0, ks, false, false);
            Expect(t.handled == a.handled, "Section 39: testOnly bijection holds");
            return a;
        };

        auto commitHeartWithAssoc = [&]() {
            s39->setAlphanumericMode(false);
            s39->setFullWidthMode(false);
            s39->clearComposition();
            pressVkChecked('P', plain);
            KeyKeyStepResult sp = pressVkChecked(VK_SPACE, plain);
            Expect(sp.committedText == L"\u5FC3" && !s39->isComposing() && s39->isCandidateVisible(),
                   "Section 39: Generic-cj-cin 'p'+Space commits 心 with AssociatedPhrase candidate popup visible");
        };

        // 39a. Issue #24: Shift tap Chi->Eng clears AssociatedPhrase so 't','i','n' pass straight through.
        commitHeartWithAssoc();
        s39->handleVirtualKey(VK_SHIFT, 0, shiftOnly, false, false);
        KeyKeyStepResult shiftUp = s39->handleVirtualKey(VK_SHIFT, 0, plain, true, false);
        Expect(shiftUp.handled && s39->isAlphanumericMode() && !s39->isCandidateVisible(),
               "Section 39a: Shift tap Chi->Eng clears AssociatedPhrase popup");
        for (UINT vk : {UINT('T'), UINT('I'), UINT('N')}) {
            KeyKeyStepResult r = pressVkChecked(vk, plain);
            Expect(!r.handled && r.committedText.empty() && !s39->isComposing(),
                   "Section 39a: English letters after Shift tap pass through cleanly without Chinese composition");
        }

        // 39b. Issue #24: Full-Width toggleAlphanumericModeWithToast clears AssociatedPhrase and outputs 'ｔ'.
        commitHeartWithAssoc();
        s39->setFullWidthMode(true);
        KeyKeyStepResult fwToggle = s39->toggleAlphanumericModeWithToast();
        Expect(fwToggle.handled && s39->isAlphanumericMode() && !s39->isCandidateVisible(),
               "Section 39b: toggleAlphanumericModeWithToast clears AssociatedPhrase popup");
        KeyKeyStepResult fwT = pressVkChecked('T', plain);
        Expect(fwT.handled && fwT.committedText == L"\uFF54" && !s39->isComposing(),
               "Section 39b: Full-Width English outputs 'ｔ' instead of entering Chinese composition");
        s39->setFullWidthMode(false);

        // 39c. Issue #24: cycleInputMethodWithToast & selectInputMethodWithToast clear AssociatedPhrase.
        commitHeartWithAssoc();
        KeyKeyStepResult cyc = s39->cycleInputMethodWithToast();
        Expect(cyc.handled && !s39->isCandidateVisible(),
               "Section 39c: cycleInputMethodWithToast clears visible AssociatedPhrase candidates");
        Expect(rt39.setPrimaryInputMethod("Generic-cj-cin"), "Section 39c: restored Generic-cj-cin");
        commitHeartWithAssoc();
        KeyKeyStepResult sel = s39->selectInputMethodWithToast("Generic-cj-cin");
        Expect(sel.handled && !s39->isCandidateVisible(),
               "Section 39c: selectInputMethodWithToast clears visible AssociatedPhrase candidates");

        // 39d. Issue #24: defense-in-depth when setAlphanumericMode(true) is called directly with visible candidates.
        commitHeartWithAssoc();
        s39->setAlphanumericMode(true);
        KeyKeyStepResult defT = pressVkChecked('T', plain);
        Expect(!defT.handled && !s39->isCandidateVisible() && !s39->isComposing(),
               "Section 39d: handleVirtualKey effectiveAlpha guard clears stale visible candidates and passes 'T' through");
        s39->setAlphanumericMode(false);

        // 39e. Issue #26: Caps Lock ON outputs uppercase 'A'; Shift+A defaults to 'a'; Caps+Shift outputs 'A'.
        {
            KeyKeyStepResult rCaps = pressVkChecked('A', capsOn);
            Expect(rCaps.handled && rCaps.committedText == L"A",
                   "Section 39e: Generic-cj-cin Caps Lock ON + 'A' commits uppercase 'A'");
            KeyKeyStepResult rShift = pressVkChecked('A', shiftOnly);
            Expect(rShift.handled && rShift.committedText == L"a",
                   "Section 39e: Generic-cj-cin default Shift + 'A' commits classic lowercase 'a'");
            KeyKeyStepResult rCapsShift = pressVkChecked('A', capsAndShift);
            Expect(rCapsShift.handled && rCapsShift.committedText == L"A",
                   "Section 39e: Generic-cj-cin default Caps Lock ON + Shift + 'A' commits 'A'");
        }

        // 39f. Issue #26: Opt-in ShiftKeyAlwaysCommitUppercaseCharacters=true flips Shift+'A' -> 'A' and Caps+Shift -> 'a'.
        {
            std::ofstream gfs(c39User / "com.keykeywin.KeyKey.Generic-cj-cin.plist", std::ios::binary);
            gfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>ShiftKeyAlwaysCommitUppercaseCharacters</key><true/>\n"
                << "</dict></plist>\n";
        }
        rt39.checkAndReloadConfigIfNeeded(true);
        {
            KeyKeyStepResult rShiftUp = pressVkChecked('A', shiftOnly);
            Expect(rShiftUp.handled && rShiftUp.committedText == L"A",
                   "Section 39f: ShiftKeyAlwaysCommitUppercaseCharacters=true commits 'A' on Shift+'A'");
            KeyKeyStepResult rCapsShiftLo = pressVkChecked('A', capsAndShift);
            Expect(rCapsShiftLo.handled && rCapsShiftLo.committedText == L"a",
                   "Section 39f: ShiftKeyAlwaysCommitUppercaseCharacters=true commits 'a' on Caps+Shift+'A'");
        }

        // 39g. Issue #26: SmartMandarin & TraditionalMandarin commit uppercase 'A' (not 'ㄇ') under Caps Lock ON.
        Expect(rt39.setPrimaryInputMethod("SmartMandarin"), "Section 39g: switched to SmartMandarin");
        s39->clearComposition();
        {
            KeyKeyStepResult smCaps = pressVkChecked('A', capsOn);
            Expect(smCaps.handled && smCaps.committedText == L"A" && !s39->isComposing(),
                   "Section 39g: SmartMandarin Caps Lock ON + 'A' commits 'A' instead of Bopomofo 'ㄇ'");
        }
        Expect(rt39.setPrimaryInputMethod("TraditionalMandarin"), "Section 39g: switched to TraditionalMandarin");
        s39->clearComposition();
        {
            KeyKeyStepResult tmCaps = pressVkChecked('A', capsOn);
            Expect(tmCaps.handled && tmCaps.committedText == L"A" && !s39->isComposing(),
                   "Section 39g: TraditionalMandarin Caps Lock ON + 'A' commits 'A' instead of Bopomofo 'ㄇ'");
        }

        // 39h. Issue #23 Part 1: Real shipped KeyKeyLexicon.klm OneKey `c` lookup (`chda` and 2-key Quick `cha`)
        //      verifies exact Cangjie 白 does NOT shadow Quick 香, Jyutping appears ahead of Yale, and Bopomofo shows in SmartMandarin.
        auto findCandStartingWith = [](const std::vector<std::wstring>& cands, wchar_t ch) -> std::wstring {
            for (const auto& c : cands) {
                if (!c.empty() && c[0] == ch) return c;
            }
            return L"";
        };
        Expect(rt39.setPrimaryInputMethod("SmartCantonese"), "Section 39h: switched to SmartCantonese (Jyutping)");
        s39->clearComposition();
        {
            pressVkChecked(VK_OEM_3, plain);
            KeyKeyStepResult okHda;
            for (UINT vk : {UINT('C'), UINT('H'), UINT('D'), UINT('A')}) {
                okHda = pressVkChecked(vk, plain);
            }
            std::wstring xiangHda = findCandStartingWith(okHda.candidates, L'\u9999');
            size_t posJp = xiangHda.find(L"\u7CB5\u62FC:");
            size_t posYale = xiangHda.find(L"\u8036\u9B6F:");
            Expect(okHda.candidateVisible && !xiangHda.empty() &&
                   posJp != std::wstring::npos && posYale != std::wstring::npos && posJp < posYale,
                   "Section 39h: Real-lexicon OneKey `chda` in SmartCantonese Jyutping lists 粵拼: ahead of 耶魯: for 香");
            pressVkChecked(VK_ESCAPE, plain);

            pressVkChecked(VK_OEM_3, plain);
            KeyKeyStepResult okHa;
            for (UINT vk : {UINT('C'), UINT('H'), UINT('A')}) {
                okHa = pressVkChecked(vk, plain);
            }
            std::wstring xiangHa = findCandStartingWith(okHa.candidates, L'\u9999');
            Expect(okHa.candidateVisible && !okHa.candidates.empty() && okHa.candidates[0][0] == L'\u767D' &&
                   !xiangHa.empty() &&
                   xiangHa.find(L"\u7CB5\u62FC:") != std::wstring::npos &&
                   xiangHa.find(L"\u8036\u9B6F:") != std::wstring::npos,
                   "Section 39h: Real-lexicon OneKey `cha` keeps Cangjie 白 #1 and appends 2-key Quick 香 with 粵拼: & 耶魯:");
            pressVkChecked(VK_ESCAPE, plain);
        }
        Expect(rt39.setPrimaryInputMethod("SmartMandarin"), "Section 39h: switched to SmartMandarin");
        s39->clearComposition();
        {
            pressVkChecked(VK_OEM_3, plain);
            KeyKeyStepResult okMandHda;
            for (UINT vk : {UINT('C'), UINT('H'), UINT('D'), UINT('A')}) {
                okMandHda = pressVkChecked(vk, plain);
            }
            std::wstring xiangMandHda = findCandStartingWith(okMandHda.candidates, L'\u9999');
            Expect(okMandHda.candidateVisible && !xiangMandHda.empty() &&
                   xiangMandHda.find(L"\u6CE8\u97F3:") != std::wstring::npos,
                   "Section 39h: Real-lexicon OneKey `chda` in SmartMandarin includes 注音: for 香");
            pressVkChecked(VK_ESCAPE, plain);

            pressVkChecked(VK_OEM_3, plain);
            KeyKeyStepResult okMandHa;
            for (UINT vk : {UINT('C'), UINT('H'), UINT('A')}) {
                okMandHa = pressVkChecked(vk, plain);
            }
            std::wstring xiangMandHa = findCandStartingWith(okMandHa.candidates, L'\u9999');
            Expect(okMandHa.candidateVisible && !xiangMandHa.empty() &&
                   xiangMandHa.find(L"\u6CE8\u97F3:") != std::wstring::npos,
                   "Section 39h: Real-lexicon OneKey `cha` in SmartMandarin surfaces 2-key Quick 香 with 注音:");
            pressVkChecked(VK_ESCAPE, plain);
        }

        s39->clearComposition();
        s39->deactivate();
    }

    // 42. v1.0.32 (Issue #34): Opt-in CommitRawAsciiOnShiftToggle across all 4 IM families,
    //     Full-Width conversion, Generic Shift+Enter parity, and strict caller isolation.
    {
        std::filesystem::path c42User = tempUser / "Issue34ShiftRawAsciiV1032";
        std::filesystem::create_directories(c42User, ec);
        auto writePlist42 = [&](bool commitRaw, bool capsAlpha = false) {
            std::ofstream pfs(c42User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                << "  <key>CommitRawAsciiOnShiftToggle</key><string>" << (commitRaw ? "true" : "false") << "</string>\n"
                << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>" << (capsAlpha ? "true" : "false") << "</string>\n"
                << "</dict></plist>\n";
        };
        writePlist42(false);

        KeyKeyEngineRuntime rt42(dataDir, c42User.wstring(), "zh_HK", false);
        Expect(rt42.isInitialized(), "Section 42: v1.0.32 runtime initialized");
        Expect(!rt42.appearanceSettings().commitRawAsciiOnShiftToggle,
               "Section 42: CommitRawAsciiOnShiftToggle defaults/loads false");
        auto s42 = rt42.createSession();
        s42->activate();

        BYTE plain[256] = {};
        BYTE shiftOnly[256] = {};
        shiftOnly[VK_SHIFT] = 0x80;

        auto tapBareShift = [&]() -> KeyKeyStepResult {
            KeyKeyStepResult dnTest = s42->handleVirtualKey(VK_SHIFT, 0, shiftOnly, false, true);
            Expect(!dnTest.handled, "Section 42: OnTestKeyDown(VK_SHIFT) does not eat Shift keydown");
            KeyKeyStepResult upTest = s42->handleVirtualKey(VK_SHIFT, 0, plain, true, true);
            Expect(upTest.handled, "Section 42: OnTestKeyUp(VK_SHIFT) eats Shift tap");
            return s42->handleVirtualKey(VK_SHIFT, 0, plain, true, false);
        };

        // 42a. CommitRawAsciiOnShiftToggle=false preserves classic Chinese residue commit on bare Shift.
        for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult classicShift = tapBareShift();
        Expect(classicShift.handled && classicShift.committedText == L"\u6211" && s42->isAlphanumericMode(),
               "Section 42a: CommitRawAsciiOnShiftToggle=false keeps classic Chinese residue (我) on bare Shift");
        tapBareShift(); // back to Chinese
        Expect(!s42->isAlphanumericMode(), "Section 42a: Second bare Shift returns to Chinese mode");

        // 42b. Enable CommitRawAsciiOnShiftToggle=true: SmartCantonese 'git' -> Shift -> 'hub' => 'github'
        writePlist42(true);
        rt42.checkAndReloadConfigIfNeeded(true);
        Expect(rt42.appearanceSettings().commitRawAsciiOnShiftToggle,
               "Section 42b: Live reload picks up CommitRawAsciiOnShiftToggle=true");

        for (UINT vk : {UINT('G'), UINT('I'), UINT('T')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult rawShift = tapBareShift();
        Expect(rawShift.handled && rawShift.committedText == L"git" &&
                   !s42->isComposing() && !s42->isCandidateVisible() && s42->isAlphanumericMode(),
               "Section 42b: SmartCantonese 'git' + bare Shift commits 'git' and enters English mode");
        KeyKeyStepResult hPass = s42->handleVirtualKey('H', 0, plain, false, true);
        Expect(!hPass.handled, "Section 42b: Subsequent 'H' passes straight through in English mode");
        tapBareShift(); // back to Chinese
        Expect(!s42->isAlphanumericMode(), "Section 42b: Second bare Shift returns to Chinese mode");

        // Pinned Chinese prefix + raw ASCII tail in SmartCantonese (`我` + `git` + Shift -> `我git`):
        // On 'ngogit', candidate #0 is 2-syllable '我結' while single-char '我' (spanning 0..3 only)
        // is on Page 1; selecting '我' leaves 'git' (3..6) unpinned so Shift commits '我git'.
        KeyKeyStepResult ngogitStep;
        for (UINT vk : {UINT('N'), UINT('G'), UINT('O'), UINT('G'), UINT('I'), UINT('T')}) {
            ngogitStep = s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        size_t ngoIdx = ngogitStep.candidates.size();
        for (size_t i = 0; i < ngogitStep.candidates.size(); ++i) {
            if (ngogitStep.candidates[i] == L"\u6211") {
                ngoIdx = i;
                break;
            }
        }
        Expect(ngoIdx < ngogitStep.candidates.size(),
               "Section 42b: SmartCantonese 'ngogit' exposes single-char candidate 我 on Page 1");
        if (ngoIdx < ngogitStep.candidates.size()) {
            s42->selectCandidateAtPageIndex(ngoIdx);
        }
        Expect(s42->isComposing(),
               "Section 42b: Pinning single-char 我 on 'ngogit' leaves trailing 'git' active in composition");
        KeyKeyStepResult pinnedRawShift = tapBareShift();
        Expect(pinnedRawShift.handled && pinnedRawShift.committedText == L"\u6211git" && s42->isAlphanumericMode(),
               "Section 42b: SmartCantonese pinned 我 + git + bare Shift commits 我git");
        tapBareShift();

        // Full-Width mode converts ASCII on bare Shift raw commit (`hk` -> `ｈｋ`)
        s42->setFullWidthMode(true);
        s42->handleVirtualKey('H', 0, plain, false, false);
        s42->handleVirtualKey('K', 0, plain, false, false);
        KeyKeyStepResult fwRawShift = tapBareShift();
        Expect(fwRawShift.handled && fwRawShift.committedText == L"\uFF48\uFF4B" && s42->isAlphanumericMode(),
               "Section 42b: Full-Width mode converts Shift raw commit hk -> ｈｋ");
        s42->setFullWidthMode(false);
        tapBareShift();

        // 42c. Generic (.cin) families: Cangjie, Quick (2-key panel open), RelaxHK + Generic Shift+Enter parity
        Expect(rt42.setPrimaryInputMethod("Generic-cj-cin"), "Section 42c: switch to Generic-cj-cin");
        for (UINT vk : {UINT('G'), UINT('I'), UINT('T')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult cjShift = tapBareShift();
        Expect(cjShift.handled && cjShift.committedText == L"git" && s42->isAlphanumericMode(),
               "Section 42c: Generic-cj-cin 'git' + bare Shift commits 'git' and switches to English");
        tapBareShift();

        // Always-on Generic Shift+Enter commits 'git' and stays in Chinese mode
        for (UINT vk : {UINT('G'), UINT('I'), UINT('T')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult cjShiftEnterTest = s42->handleVirtualKey(VK_RETURN, 0, shiftOnly, false, true);
        KeyKeyStepResult cjShiftEnter = s42->handleVirtualKey(VK_RETURN, 0, shiftOnly, false, false);
        Expect(cjShiftEnterTest.handled && cjShiftEnter.handled &&
                   cjShiftEnter.committedText == L"git" && !s42->isAlphanumericMode(),
               "Section 42c: Generic-cj-cin 'git' + Shift+Enter commits 'git' and stays in Chinese mode");

        Expect(rt42.setPrimaryInputMethod("Generic-simplex-cin"), "Section 42c: switch to Generic-simplex-cin");
        s42->handleVirtualKey('N', 0, plain, false, false);
        s42->handleVirtualKey('L', 0, plain, false, false);
        Expect(s42->isCandidateVisible(), "Section 42c: Quick 2-key candidate panel open");
        KeyKeyStepResult quickShift = tapBareShift();
        Expect(quickShift.handled && quickShift.committedText == L"nl" &&
                   !s42->isCandidateVisible() && s42->isAlphanumericMode(),
               "Section 42c: Quick 2-key open panel + bare Shift commits 'nl' and switches to English");
        tapBareShift();

        Expect(rt42.setPrimaryInputMethod("Generic-Relaxhk-cin"), "Section 42c: switch to Generic-Relaxhk-cin");
        for (UINT vk : {UINT('G'), UINT('I'), UINT('T')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult relaxShift = tapBareShift();
        Expect(relaxShift.handled && relaxShift.committedText == L"git" && s42->isAlphanumericMode(),
               "Section 42c: Generic-Relaxhk-cin 'git' + bare Shift commits 'git' and switches to English");
        tapBareShift();

        // 42d. SmartMandarin & TraditionalMandarin: 'git', Tone-1 Space ('ji there' & 'ji '), Backspace dismissal,
        //      and Generic-stroke5-cin physical Numpad raw keys ('94').
        Expect(rt42.setPrimaryInputMethod("SmartMandarin"), "Section 42d: switch to SmartMandarin");
        for (UINT vk : {UINT('G'), UINT('I'), UINT('T')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult mandShift = tapBareShift();
        Expect(mandShift.handled && mandShift.committedText == L"git" && s42->isAlphanumericMode(),
               "Section 42d: SmartMandarin 'git' + bare Shift commits 'git' and switches to English");
        tapBareShift();

        // SmartMandarin Tone-1 KEY_SPACE preserves trailing space (`ji ` + `there` -> `ji there`)
        for (UINT vk : {UINT('J'), UINT('I'), UINT(VK_SPACE), UINT('T'), UINT('H'), UINT('E'), UINT('R'), UINT('E')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        Expect(s42->isComposing(), "Section 42d: SmartMandarin 'ji there' stays composing before bare Shift");
        KeyKeyStepResult mandSpaceShift = tapBareShift();
        Expect(mandSpaceShift.handled && mandSpaceShift.committedText == L"ji there" && s42->isAlphanumericMode(),
               "Section 42d: SmartMandarin Tone-1 Space 'ji there' + bare Shift commits 'ji there'");
        tapBareShift();

        // TraditionalMandarin Tone-1 KEY_SPACE -> open candidate popup rescues 'ji ', while Backspace + '4' yields 'ji4'
        Expect(rt42.setPrimaryInputMethod("TraditionalMandarin"), "Section 42d: switch to TraditionalMandarin");
        for (UINT vk : {UINT('J'), UINT('I'), UINT(VK_SPACE)}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        Expect(s42->isCandidateVisible() && s42->isComposing(),
               "Section 42d: TraditionalMandarin 'ji ' opens homophone candidate popup");
        KeyKeyStepResult tradSpaceShift = tapBareShift();
        Expect(tradSpaceShift.handled && tradSpaceShift.committedText == L"ji " && s42->isAlphanumericMode(),
               "Section 42d: TraditionalMandarin Tone-1 Space 'ji ' + bare Shift commits 'ji '");
        tapBareShift();

        for (UINT vk : {UINT('J'), UINT('I'), UINT(VK_SPACE)}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        Expect(s42->isCandidateVisible(), "Section 42d: TraditionalMandarin 'ji ' popup reopened before Backspace");
        s42->handleVirtualKey(VK_BACK, 0, plain, false, false);
        Expect(!s42->isCandidateVisible() && s42->isComposing(),
               "Section 42d: Backspace closes TraditionalMandarin popup and returns to bpmf editing");
        s42->handleVirtualKey('4', 0, plain, false, false);
        Expect(s42->isCandidateVisible(), "Section 42d: TraditionalMandarin 'ji4' opens homophone popup");
        KeyKeyStepResult tradDismissShift = tapBareShift();
        Expect(tradDismissShift.handled && tradDismissShift.committedText == L"ji4" && s42->isAlphanumericMode(),
               "Section 42d: TraditionalMandarin Backspace + '4' commits 'ji4' without phantom space");
        tapBareShift();

        // Generic-stroke5-cin with UseNumpadStrokeKeys=true preserves physical Numpad digits '94' on Shift & Shift+Enter
        {
            std::ofstream strokePlist(c42User / "com.keykeywin.KeyKey.Generic-stroke5-cin.plist", std::ios::binary);
            strokePlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<plist version=\"1.0\"><dict>"
                           "<key>UseNumpadStrokeKeys</key><string>true</string>"
                           "<key>ComposeWhileTyping</key><string>true</string>"
                           "</dict></plist>\n";
        }
        rt42.checkAndReloadConfigIfNeeded(true);
        Expect(rt42.setPrimaryInputMethod("Generic-stroke5-cin"), "Section 42d: switch to Generic-stroke5-cin");
        s42->handleVirtualKey(VK_NUMPAD9, 0, plain, false, false);
        s42->handleVirtualKey(VK_NUMPAD4, 0, plain, false, false);
        Expect(s42->isComposing(), "Section 42d: Stroke5 Numpad 9,4 is composing");
        KeyKeyStepResult npShift = tapBareShift();
        Expect(npShift.handled && npShift.committedText == L"94" && s42->isAlphanumericMode(),
               "Section 42d: Stroke5 UseNumpadStrokeKeys Numpad 9,4 + bare Shift commits '94'");
        tapBareShift();

        s42->handleVirtualKey(VK_NUMPAD9, 0, plain, false, false);
        s42->handleVirtualKey(VK_NUMPAD4, 0, plain, false, false);
        Expect(s42->isComposing(), "Section 42d: Stroke5 Numpad 9,4 is composing before Shift+Enter");
        KeyKeyStepResult npShiftEnter = s42->handleVirtualKey(VK_RETURN, 0, shiftOnly, false, false);
        Expect(npShiftEnter.handled && npShiftEnter.committedText == L"94" && !s42->isAlphanumericMode(),
               "Section 42d: Stroke5 UseNumpadStrokeKeys Numpad 9,4 + Shift+Enter commits '94' and stays in Chinese");

        // 42e. Strict caller isolation when CommitRawAsciiOnShiftToggle=true:
        //      commitDirectText, cycleInputMethodWithToast (Ctrl+\), and non-Shift toggleAlphanumericModeWithToast(false)
        //      MUST commit Chinese residue (never raw ASCII), and CapsLock mid-Generic still discards cleanly (HNG-6).
        Expect(rt42.setPrimaryInputMethod("SmartCantonese"), "Section 42e: switch to SmartCantonese");
        for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult directRes = s42->commitDirectText(L"\uFF0C");
        Expect(directRes.committedText == L"\u6211\uFF0C",
               "Section 42e: commitDirectText keeps Chinese residue 我， even when CommitRawAsciiOnShiftToggle=true");

        for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult barToggle = s42->toggleAlphanumericModeWithToast(false);
        Expect(barToggle.committedText == L"\u6211" && s42->isAlphanumericMode(),
               "Section 42e: Floating Bar toggleAlphanumericModeWithToast(false) keeps Chinese residue 我");
        s42->setAlphanumericMode(false);

        for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
            s42->handleVirtualKey(vk, 0, plain, false, false);
        }
        KeyKeyStepResult cycleRes = s42->cycleInputMethodWithToast();
        Expect(cycleRes.committedText == L"\u6211",
               "Section 42e: Ctrl+\\ cycleInputMethodWithToast keeps Chinese residue 我");

        Expect(rt42.setPrimaryInputMethod("Generic-cj-cin"), "Section 42e: switch to Generic-cj-cin for CapsLock check");
        s42->handleVirtualKey('G', 0, plain, false, false);
        s42->handleVirtualKey('I', 0, plain, false, false);
        writePlist42(true, true);
        rt42.checkAndReloadConfigIfNeeded(true);
        BYTE capsKs[256] = {};
        capsKs[VK_CAPITAL] = 0x81;
        KeyKeyStepResult capsRes = s42->handleVirtualKey(VK_CAPITAL, 0, capsKs, false, false);
        Expect(capsRes.committedText.empty() && !s42->isComposing(),
               "Section 42e: CapsLock mid-Generic still discards radicals cleanly (HNG-6)");

        s42->clearComposition();
        s42->deactivate();
    }

    // 43. v1.0.34 Standalone Orthodox HK EDB-Compliant Hanyu Pinyin (漢語拼音)
    {
        std::filesystem::path pyUser = tempUser / "v1034_hanyu_pinyin_user";
        std::filesystem::create_directories(pyUser, ec);

        KeyKeyEngineRuntime rtPy(dataDir, pyUser.wstring(), "zh_HK", false);
        Expect(rtPy.isInitialized(), "Section 43: Runtime initialized for HanyuPinyin tests");
        // Default IM MUST stay SmartCantonese (never hijacked by HanyuPinyin)
        Expect(rtPy.primaryInputMethod() == "SmartCantonese",
               "Section 43: Fresh user PrimaryInputMethod remains SmartCantonese");

        Expect(rtPy.setPrimaryInputMethod("HanyuPinyin"), "Section 43: Select HanyuPinyin");
        auto sPy = rtPy.createSession();
        sPy->activate();

        auto typeWordAndExpectTop = [&](const std::string& keys, const std::wstring& expected, const char* label) {
            sPy->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sPy, keys, committed, res);
            Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == expected,
                   std::string("Section 43: ") + label + " top candidate matches");
            sPy->clearComposition();
        };

        // HK EDB 《常用字字形表》 + 《普通話異讀詞審音表》 Putonghua benchmarks on cooked KLM
        typeWordAndExpectTop("laji", L"\u5783\u573E", "laji -> 垃圾 (Putonghua, not Taiwan lese)");
        typeWordAndExpectTop("weisheng", L"\u885E\u751F", "weisheng -> 衞生 (HK EDB glyph)");
        typeWordAndExpectTop("mianbao", L"\u9EAA\u5305", "mianbao -> 麪包 (HK EDB glyph)");
        typeWordAndExpectTop("limian", L"\u88CF\u9762", "limian -> 裏面 (HK EDB glyph)");
        typeWordAndExpectTop("xingqi", L"\u661F\u671F", "xingqi -> 星期");
        typeWordAndExpectTop("zhaoji", L"\u7740\u6025", "zhaoji -> 着急 (reading-split 着)");
        typeWordAndExpectTop("zhuming", L"\u8457\u540D", "zhuming -> 著名 (reading-split 著)");
        typeWordAndExpectTop("xi'an", L"\u897F\u5B89", "xi'an -> 西安 (隔音符號)");
        typeWordAndExpectTop("nv", L"\u5973", "nv -> 女 (strict ü=v)");

        // Strict Taiwan Guoyu `lese` must NOT surface `垃圾`
        {
            sPy->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sPy, "lese", committed, res);
            bool hasLaji = false;
            for (const auto& c : res.candidates) {
                if (c == L"\u5783\u573E") hasLaji = true;
            }
            Expect(!hasLaji, "Section 43: Taiwan Guoyu 'lese' must NOT return 垃圾");
            sPy->clearComposition();
        }

        // Strict 《漢語拼音方案》 orthography: reject non-standard `jv` and 簡拼 `nh`
        for (const char* bad : {"jv", "qv", "xv", "yv", "nh"}) {
            sPy->clearComposition();
            bool beeped = false;
            for (const char* p = bad; *p; ++p) {
                KeyKeyStepResult st = sPy->handleOVKey(static_cast<unsigned int>(*p), 0);
                if (st.beep) beeped = true;
            }
            Expect(beeped, std::string("Section 43: Non-orthodox '") + bad + "' rejected with beep");
            sPy->clearComposition();
        }

        // Full ASCII OnTestKeyDown == OnKeyDown.handled bijection sweep on HanyuPinyin (idle & composing)
        {
            BYTE plain[256] = {};
            bool bijectionOk = true;
            for (int phase = 0; phase < 2 && bijectionOk; ++phase) {
                for (UINT vk = 'A'; vk <= 'Z'; ++vk) {
                    sPy->clearComposition();
                    if (phase == 1) {
                        sPy->handleVirtualKey('N', 0, plain, false, false);
                        sPy->handleVirtualKey('I', 0, plain, false, false);
                    }
                    bool pred = sPy->handleVirtualKey(vk, 0, plain, false, true).handled;
                    KeyKeyStepResult act = sPy->handleVirtualKey(vk, 0, plain, false, false);
                    if (pred != act.handled) {
                        bijectionOk = false;
                        break;
                    }
                }
            }
            Expect(bijectionOk, "Section 43: HanyuPinyin testVirtualKey == handleVirtualKey.handled bijection");
            sPy->clearComposition();
        }

        // PhraseBridge @PINYIN:<char> & pinyin: custom phrase roundtrip
        {
            std::wstring pyDbPath = (pyUser / "OVIMMandarinPackage" / "SmartMandarinUserData.db").wstring();
            std::wstring sysDbPath = (std::filesystem::path(dataDir) / "Databases" / "KeyKey.db").wstring();
            wchar_t rbuf[256] = {};
            int rlen = KeyKeyPhrase_GetReadingsForChar(sysDbPath.c_str(), L"@PINYIN:\u885E", rbuf, 256);
            Expect(rlen > 0 && std::wstring(rbuf).find(L"w\u00E8i") != std::wstring::npos,
                   "Section 43: KeyKeyPhrase_GetReadingsForChar(@PINYIN:衞) returns diacritic wèi");
            Expect(KeyKeyPhrase_AddOrUpdate(pyDbPath.c_str(), L"\u9999\u6C5F", L"pinyin:xiang1 jiang1") == 1,
                   "Section 43: KeyKeyPhrase_AddOrUpdate accepts pinyin: custom phrase");
        }

        sPy->deactivate();
    }

    // 44. v1.0.35 BlendedMixed IME (倉頡＋粵語＋英譯) & Global EnableEnglishTranslation Mode
    {
        std::filesystem::path mixUser = tempUser / "v1035_blended_mixed_user";
        std::filesystem::create_directories(mixUser, ec);

        KeyKeyEngineRuntime rtMix(dataDir, mixUser.wstring(), "zh_HK", false);
        Expect(rtMix.isInitialized(), "Section 44: Runtime initialized for v1.0.35 BlendedMixed tests");
        Expect(rtMix.primaryInputMethod() == "SmartCantonese",
               "Section 44: Fresh user default remains SmartCantonese");

        std::wstring mixNameHk, mixNameCn, mixNameEn;
        for (const auto& m : rtMix.availableInputMethods()) {
            if (m.identifier == "BlendedMixed") mixNameHk = m.localizedName;
        }
        {
            KeyKeyEngineRuntime rtCn(dataDir, mixUser.wstring(), "zh_CN", false);
            for (const auto& m : rtCn.availableInputMethods()) {
                if (m.identifier == "BlendedMixed") mixNameCn = m.localizedName;
            }
            KeyKeyEngineRuntime rtEn(dataDir, mixUser.wstring(), "en", false);
            for (const auto& m : rtEn.availableInputMethods()) {
                if (m.identifier == "BlendedMixed") mixNameEn = m.localizedName;
            }
        }
        Expect(mixNameHk == L"\u6DF7\u5408\u8F38\u5165\uFF08\u5009\u9821\uFF0B\u7CB5\u8A9E\uFF0B\u82F1\u8B6F\uFF09" &&
               mixNameCn == L"\u6DF7\u5408\u8F93\u5165\uFF08\u4ED3\u9889\uFF0B\u7CA4\u8BED\uFF0B\u82F1\u8BD1\uFF09" &&
               mixNameEn == L"Mixed (Cangjie + Cantonese + EN)",
               "Section 44: BlendedMixed trilingual localized names match");

        Expect(rtMix.setPrimaryInputMethod("BlendedMixed"), "Section 44: Select BlendedMixed");
        auto sMix = rtMix.createSession();
        sMix->activate();

        // 44a. `oi` -> exact CJ3 `伐` #1 locked (`oi · 倉`), Cantonese `愛` (`oi · 粵`), dual preedit;
        //      `tlw` -> Cantonese `@CI:tlw` acronym `銅鑼灣` (`tlw · 粵`) surfaced on Page 1.
        {
            sMix->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sMix, "oi", committed, res);
            bool hasCantoOi = false;
            for (size_t i = 0; i < res.candidates.size(); ++i) {
                if (res.candidates[i] == L"\u611B" &&
                    i < res.candidateAnnotations.size() &&
                    res.candidateAnnotations[i].find(L"\u7CB5") != std::wstring::npos) {
                    hasCantoOi = true;
                }
            }
            Expect(res.composingText == L"\u4EBA\u6208" &&
                   res.candidateHeader == L"oi" &&
                   res.candidateVisible && !res.candidates.empty() &&
                   res.candidates[0] == L"\u4F10" &&
                   !res.candidateAnnotations.empty() &&
                   res.candidateAnnotations[0] == L"oi \u00B7 \u5009" &&
                   hasCantoOi,
                   "Section 44a: BlendedMixed 'oi' locks CJ3 伐 #1 with annotations and surfaces Cantonese 愛");
            KeyKeyStepResult sp = sMix->handleOVKey(OVKeyCode::Space, 0);
            Expect(sp.candidateVisible && sp.currentPage == 1 && sp.committedText.empty(),
                   "Section 44a: Default Space on multi-page BlendedMixed 'oi' flips to page 2");
            sMix->clearComposition();
            TypeKeys(*sMix, "oi", committed, res);
            KeyKeyStepResult sel1 = sMix->handleOVKey('1', 0);
            Expect(sel1.committedText == L"\u4F10", "Section 44a: Key '1' commits #1 Cangjie 伐");

            sMix->clearComposition();
            KeyKeyStepResult tlwRes;
            TypeKeys(*sMix, "tlw", committed, tlwRes);
            bool hasCantoTlw = false;
            for (size_t i = 0; i < tlwRes.candidates.size(); ++i) {
                if (tlwRes.candidates[i] == L"\u9285\u947C\u7063" &&
                    i < tlwRes.candidateAnnotations.size() &&
                    tlwRes.candidateAnnotations[i].find(L"\u7CB5") != std::wstring::npos) {
                    hasCantoTlw = true;
                }
            }
            Expect(tlwRes.composingText == L"\u5EFF\u4E2D\u7530" &&
                   tlwRes.candidateHeader == L"tlw" &&
                   tlwRes.candidateVisible && hasCantoTlw,
                   "Section 44a: BlendedMixed 'tlw' surfaces Cantonese acronym 銅鑼灣 with dual preedit");
            sMix->clearComposition();
        }

        // 44b. Real cooked `@E:` English -> Cantonese/HK benchmarks + Enter literal English
        auto expectBlendedEnglish = [&](const std::string& word, const std::wstring& expectedCand, const char* label) {
            sMix->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sMix, word, committed, res);
            bool found = false;
            for (size_t i = 0; i < res.candidates.size(); ++i) {
                if (res.candidates[i] == expectedCand &&
                    i < res.candidateAnnotations.size() &&
                    res.candidateAnnotations[i].find(L"\u82F1\u8B6F") != std::wstring::npos) {
                    found = true;
                    break;
                }
            }
            Expect(res.candidateVisible && found, std::string("Section 44b: BlendedMixed ") + label);
            sMix->clearComposition();
        };
        expectBlendedEnglish("but", L"\u4F46\u4FC2", "'but' -> 但係");
        expectBlendedEnglish("sometimes", L"\u6709\u6642", "'sometimes' -> 有時");
        expectBlendedEnglish("forget", L"\u5514\u8A18\u5F97", "'forget' -> 唔記得");
        expectBlendedEnglish("remember", L"\u8A18\u5F97", "'remember' -> 記得");
        expectBlendedEnglish("bread", L"\u9EAA\u5305", "'bread' -> 麪包 (HK glyph)");
        expectBlendedEnglish("lift", L"\U000282E2", "'lift' -> 𨋢 (HKSCS Plane-2 glyph)");

        {
            sMix->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sMix, "meeting", committed, res);
            KeyKeyStepResult ent = sMix->handleOVKey(OVKeyCode::Return, 0);
            Expect(ent.committedText == L"meeting", "Section 44b: Enter commits literal English 'meeting'");
        }

        // 44c. BlendedMixed OnTestKeyDown == OnKeyDown.handled bijection sweep
        {
            BYTE plain[256] = {};
            bool bijectionOk = true;
            for (int phase = 0; phase < 2 && bijectionOk; ++phase) {
                for (UINT vk = 'A'; vk <= 'Z'; ++vk) {
                    sMix->clearComposition();
                    if (phase == 1) {
                        sMix->handleVirtualKey('T', 0, plain, false, false);
                        sMix->handleVirtualKey('L', 0, plain, false, false);
                    }
                    bool pred = sMix->handleVirtualKey(vk, 0, plain, false, true).handled;
                    KeyKeyStepResult act = sMix->handleVirtualKey(vk, 0, plain, false, false);
                    if (pred != act.handled) {
                        bijectionOk = false;
                        break;
                    }
                }
            }
            Expect(bijectionOk, "Section 44c: BlendedMixed testVirtualKey == handleVirtualKey.handled bijection");
            sMix->clearComposition();
        }

        // 44e. v1.0.38 BlendedMixed Formula Upgrade on live cooked KeyKeyLexicon.klm:
        //      dual-code CJ3+CJ5 (`igp`/`iogp -> 應`, `dlwv`/`dllv -> 樓`), dynamic remaining-radical hints
        //      (`grmb -> 頡 (grmbc (+金) · 倉)`), `zx*`-only z-prefix, continuous email/URL/alphanum tokens,
        //      and idle post-digit half-width `:` / `.` / `,` pass-through (`12:30`, `3.14`).
        {
            auto checkTop = [&](const std::string& keys, const std::wstring& expectedCand,
                                const std::wstring& expectedPreedit, const char* label) {
                sMix->clearComposition();
                std::wstring committed;
                KeyKeyStepResult res;
                TypeKeys(*sMix, keys, committed, res);
                Expect(res.candidateVisible && !res.candidates.empty() &&
                           res.candidates[0] == expectedCand &&
                           (expectedPreedit.empty() || res.composingText == expectedPreedit),
                       std::string("Section 44e: ") + label);
                sMix->clearComposition();
            };
            checkTop("igp", L"\u61C9", L"\u6208\u571F\u5FC3", "CJ3 igp -> 應 (戈土心)");
            checkTop("iogp", L"\u61C9", L"\u6208\u4EBA\u571F\u5FC3", "CJ5 iogp -> 應 (戈人土心) in default CJ3 mode");
            checkTop("dlwv", L"\u6A13", L"\u6728\u4E2D\u7530\u5973", "CJ3 dlwv -> 樓 (木中田女)");
            checkTop("dllv", L"\u6A13", L"\u6728\u4E2D\u4E2D\u5973", "CJ5 dllv -> 樓 (木中中女) in default CJ3 mode");

            // Dynamic remaining-radical hint (`grmb` -> `頡` with `grmbc (+金) · 倉`)
            {
                sMix->clearComposition();
                std::wstring committed;
                KeyKeyStepResult res;
                TypeKeys(*sMix, "grmb", committed, res);
                bool foundHint = false;
                for (size_t i = 0; i < res.candidates.size() && i < res.candidateAnnotations.size(); ++i) {
                    if (res.candidates[i] == L"\u9821" &&
                        res.candidateAnnotations[i] == L"grmbc (+\u91D1) \u00B7 \u5009") {
                        foundHint = true;
                        break;
                    }
                }
                Expect(res.candidateVisible && foundHint,
                       "Section 44e: BlendedMixed 'grmb' surfaces 頡 with dynamic remaining-radical hint 'grmbc (+金) · 倉'");
                sMix->clearComposition();
            }

            // Continuous email & URL tokens (`tklau315@gmail.com`, `www.gov.hk`)
            for (const std::string& token : {std::string("tklau315@gmail.com"), std::string("www.gov.hk")}) {
                sMix->clearComposition();
                std::wstring committed;
                KeyKeyStepResult res;
                TypeKeys(*sMix, token, committed, res);
                KeyKeyStepResult ent = sMix->handleOVKey(OVKeyCode::Return, 0);
                std::wstring wtok(token.begin(), token.end());
                Expect(committed.empty() && ent.committedText == wtok,
                       std::string("Section 44e: Continuous token '") + token + "' commits verbatim");
            }

            // Idle post-digit half-width `:` and `.` pass-through (`12:30`, `3.14`) vs Chinese `。`
            {
                sMix->clearComposition();
                BYTE plain[256] = {};
                BYTE shift[256] = {};
                shift[VK_SHIFT] = 0x80;
                // Simulate pass-through digit '2' -> notePassThroughKey -> ':' passes through
                Expect(!sMix->handleVirtualKey('2', 0, plain, false, true).handled,
                       "Section 44e: Idle digit '2' passes through");
                sMix->notePassThroughKey('2', plain);
                Expect(!sMix->handleVirtualKey(VK_OEM_1, 0, shift, false, true).handled &&
                           !sMix->handleVirtualKey(VK_OEM_1, 0, shift, false, false).handled,
                       "Section 44e: Idle ':' immediately after digit passes through half-width (12:30)");

                sMix->notePassThroughKey('3', plain);
                Expect(!sMix->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, true).handled &&
                           !sMix->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, false).handled,
                       "Section 44e: Idle '.' immediately after digit passes through half-width (3.14)");

                sMix->resetPassThroughContext();
                KeyKeyStepResult zhPeriod = sMix->handleVirtualKey(VK_OEM_PERIOD, 0, plain, false, false);
                Expect(zhPeriod.handled && zhPeriod.committedText == L"\u3002",
                       "Section 44e: Idle '.' after context reset restores full-width 。");
            }
        }

        // 44f. v1.1.3 BlendedMixed Layer 3.5 post-exact 3..4-key Cangjie prefix tail (KeyKeyMac #6):
        //      verifies real cooked KeyKeyLexicon.klm with CangjieGeneration="5" surfaces #1 品 + all 9
        //      BIG5-HKSCS prefix completions for 'rrr', keeps #1 苖 & #2 銅鑼灣 ahead of prefix tail
        //      for 'tlw', and preserves BIG5-HKSCS default for 'but' -> 但係.
        {
            {
                std::ofstream bpl(mixUser / "com.keykeywin.KeyKey.BlendedMixed.plist", std::ios::binary);
                bpl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    << "<plist version=\"1.0\"><dict>\n"
                    << "  <key>CangjieGeneration</key><string>5</string>\n"
                    << "</dict></plist>\n";
            }
            rtMix.checkAndReloadConfigIfNeeded(true);
            sMix->activate();

            // rrr -> #1 品, all 9 expected BIG5-HKSCS prefix completions present, trailing EN 'rrr' last,
            // Enter commits 'rrr' from Page 1, Space flips 2-page list to Page 2.
            sMix->clearComposition();
            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*sMix, "rrr", committed, res);
            Expect(res.candidateVisible && !res.allCandidates.empty() &&
                       res.allCandidates[0] == L"\u54C1" &&
                       res.allCandidates.back() == L"rrr",
                   "Section 44f: BlendedMixed 'rrr' keeps #1 品 and trailing EN 'rrr'");
            const std::vector<std::wstring> expectedRrr = {
                L"\u54C1",          // 品
                L"\u55BF",          // 喿
                L"\U00020EDD",      // 𠻝
                L"\u563D",          // 嘽
                L"\u789E",          // 碞
                L"\u35CA",          // 㗊
                L"\u35C1",          // 㗁
                L"\u55A6",          // 喦
                L"\u5D52"           // 嵒
            };
            for (const auto& ch : expectedRrr) {
                Expect(std::find(res.allCandidates.begin(), res.allCandidates.end(), ch) != res.allCandidates.end(),
                       "Section 44f: BlendedMixed 'rrr' cooked KLM includes all 9 BIG5-HKSCS completions");
            }
            KeyKeyStepResult entRrr = sMix->handleOVKey(OVKeyCode::Return, 0);
            Expect(entRrr.committedText == L"rrr",
                   "Section 44f: BlendedMixed 'rrr' + Enter from Page 1 commits raw ASCII 'rrr'");

            sMix->clearComposition();
            committed.clear();
            TypeKeys(*sMix, "rrr", committed, res);
            KeyKeyStepResult pg2Rrr = sMix->handleOVKey(OVKeyCode::PageDown, 0);
            Expect(!pg2Rrr.candidates.empty() && pg2Rrr.candidates.back() == L"rrr" &&
                       !pg2Rrr.candidateAnnotations.empty() && pg2Rrr.candidateAnnotations.back() == L"EN",
                   "Section 44f: BlendedMixed 'rrr' Page 2 ends with EN 'rrr'");
            sMix->clearComposition();

            committed.clear();
            TypeKeys(*sMix, "rrr", committed, res);
            KeyKeyStepResult spRrr = sMix->handleOVKey(OVKeyCode::Space, 0);
            Expect(spRrr.candidateVisible && spRrr.currentPage == 1 && spRrr.committedText.empty(),
                   "Section 44f: Default BlendedMixed 'rrr' + Space flips 2-page list to Page 2");
            sMix->clearComposition();
            committed.clear();
            TypeKeys(*sMix, "rrr", committed, res);
            KeyKeyStepResult selRrr = sMix->handleOVKey('1', 0);
            Expect(selRrr.committedText == L"\u54C1",
                   "Section 44f: BlendedMixed 'rrr' + '1' commits locked #1 品");

            // tlw -> #1 苖, #2 銅鑼灣 strictly ahead of Layer 3.5 prefix tail (黄/蔞)
            sMix->clearComposition();
            committed.clear();
            TypeKeys(*sMix, "tlw", committed, res);
            auto itWong = std::find(res.allCandidates.begin(), res.allCandidates.end(), L"\u9EC4");
            auto itLau = std::find(res.allCandidates.begin(), res.allCandidates.end(), L"\u851E");
            Expect(res.candidateVisible && res.allCandidates.size() >= 4 &&
                       res.allCandidates[0] == L"\u82D6" &&
                       res.allCandidates[1] == L"\u9285\u947C\u7063" &&
                       itWong != res.allCandidates.end() && (itWong - res.allCandidates.begin()) >= 2 &&
                       itLau != res.allCandidates.end() && (itLau - res.allCandidates.begin()) >= 2,
                   "Section 44f: BlendedMixed 'tlw' preserves #1 苖 & #2 銅鑼灣 ahead of Layer 3.5 prefix tail");
            sMix->clearComposition();

            // but -> 但係 remains intact under BIG5-HKSCS default
            committed.clear();
            TypeKeys(*sMix, "but", committed, res);
            Expect(res.candidateVisible && !res.candidates.empty() &&
                       std::find(res.candidates.begin(), res.candidates.end(), L"\u4F46\u4FC2") != res.candidates.end(),
                   "Section 44f: BlendedMixed 'but' still surfaces 但係 under BIG5-HKSCS default");
            sMix->clearComposition();
        }

        // 44d. Mode 2: Global EnableEnglishTranslation=true across Quick 3, Stroke5, SmartCantonese, HanyuPinyin
        {
            std::ofstream pl(mixUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict>\n"
               << "  <key>PrimaryInputMethod</key><string>Generic-simplex-cin</string>\n"
               << "  <key>EnableEnglishTranslation</key><string>true</string>\n"
               << "</dict></plist>\n";
        }
        rtMix.checkAndReloadConfigIfNeeded(true);
        sMix->activate();
        {
            // Quick 3 (`Generic-simplex-cin`) 3rd-letter extension + Backspace round-trip (`b-u-t -> Backspace -> t`)
            sMix->clearComposition();
            BYTE ks[256] = {};
            KeyKeyStepResult res;
            for (UINT vk : {'B', 'U', 'T'}) {
                auto probe = sMix->handleVirtualKey(vk, 0, ks, false, true);
                Expect(probe.handled, "Section 44d: Quick 3 + EnableEnglishTranslation testOnly=true claims key");
                res = sMix->handleVirtualKey(vk, 0, ks, false, false);
                Expect(res.handled, "Section 44d: Quick 3 + EnableEnglishTranslation handleVirtualKey handles key");
            }
            Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == L"\u4F46\u4FC2",
                   "Section 44d: Quick 3 + EnableEnglishTranslation 'but' extends past 2 radicals to 但係");
            auto bsProbe = sMix->handleVirtualKey(VK_BACK, 0, ks, false, true);
            Expect(bsProbe.handled, "Section 44d: Quick 3 + EnableEnglishTranslation Backspace testOnly=true claims key");
            auto bsRes = sMix->handleVirtualKey(VK_BACK, 0, ks, false, false);
            Expect(bsRes.handled && !bsRes.beep && bsRes.candidateVisible && !bsRes.candidates.empty(),
                   "Section 44d: Quick 3 Backspace from 'but' reopens 2-radical Quick panel for 'bu'");
            auto reTProbe = sMix->handleVirtualKey('T', 0, ks, false, true);
            Expect(reTProbe.handled, "Section 44d: Quick 3 re-typing 'T' after Backspace testOnly=true claims key");
            auto reTRes = sMix->handleVirtualKey('T', 0, ks, false, false);
            Expect(reTRes.handled && !reTRes.beep && reTRes.candidateVisible &&
                       !reTRes.candidates.empty() && reTRes.candidates[0] == L"\u4F46\u4FC2",
                   "Section 44d: Quick 3 re-typing 'T' after Backspace immediately restores 'but' -> 但係");
            sMix->clearComposition();
        }
        {
            // Stroke5 (`Generic-stroke5-cin`) non-stroke words including 2-letter `'o'` words (`go`, `to`, `forget`)
            Expect(rtMix.setPrimaryInputMethod("Generic-stroke5-cin"), "Section 44d: Switch to Stroke5");
            sMix->activate();
            BYTE ks[256] = {};
            KeyKeyStepResult res;
            for (UINT vk : {'G', 'O'}) {
                auto probe = sMix->handleVirtualKey(vk, 0, ks, false, true);
                Expect(probe.handled, "Section 44d: Stroke5 + EnableEnglishTranslation 'go' testOnly=true claims key");
                res = sMix->handleVirtualKey(vk, 0, ks, false, false);
                Expect(res.handled && !res.beep, "Section 44d: Stroke5 + EnableEnglishTranslation 'go' handles key");
            }
            Expect(res.candidateVisible && !res.candidates.empty() &&
                       std::find(res.candidates.begin(), res.candidates.end(), L"\u53BB") != res.candidates.end() &&
                       std::find(res.allCandidates.begin(), res.allCandidates.end(), L"go") != res.allCandidates.end(),
                   "Section 44d: Stroke5 + EnableEnglishTranslation 'go' enters English translation (去 + EN 'go') instead of 'g*' wildcard");
            sMix->clearComposition();
            for (UINT vk : {'F', 'O', 'R', 'G', 'E', 'T'}) {
                auto probe = sMix->handleVirtualKey(vk, 0, ks, false, true);
                Expect(probe.handled, "Section 44d: Stroke5 + EnableEnglishTranslation testOnly=true claims key");
                res = sMix->handleVirtualKey(vk, 0, ks, false, false);
                Expect(res.handled, "Section 44d: Stroke5 + EnableEnglishTranslation handleVirtualKey handles key");
            }
            Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == L"\u5514\u8A18\u5F97",
                   "Section 44d: Stroke5 + EnableEnglishTranslation 'forget' -> 唔記得");
            sMix->clearComposition();
        }
        {
            // SmartCantonese: `forget` -> `唔記得` (including testOnly=true VK probe)
            Expect(rtMix.setPrimaryInputMethod("SmartCantonese"), "Section 44d: Switch to SmartCantonese");
            sMix->activate();
            BYTE ks[256] = {};
            KeyKeyStepResult res;
            for (UINT vk : {'F', 'O', 'R', 'G', 'E', 'T'}) {
                auto probe = sMix->handleVirtualKey(vk, 0, ks, false, true);
                Expect(probe.handled, "Section 44d: SmartCantonese + EnableEnglishTranslation testOnly=true claims key");
                res = sMix->handleVirtualKey(vk, 0, ks, false, false);
                Expect(res.handled, "Section 44d: SmartCantonese + EnableEnglishTranslation handleVirtualKey handles key");
            }
            Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == L"\u5514\u8A18\u5F97",
                   "Section 44d: SmartCantonese + EnableEnglishTranslation 'forget' -> 唔記得");
            sMix->clearComposition();
        }
        {
            // HanyuPinyin: `forget` -> `唔記得` (including testOnly=true VK probe)
            Expect(rtMix.setPrimaryInputMethod("HanyuPinyin"), "Section 44d: Switch to HanyuPinyin");
            sMix->activate();
            BYTE ks[256] = {};
            KeyKeyStepResult res;
            for (UINT vk : {'F', 'O', 'R', 'G', 'E', 'T'}) {
                auto probe = sMix->handleVirtualKey(vk, 0, ks, false, true);
                Expect(probe.handled, "Section 44d: HanyuPinyin + EnableEnglishTranslation testOnly=true claims key");
                res = sMix->handleVirtualKey(vk, 0, ks, false, false);
                Expect(res.handled, "Section 44d: HanyuPinyin + EnableEnglishTranslation handleVirtualKey handles key");
            }
            Expect(res.candidateVisible && !res.candidates.empty() && res.candidates[0] == L"\u5514\u8A18\u5F97",
                   "Section 44d: HanyuPinyin + EnableEnglishTranslation 'forget' -> 唔記得");
            sMix->clearComposition();
        }

        sMix->deactivate();
    }

    // 45. v1.1.1 Real Cooked `Generic-Relaxhk-cin` Word-Selector Continuity & `VK_F2` Associated Dismiss
    {
        std::filesystem::path u45 = tempUser / "v111_relaxhk_real_klm";
        std::filesystem::create_directories(u45, ec);
        {
            std::ofstream pl(u45 / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict>\n"
               << "  <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\n"
               << "  <key>EnableEnglishTranslation</key><string>false</string>\n"
               << "  <key>AssociatedPhraseMode</key><string>Cantonese</string>\n"
               << "  <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n"
               << "</dict></plist>\n";
        }
        {
            std::ofstream gpl(u45 / "com.keykeywin.KeyKey.Generic-Relaxhk-cin.plist", std::ios::binary);
            gpl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>ComposeWhileTyping</key><string>true</string>\n"
                << "  <key>MaximumRadicalLength</key><string>20</string>\n"
                << "  <key>ClearReadingBufferAtCompositionError</key><string>false</string>\n"
                << "  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\n"
                << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime rt45(dataDir, u45.wstring(), "zh_HK", false);
        Expect(rt45.isInitialized(), "Section 45: Cooked KLM runtime initialized for Generic-Relaxhk-cin v1.1.1 test");
        auto s45 = rt45.createSession();
        Expect(s45 != nullptr, "Section 45: Session created");
        if (s45) {
            s45->activate();
            BYTE plain45[256] = {};

            // (a) "cheung": 'c' stays closed (len < 2, no 1-char exact), then 'ch' -> 'che' -> 'cheu' -> 'cheun' -> 'cheung'
            //     must keep candidateVisible == true across every intermediate prefix gap!
            const UINT cheungKeys[] = {'C', 'H', 'E', 'U', 'N', 'G'};
            for (size_t i = 0; i < 6; ++i) {
                auto st = s45->handleVirtualKey(cheungKeys[i], 0, plain45, false, false);
                Expect(st.handled && !st.beep, "Section 45: Relaxhk 'cheung' key handled cleanly without beep");
                if (i == 0) {
                    Expect(!st.candidateVisible, "Section 45: Relaxhk 1-char non-exact 'c' stays closed");
                } else {
                    Expect(st.candidateVisible && !st.candidates.empty(),
                           "Section 45: Relaxhk 'cheung' keeps candidateVisible alive at step " + std::to_string(i));
                }
            }
            s45->handleVirtualKey(VK_ESCAPE, 0, plain45, false, false);

            // (b) "jeung": 'j' stays closed, then 'je' -> 'jeu' -> 'jeun' -> 'jeung' keeps candidateVisible alive.
            const UINT jeungKeys[] = {'J', 'E', 'U', 'N', 'G'};
            for (size_t i = 0; i < 5; ++i) {
                auto st = s45->handleVirtualKey(jeungKeys[i], 0, plain45, false, false);
                Expect(st.handled && !st.beep, "Section 45: Relaxhk 'jeung' key handled cleanly without beep");
                if (i == 0) {
                    Expect(!st.candidateVisible, "Section 45: Relaxhk 1-char non-exact 'j' stays closed");
                } else {
                    Expect(st.candidateVisible && !st.candidates.empty(),
                           "Section 45: Relaxhk 'jeung' keeps candidateVisible alive at step " + std::to_string(i));
                }
            }
            s45->handleVirtualKey(VK_ESCAPE, 0, plain45, false, false);

            // (c) Idle dead letters Q/Z/I beep with empty buffer so immediate "ngo" opens candidates containing 我.
            for (UINT deadVk : {UINT('Q'), UINT('Z'), UINT('I')}) {
                auto st = s45->handleVirtualKey(deadVk, 0, plain45, false, false);
                Expect(st.handled && st.beep && !s45->isComposing() && st.composingText.empty(),
                       "Section 45: Relaxhk idle dead key beeps with empty buffer");
            }
            KeyKeyStepResult ngoSt;
            for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
                ngoSt = s45->handleVirtualKey(vk, 0, plain45, false, false);
            }
            bool hasWo = std::find(ngoSt.allCandidates.begin(), ngoSt.allCandidates.end(), L"\u6211") !=
                         ngoSt.allCandidates.end();
            Expect(ngoSt.candidateVisible && hasWo,
                   "Section 45: Relaxhk 'ngo' immediately opens candidates containing 我 after idle dead keys");

            // (d) Mid-word dead key 'Q' ("ngoq") beeps in-place while preserving "ngo" and 我!
            auto typoSt = s45->handleVirtualKey('Q', 0, plain45, false, false);
            bool stillHasWo = std::find(typoSt.allCandidates.begin(), typoSt.allCandidates.end(), L"\u6211") !=
                              typoSt.allCandidates.end();
            Expect(typoSt.handled && typoSt.beep && typoSt.candidateVisible &&
                       typoSt.composingText == L"ngo" && stillHasWo,
                   "Section 45: Relaxhk 'ngo'+'q' beeps in-place without closing CandidateWindow");

            // (e) Selecting 我 opens CandidateState::Associated; unhandled VK_F2 dismisses Associated and passes through.
            auto pickWo = s45->handleVirtualKey('1', 0, plain45, false, false);
            Expect(pickWo.handled && !pickWo.committedText.empty() &&
                       !s45->isComposing() && pickWo.candidateVisible,
                   "Section 45: Selecting candidate opens Cantonese AssociatedPhrase popup");
            auto f2Probe = s45->handleVirtualKey(VK_F2, 0, plain45, false, true);
            Expect(!f2Probe.handled && !s45->isCandidateVisible(),
                   "Section 45: Unhandled VK_F2 dismisses CandidateState::Associated and passes through");

            s45->deactivate();
        }
    }

    // 46. v1.1.2 Caps Lock + Shift 2x2 Trap Guard & Opt-In Shift+Space Full-Width + Rollover Guard
    {
        std::filesystem::path u46 = tempUser / "v112_capslock_shift_shiftspace";
        std::filesystem::create_directories(u46, ec);
        auto writePlist46 = [&](bool ignoreShift, bool capsAlpha, bool shiftSpaceFullWidth) {
            std::ofstream pl(u46 / "com.keykeywin.KeyKey.plist", std::ios::binary | std::ios::trunc);
            pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict>\n"
               << "  <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\n"
               << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>" << (ignoreShift ? "true" : "false") << "</string>\n"
               << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>" << (capsAlpha ? "true" : "false") << "</string>\n"
               << "  <key>ToggleFullWidthWithShiftSpace</key><string>" << (shiftSpaceFullWidth ? "true" : "false") << "</string>\n"
               << "</dict></plist>\n";
        };
        KeyKeyEngineRuntime rt46(dataDir, u46.wstring(), "zh_HK", false);
        Expect(rt46.isInitialized(), "Section 46: Runtime initialized for v1.1.2 regression suite");
        Expect(!rt46.appearanceSettings().toggleFullWidthWithShiftSpace,
               "Section 46a: Fresh default ToggleFullWidthWithShiftSpace is false");

        auto s46 = rt46.createSession();
        Expect(s46 != nullptr, "Section 46: Session created");
        if (s46) {
            s46->activate();
            BYTE plain46[256] = {};
            BYTE shift46[256] = {};
            shift46[VK_SHIFT] = 0x80;

            // 46a. Default ToggleFullWidthWithShiftSpace == false:
            //      - Idle Half-Width Shift+Space passes through without toggling Full-Width.
            //      - Idle Full-Width Shift+Space emits U+3000 without toggling back to Half-Width.
            auto defProbe = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, true);
            auto defKey = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false);
            Expect(!defProbe.handled && !defKey.handled && !s46->isFullWidthMode(),
                   "Section 46a: Default Shift+Space in Half-Width passes through without toggling Full-Width");
            s46->setFullWidthMode(true);
            auto fwSpaceProbe = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, true);
            auto fwSpaceKey = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false);
            Expect(fwSpaceProbe.handled && fwSpaceKey.handled && fwSpaceKey.committedText == L"\u3000" &&
                       s46->isFullWidthMode(),
                   "Section 46a: Default Shift+Space in Full-Width emits U+3000 without toggling off Full-Width");
            s46->setFullWidthMode(false);

            // 46b. Opt-in ToggleFullWidthWithShiftSpace == true:
            //      - Standalone Shift+Space toggles ON/OFF.
            //      - Held-Shift rollover (Shift down -> 'I' -> Space while Shift held) does NOT toggle.
            //      - Auto-repeat Shift down does NOT clear m_shiftUsedDuringHold.
            //      - Fresh Shift down (isAutoRepeat=false) + Space toggles cleanly again.
            writePlist46(false, false, true);
            rt46.checkAndReloadConfigIfNeeded(true);
            Expect(rt46.appearanceSettings().toggleFullWidthWithShiftSpace,
                   "Section 46b: Opt-in ToggleFullWidthWithShiftSpace reloads true");

            s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, false);
            auto optToggleOn = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false, false);
            Expect(optToggleOn.handled && s46->isFullWidthMode(),
                   "Section 46b: Standalone opt-in Shift+Space toggles Full-Width ON");
            s46->handleVirtualKey(VK_SHIFT, 0, plain46, true, true, false);

            s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, false);
            auto optToggleOff = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false, false);
            Expect(optToggleOff.handled && !s46->isFullWidthMode(),
                   "Section 46b: Standalone opt-in Shift+Space toggles Full-Width OFF");
            s46->handleVirtualKey(VK_SHIFT, 0, plain46, true, true, false);

            // Held-Shift rollover: Shift down -> 'I' -> Shift auto-repeat -> Space -> must NOT toggle Full-Width!
            s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, false);
            s46->handleVirtualKey('I', 0, shift46, false, true, false);
            s46->handleVirtualKey('I', 0, shift46, false, false, false);
            s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, true); // auto-repeat must NOT clear rollover flag
            Expect(s46->wasShiftHoldUsedForModifier(),
                   "Section 46b: Auto-repeat VK_SHIFT preserves wasShiftHoldUsedForModifier()");
            auto rolloverProbe = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, true, false);
            auto rolloverKey = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false, false);
            Expect(!rolloverProbe.handled && !rolloverKey.handled && !s46->isFullWidthMode(),
                   "Section 46b: Held-Shift rollover (Shift+I then Space) does NOT toggle Full-Width even when opted in");
            // Release Shift and press fresh Shift+Space -> toggles cleanly again!
            s46->handleVirtualKey(VK_SHIFT, 0, plain46, true, true, false);
            s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, false);
            auto freshToggle = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false, false);
            Expect(freshToggle.handled && s46->isFullWidthMode(),
                   "Section 46b: Fresh Shift+Space after rollover toggles Full-Width ON");
            s46->setFullWidthMode(false);
            s46->handleVirtualKey(VK_SHIFT, 0, plain46, true, true, false);

            // 46b-2. Overlapping Left/Right Shift holds (both VK_LSHIFT/VK_RSHIFT and Win32 VK_SHIFT scanCode 0x2A/0x36):
            //        (1) LShift down -> 'I' -> RShift down -> Space must NOT toggle Full-Width.
            //        (2) Releasing LShift while RShift remains held -> Space must STILL NOT toggle Full-Width.
            //        (3) Only after BOTH Shift keys are released does a fresh Shift+Space toggle cleanly.
            for (int mode = 0; mode < 2; ++mode) {
                const UINT lVk = (mode == 0) ? VK_LSHIFT : VK_SHIFT;
                const UINT rVk = (mode == 0) ? VK_RSHIFT : VK_SHIFT;
                const UINT lSc = (mode == 0) ? 0u : 0x2Au;
                const UINT rSc = (mode == 0) ? 0u : 0x36u;
                const std::string tag = (mode == 0) ? "VK_LSHIFT/VK_RSHIFT" : "VK_SHIFT scanCode 0x2A/0x36";

                BYTE lOnly[256] = {};
                lOnly[VK_SHIFT] = 0x80;
                lOnly[VK_LSHIFT] = 0x80;
                BYTE bothShift[256] = {};
                bothShift[VK_SHIFT] = 0x80;
                bothShift[VK_LSHIFT] = 0x80;
                bothShift[VK_RSHIFT] = 0x80;
                BYTE rOnly[256] = {};
                rOnly[VK_SHIFT] = 0x80;
                rOnly[VK_RSHIFT] = 0x80;

                s46->setFullWidthMode(false);
                s46->handleVirtualKey(lVk, lSc, lOnly, false, true, false);
                s46->handleVirtualKey('I', 0, lOnly, false, true, false);
                s46->handleVirtualKey('I', 0, lOnly, false, false, false);
                s46->handleVirtualKey(rVk, rSc, bothShift, false, true, false);
                Expect(s46->wasShiftHoldUsedForModifier(),
                       "Section 46b-2 (" + tag + "): Pressing RShift while LShift held preserves modifier-use state");
                auto spBothProbe = s46->handleVirtualKey(VK_SPACE, 0, bothShift, false, true, false);
                auto spBothExec = s46->handleVirtualKey(VK_SPACE, 0, bothShift, false, false, false);
                Expect(!spBothProbe.handled && !spBothExec.handled && !s46->isFullWidthMode(),
                       "Section 46b-2 (" + tag + "): Space after LShift+'I'+RShift does NOT toggle Full-Width");

                // Release LShift while RShift remains held -> must NOT clear modifier-use state or toggle Chi/Eng!
                auto lUpTest = s46->handleVirtualKey(lVk, lSc, rOnly, true, true, false);
                auto lUpExec = s46->handleVirtualKey(lVk, lSc, rOnly, true, false, false);
                Expect(!lUpTest.handled && !lUpExec.handled && !s46->isAlphanumericMode() &&
                           s46->wasShiftHoldUsedForModifier(),
                       "Section 46b-2 (" + tag + "): Releasing LShift while RShift remains held keeps modifier-use active");
                auto spROnlyProbe = s46->handleVirtualKey(VK_SPACE, 0, rOnly, false, true, false);
                auto spROnlyExec = s46->handleVirtualKey(VK_SPACE, 0, rOnly, false, false, false);
                Expect(!spROnlyProbe.handled && !spROnlyExec.handled && !s46->isFullWidthMode(),
                       "Section 46b-2 (" + tag + "): Space while RShift remains held after LShift release does NOT toggle Full-Width");

                // Release RShift -> now both Shift keys are up, so fresh LShift+Space toggles cleanly!
                s46->handleVirtualKey(rVk, rSc, plain46, true, true, false);
                Expect(!s46->wasShiftHoldUsedForModifier(),
                       "Section 46b-2 (" + tag + "): Releasing final Shift clears modifier-use state");
                s46->handleVirtualKey(lVk, lSc, lOnly, false, true, false);
                auto spFresh = s46->handleVirtualKey(VK_SPACE, 0, lOnly, false, false, false);
                Expect(spFresh.handled && s46->isFullWidthMode(),
                       "Section 46b-2 (" + tag + "): Fresh Shift+Space after both Shift keys released toggles Full-Width ON");
                s46->setFullWidthMode(false);
                s46->handleVirtualKey(lVk, lSc, plain46, true, true, false);
            }

            // 46c. Caps Lock + Shift 2x2 Trap Guard (IgnoreShift=false, CapsLockAlpha=false):
            //      - Under Caps Lock ON in Chinese mode, bare Shift tap must NOT silently flip Chinese -> English.
            //      - Turning Caps Lock OFF immediately restores Chinese composition.
            //      - Under Caps Lock ON when ALREADY in English mode, bare Shift tap CAN still clear English -> Chinese.
            BYTE capsOn[256] = {};
            capsOn[VK_CAPITAL] = 0x01;
            BYTE capsAndShift[256] = {};
            capsAndShift[VK_CAPITAL] = 0x01;
            capsAndShift[VK_SHIFT] = 0x80;

            Expect(!s46->isAlphanumericMode(), "Section 46c: Starts in Chinese mode");
            s46->handleVirtualKey(VK_SHIFT, 0, capsAndShift, false, true, false);
            auto tapUpTest = s46->handleVirtualKey(VK_SHIFT, 0, capsOn, true, true, false);
            auto tapUpExec = s46->handleVirtualKey(VK_SHIFT, 0, capsOn, true, false, false);
            Expect(!tapUpTest.handled && !tapUpExec.handled && !s46->isAlphanumericMode(),
                   "Section 46c: Bare Shift tap under Caps Lock does NOT silently arm hidden English latch");

            // Turning Caps Lock OFF immediately composes Chinese ("ngo" -> 我)
            KeyKeyStepResult chineseAfterCaps = {};
            for (UINT vk : {UINT('N'), UINT('G'), UINT('O')}) {
                chineseAfterCaps = s46->handleVirtualKey(vk, 0, plain46, false, false, false);
            }
            bool hasWo46 = std::find(chineseAfterCaps.allCandidates.begin(),
                                     chineseAfterCaps.allCandidates.end(),
                                     L"\u6211") != chineseAfterCaps.allCandidates.end();
            Expect(chineseAfterCaps.handled && chineseAfterCaps.candidateVisible && hasWo46,
                   "Section 46c: Turning Caps Lock OFF immediately restores Chinese composition");
            s46->handleVirtualKey(VK_ESCAPE, 0, plain46, false, false, false);

            // If already in English mode under Caps Lock, bare Shift tap is still allowed to clear English -> Chinese!
            s46->setAlphanumericMode(true);
            Expect(s46->isAlphanumericMode(), "Section 46c: Set English mode explicitly");
            s46->handleVirtualKey(VK_SHIFT, 0, capsAndShift, false, true, false);
            auto clearTest = s46->handleVirtualKey(VK_SHIFT, 0, capsOn, true, true, false);
            auto clearExec = s46->handleVirtualKey(VK_SHIFT, 0, capsOn, true, false, false);
            Expect(clearTest.handled && clearExec.handled && !s46->isAlphanumericMode(),
                   "Section 46c: Bare Shift tap under Caps Lock still clears existing English latch back to Chinese");

            // 46d. VK_CAPITAL with !capsLockAlphanumeric signals stateChanged with full snapshot preserved
            //      (never returning empty composingText that would wipe inline preedit if applied).
            s46->handleVirtualKey('N', 0, plain46, false, false, false);
            s46->handleVirtualKey('G', 0, plain46, false, false, false);
            auto capNotify = s46->handleVirtualKey(VK_CAPITAL, 0, capsOn, false, false, false);
            Expect(!capNotify.handled && capNotify.stateChanged && s46->isComposing() &&
                       capNotify.composingText == L"ng" && capNotify.candidateVisible && !capNotify.candidates.empty(),
                   "Section 46d: VK_CAPITAL in default mode sets stateChanged while preserving composingText & candidates snapshot");
            s46->clearComposition();

            // 46e. Shift-hold rollover tracking stays active independently of IgnoreShiftToggle & CapsLockAlphanumeric.
            for (const bool capsMode : {false, true}) {
                writePlist46(true, capsMode, true);
                rt46.checkAndReloadConfigIfNeeded(true);
                s46->setFullWidthMode(false);
                s46->handleVirtualKey(VK_SHIFT, 0, shift46, false, true, false);
                s46->handleVirtualKey('I', 0, shift46, false, true, false);
                s46->handleVirtualKey('I', 0, shift46, false, false, false);
                Expect(s46->wasShiftHoldUsedForModifier(),
                       std::string("Section 46e (capsAlpha=") + (capsMode ? "true" : "false") +
                       "): Shift-hold modifier tracking active even when IgnoreShiftToggle=true");
                auto rProbe = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, true, false);
                auto rExec = s46->handleVirtualKey(VK_SPACE, 0, shift46, false, false, false);
                Expect(!rProbe.handled && !rExec.handled && !s46->isFullWidthMode(),
                       std::string("Section 46e (capsAlpha=") + (capsMode ? "true" : "false") +
                       "): Held-Shift rollover (Shift+I then Space) does NOT toggle Full-Width");
                s46->handleVirtualKey(VK_SHIFT, 0, plain46, true, true, false);
            }

            s46->deactivate();
        }
        std::filesystem::remove_all(u46, ec);
    }

    // 47. v1.1.4 Upstream Cross-Platform Features (real cooked KeyKeyLexicon.klm):
    //     47a. Opt-in AssociatedPhraseSpacePages (KeyKeyMac #7): default false dismiss+passthrough,
    //          opt-in true multi-page Space cycling (0 -> 1 -> ...) + testOnly bijection,
    //          opt-in true single-page dismiss+passthrough (never traps Space), and full-width VK_SPACE.
    //     47b. Opt-in ShowCantonesePronunciation (KeyKeyLinux #1 Part 2): default false empty annotations,
    //          opt-in true canonical Jyutping + tone (`香港` -> `hoeng1 gong2`, `阿爸` -> `aa3 baa4`,
    //          homograph `行` -> `haang4` vs `hong4`), and coexistence with `EnableEnglishTranslation`.
    {
        std::filesystem::path u47 = tempUser / "v114_assoc_space_and_canto_jyutping";
        std::filesystem::remove_all(u47, ec);
        std::filesystem::create_directories(u47, ec);

        auto writeGeneral47 = [&](bool assocSpacePages, bool enTrans) {
            std::ofstream ofs(u47 / "com.keykeywin.KeyKey.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "  <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n"
                << "  <key>AssociatedPhraseSpacePages</key><string>" << (assocSpacePages ? "true" : "false") << "</string>\n"
                << "  <key>EnableEnglishTranslation</key><string>" << (enTrans ? "true" : "false") << "</string>\n"
                << "</dict></plist>\n";
        };
        auto writeCanto47 = [&](const std::string& scheme, bool showPron) {
            std::ofstream ofs(u47 / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>RomanizationScheme</key><string>" << scheme << "</string>\n"
                << "  <key>ShowCantonesePronunciation</key><string>" << (showPron ? "true" : "false") << "</string>\n"
                << "</dict></plist>\n";
        };

        // 47a. AssociatedPhraseSpacePages
        KeyKeyEngineRuntime rt47(dataDir, u47.wstring(), "zh_HK", false);
        Expect(rt47.isInitialized(), "Section 47: Initialize real cooked KLM runtime");
        writeGeneral47(false, false);
        writeCanto47("NewYale", false);
        rt47.checkAndReloadConfigIfNeeded(true);
        auto s47 = rt47.createSession();
        Expect(s47 != nullptr, "Section 47: Session created");
        if (s47) {
            s47->activate();
            BYTE plain47[256] = {};

            // Helper: commit `心` via `sam` + digit/Space to trigger real multi-page Associated Phrases.
            auto triggerHeartAssoc = [&]() -> KeyKeyStepResult {
                s47->clearComposition();
                s47->handleVirtualKey('S', 0, plain47, false, false, false);
                s47->handleVirtualKey('A', 0, plain47, false, false, false);
                auto snap = s47->handleVirtualKey('M', 0, plain47, false, false, false);
                size_t heartIdx = std::wstring::npos;
                for (size_t i = 0; i < snap.candidates.size(); ++i) {
                    if (snap.candidates[i] == L"\u5FC3") { heartIdx = i; break; }
                }
                if (heartIdx != std::wstring::npos && heartIdx < 9) {
                    return s47->handleVirtualKey(static_cast<UINT>('1' + heartIdx), 0, plain47, false, false, false);
                }
                return s47->handleVirtualKey(VK_SPACE, 0, plain47, false, false, false);
            };

            auto assocOff = triggerHeartAssoc();
            Expect(assocOff.candidateVisible && assocOff.pageCount > 1 && assocOff.currentPage == 0,
                   "Section 47a: Committing 心 opens multi-page Associated Phrases popup");
            auto spOffTest = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, true, false);
            Expect(!spOffTest.handled && spOffTest.stateChanged && !spOffTest.candidateVisible,
                   "Section 47a: Default AssociatedPhraseSpacePages=false dismisses popup & passes VK_SPACE through");

            // Enable AssociatedPhraseSpacePages=true: VK_SPACE cycles pages in both Half-Width and Full-Width!
            writeGeneral47(true, false);
            rt47.checkAndReloadConfigIfNeeded(true);
            auto assocOn = triggerHeartAssoc();
            Expect(assocOn.candidateVisible && assocOn.pageCount > 1 && assocOn.currentPage == 0,
                   "Section 47a: Multi-page Associated Phrases ready with AssociatedPhraseSpacePages=true");
            auto spOnTest = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, true, false);
            auto spOnExec = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, false, false);
            Expect(spOnTest.handled && spOnExec.handled && spOnExec.candidateVisible && spOnExec.currentPage == 1,
                   "Section 47a: Opt-in VK_SPACE cycles Associated Phrases to page 2 with exact testOnly bijection");

            // Full-Width mode still cycles pages on multi-page popup instead of emitting U+3000.
            s47->setFullWidthMode(true);
            auto spFwTest = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, true, false);
            auto spFwExec = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, false, false);
            const size_t expectedNextPage = (assocOn.pageCount > 2) ? 2 : 0;
            Expect(spFwTest.handled && spFwExec.handled && spFwExec.candidateVisible &&
                       spFwExec.currentPage == expectedNextPage && spFwExec.committedText.empty(),
                   "Section 47a: Opt-in VK_SPACE in Full-Width cycles multi-page Associated Phrases without emitting U+3000");
            s47->setFullWidthMode(false);
            s47->clearComposition();

            // Single-page Associated popup: real built-in head `丈` (8 tails -> 1 page) must dismiss + pass Space through!
            auto triggerZhangAssoc = [&]() -> KeyKeyStepResult {
                s47->clearComposition();
                s47->handleVirtualKey('J', 0, plain47, false, false, false);
                s47->handleVirtualKey('E', 0, plain47, false, false, false);
                s47->handleVirtualKey('U', 0, plain47, false, false, false);
                s47->handleVirtualKey('N', 0, plain47, false, false, false);
                auto snap = s47->handleVirtualKey('G', 0, plain47, false, false, false);
                for (size_t guard = 0; guard < 12; ++guard) {
                    for (size_t i = 0; i < snap.candidates.size() && i < 9; ++i) {
                        if (snap.candidates[i] == L"\u4E08") {
                            return s47->handleVirtualKey(static_cast<UINT>('1' + i), 0, plain47, false, false, false);
                        }
                    }
                    if (snap.currentPage + 1 >= snap.pageCount) break;
                    snap = s47->handleVirtualKey(VK_NEXT, 0, plain47, false, false, false);
                }
                return KeyKeyStepResult{};
            };
            auto assocSingle = triggerZhangAssoc();
            Expect(assocSingle.committedText == L"\u4E08" && assocSingle.candidateVisible && assocSingle.pageCount == 1,
                   "Section 47a: Committing 丈 opens 1-page built-in Associated Phrases popup");
            auto spSingleTest = s47->handleVirtualKey(VK_SPACE, 0, plain47, false, true, false);
            Expect(!spSingleTest.handled && spSingleTest.stateChanged && !spSingleTest.candidateVisible,
                   "Section 47a: Single-page Associated popup dismisses & passes VK_SPACE through even when opted in");

            // 47b. ShowCantonesePronunciation (default false vs opt-in true on real cooked KLM)
            auto typeCanto47 = [&](const std::string& seq) -> KeyKeyStepResult {
                s47->clearComposition();
                KeyKeyStepResult last;
                for (char ch : seq) {
                    last = s47->handleOVKey(static_cast<uint32_t>(static_cast<unsigned char>(ch)), 0);
                }
                return last;
            };
            auto findAnn = [](const KeyKeyStepResult& res, const std::wstring& cand) -> std::wstring {
                for (size_t i = 0; i < res.candidates.size() && i < res.candidateAnnotations.size(); ++i) {
                    if (res.candidates[i] == cand) return res.candidateAnnotations[i];
                }
                return L"";
            };

            auto rOff = typeCanto47("heunggong");
            Expect(rOff.candidateVisible && rOff.candidateAnnotations.empty(),
                   "Section 47b: Default ShowCantonesePronunciation=false leaves candidateAnnotations empty");

            writeGeneral47(false, true);
            writeCanto47("NewYale", true);
            rt47.checkAndReloadConfigIfNeeded(true);

            auto rHk = typeCanto47("heunggong");
            Expect(findAnn(rHk, L"\u9999\u6E2F") == L"hoeng1 gong2",
                   "Section 47b: `heunggong` annotates 香港 as canonical Jyutping `hoeng1 gong2`");

            auto rAabaAma = typeCanto47("aabaaamaa");
            Expect(findAnn(rAabaAma, L"\u963F\u7238\u963F\u5ABD") == L"aa3 baa4 aa3 maa1",
                   "Section 47b: `aabaaamaa` honors @CP: compound changed tone 阿爸阿媽 -> `aa3 baa4 aa3 maa1`");

            auto rHaang = typeCanto47("haang");
            Expect(findAnn(rHaang, L"\u884C") == L"haang4",
                   "Section 47b: Homograph `行` under `haang` resolves to `haang4`");

            auto rHong = typeCanto47("hong");
            Expect(findAnn(rHong, L"\u884C") == L"hong4",
                   "Section 47b: Homograph `行` under `hong` resolves to `hong4`");

            // Coexistence with EnableEnglishTranslation (`extra_en` still carries `· 英譯` alongside Jyutping choices).
            auto rApple = typeCanto47("apple");
            bool sawEnAnn = false;
            for (const auto& a : rApple.candidateAnnotations) {
                if (a.find(L"\u82F1\u8B6F") != std::wstring::npos) {
                    sawEnAnn = true;
                    break;
                }
            }
            Expect(rApple.candidateVisible && sawEnAnn &&
                       rApple.candidateAnnotations.size() == rApple.candidates.size(),
                   "Section 47b: ShowCantonesePronunciation coexists with EnableEnglishTranslation annotations");

            s47->deactivate();
        }
        std::filesystem::remove_all(u47, ec);
    }

    // 48. v1.1.5 real cooked KLM: Generic-NewYale-cin default suppression + ReverseLookup immunity
    //     and independent per-IME UseSpaceAsFirstCandidateSelectionKey (BlendedMixed & HanyuPinyin).
    {
        std::filesystem::path u48 = tempUser / "v115_product_unification";
        std::filesystem::remove_all(u48, ec);
        std::filesystem::create_directories(u48, ec);

        KeyKeyEngineRuntime rt48(dataDir, u48.wstring(), "zh_HK", false);
        Expect(rt48.isInitialized(), "Section 48: Initialize real cooked KLM runtime");
        if (rt48.isInitialized()) {
            bool nySup = false;
            for (const auto& m : rt48.availableInputMethods()) {
                if (m.identifier == "Generic-NewYale-cin") nySup = m.suppressed;
            }
            Expect(nySup && rt48.setReverseLookup("ReverseLookup-Generic-NewYale-cin"),
                   "Section 48: Fresh runtime suppresses Generic-NewYale-cin while keeping ReverseLookup active");

            {
                std::ofstream gpl(u48 / "com.keykeywin.KeyKey.plist", std::ios::binary);
                gpl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
                    << "<key>PrimaryInputMethod</key><string>BlendedMixed</string>"
                    << "<key>EnableEnglishTranslation</key><string>true</string></dict></plist>\n";
            }
            rt48.checkAndReloadConfigIfNeeded(true);
            auto s48 = rt48.createSession();
            s48->activate();

            std::wstring committed;
            KeyKeyStepResult res;
            TypeKeys(*s48, "ngo", committed, res);
            KeyKeyStepResult mixP2 = s48->handleOVKey(OVKeyCode::Space, 0);
            Expect(res.pageCount >= 2 && mixP2.candidateVisible && mixP2.currentPage == 1 && mixP2.committedText.empty(),
                   "Section 48: Fresh BlendedMixed default Space=NextPage flips multi-page 'ngo' 0 -> 1");
            s48->clearComposition();

            committed.clear();
            TypeKeys(*s48, "hqi", committed, res);
            Expect(res.pageCount == 1 && s48->handleOVKey(OVKeyCode::Space, 0).committedText == L"\u6211",
                   "Section 48: BlendedMixed single-page 'hqi' + Space commits 我");

            Expect(rt48.setPrimaryInputMethod("HanyuPinyin"), "Section 48: Switch to HanyuPinyin");
            s48->activate();
            committed.clear();
            TypeKeys(*s48, "ni", committed, res);
            KeyKeyStepResult pyP2 = s48->handleOVKey(OVKeyCode::Space, 0);
            Expect(pyP2.candidateVisible && pyP2.currentPage == 1 && pyP2.committedText.empty(),
                   "Section 48: Fresh HanyuPinyin default Space=NextPage flips 'ni' 0 -> 1");
            s48->clearComposition();

            {
                std::ofstream ppl(u48 / "com.keykeywin.KeyKey.HanyuPinyin.plist", std::ios::binary);
                ppl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
                    << "<key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string></dict></plist>\n";
            }
            rt48.checkAndReloadConfigIfNeeded(true);
            committed.clear();
            TypeKeys(*s48, "ni", committed, res);
            Expect(!s48->handleOVKey(OVKeyCode::Space, 0).committedText.empty(),
                   "Section 48: Opt-in HanyuPinyin.plist Space=SendCandidate commits 'ni' independently of BlendedMixed=false");

            Expect(rt48.setPrimaryInputMethod("BlendedMixed"), "Section 48: Switch back to BlendedMixed");
            s48->activate();
            committed.clear();
            TypeKeys(*s48, "ngo", committed, res);
            KeyKeyStepResult mixStillP2 = s48->handleOVKey(OVKeyCode::Space, 0);
            Expect(mixStillP2.candidateVisible && mixStillP2.currentPage == 1 && mixStillP2.committedText.empty(),
                   "Section 48: BlendedMixed stays Space=NextPage independently of HanyuPinyin=true");
            s48->clearComposition();
            s48->deactivate();
        }
        std::filesystem::remove_all(u48, ec);
    }

    // -------------------------------------------------------------------------
    // Section 49: v1.1.6 Spoken HK Cantonese Sentence Bigrams & 10x @E: English
    // -------------------------------------------------------------------------
    {
        auto u49 = tempUser / "section49_v116";
        std::filesystem::create_directories(u49, ec);
        {
            std::ofstream gpl(u49 / "com.keykeywin.KeyKey.plist", std::ios::binary);
            gpl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
                << "<key>PrimaryInputMethod</key><string>SmartCantonese</string>"
                << "<key>EnableEnglishTranslation</key><string>true</string></dict></plist>\n";
        }
        KeyKeyEngineRuntime rt49(dataDir, u49.wstring(), "zh_HK", false);
        Expect(rt49.isInitialized(),
               "Section 49: Initialize runtime for v1.1.6 lexicon intelligence tests");
        if (rt49.isInitialized()) {
            auto s49 = rt49.createSession();
            s49->activate();
            std::wstring committed;
            KeyKeyStepResult res;

            // 49a. Spoken HK Cantonese continuous decoding with real cooked KLM bigrams
            for (const auto& tc : std::vector<std::pair<std::string, std::wstring>>{
                     {"ngohaiheungkongyan", L"\u6211\u4fc2\u9999\u6e2f\u4eba"},
                     {"ngogokdak", L"\u6211\u89ba\u5f97"},
                     {"keoiwaa", L"\u4f62\u8a71"},
                     {"yatgo", L"\u4e00\u500b"},
                     {"mzi", L"\u5514\u77e5"},
                 }) {
                committed.clear();
                TypeKeys(*s49, tc.first, committed, res);
                Expect(res.composingText.find(tc.second) != std::wstring::npos ||
                           (!res.candidates.empty() && res.candidates[0] == tc.second),
                       "Section 49: SmartCantonese spoken sentence '" + tc.first + "' decodes expected HK phrase");
                s49->clearComposition();
            }

            // 49a-en. Global English fallback: SmartCantonese 'petrol' -> #1 電油, Generic-stroke5-cin 'gas' -> #1 煤氣 / #2 氣體
            committed.clear();
            TypeKeys(*s49, "petrol", committed, res);
            Expect(!res.candidates.empty() && res.candidates[0] == L"\u96fb\u6cb9" &&
                       !res.candidateAnnotations.empty() &&
                       res.candidateAnnotations[0].find(L"petrol \u00b7 \u82f1\u8b6f") != std::wstring::npos,
                   "Section 49: SmartCantonese English fallback 'petrol' surfaces #1 電油");
            s49->clearComposition();

            Expect(rt49.setPrimaryInputMethod("Generic-stroke5-cin"),
                   "Section 49: Switch to Generic-stroke5-cin for 'gas' English-only fallback");
            s49->activate();
            committed.clear();
            TypeKeys(*s49, "gas", committed, res);
            Expect(res.candidateVisible && res.candidates.size() >= 2 &&
                       res.candidates[0] == L"\u7164\u6c23" &&
                       res.candidates[1] == L"\u6c23\u9ad4" &&
                       res.candidateAnnotations.size() >= 2 &&
                       res.candidateAnnotations[0].find(L"gas \u00b7 \u82f1\u8b6f") != std::wstring::npos &&
                       res.candidateAnnotations[1].find(L"gas \u00b7 \u82f1\u8b6f") != std::wstring::npos,
                   "Section 49: Generic-stroke5-cin English fallback 'gas' surfaces #1 煤氣 and #2 氣體");
            s49->clearComposition();

            // 49b. Expanded 4-tier @E: English -> HK Cantonese/TC lookup in BlendedMixed
            Expect(rt49.setPrimaryInputMethod("BlendedMixed"), "Section 49: Switch to BlendedMixed");
            s49->activate();
            committed.clear();
            TypeKeys(*s49, "gas", committed, res);
            bool blendedGasHit = false;
            bool blendedGasSecondHit = false;
            for (size_t i = 0; i < res.candidates.size() && i < 9 && i < res.candidateAnnotations.size(); ++i) {
                if (res.candidateAnnotations[i].find(L"gas \u00b7 \u82f1\u8b6f") != std::wstring::npos) {
                    if (res.candidates[i] == L"\u7164\u6c23") blendedGasHit = true;
                    if (res.candidates[i] == L"\u6c23\u9ad4") blendedGasSecondHit = true;
                }
            }
            Expect(blendedGasHit && blendedGasSecondHit,
                   "Section 49: BlendedMixed 'gas' surfaces 煤氣 & 氣體 (gas · 英譯) on Page 1 after Layer 1b CJ prefix");
            s49->clearComposition();
            for (const auto& tc : std::vector<std::pair<std::string, std::wstring>>{
                     {"petrol", L"\u96fb\u6cb9"},    // Tier 1: 電油
                     {"mortgage", L"\u6309\u63ed"},  // Tier 1: 按揭
                     {"chocolate", L"\u6731\u53e4\u529b"}, // Tier 1: 朱古力
                     {"umbrella", L"\u906e"},        // Tier 1: 遮
                 }) {
                committed.clear();
                TypeKeys(*s49, tc.first, committed, res);
                Expect(!res.candidates.empty() && res.candidates[0] == tc.second,
                       "Section 49: BlendedMixed '" + tc.first + "' #1 matches expected HK translation");
                s49->clearComposition();
            }
            for (const char* expandedWord : {"telescope", "volcano", "algorithm", "democracy", "chemistry", "gravity"}) {
                committed.clear();
                TypeKeys(*s49, expandedWord, committed, res);
                bool hasEnChinese = false;
                for (size_t i = 0; i < res.candidates.size() && i < res.candidateAnnotations.size(); ++i) {
                    if (res.candidateAnnotations[i].find(L"\u82f1\u8b6f") != std::wstring::npos &&
                        !res.candidates[i].empty() && res.candidates[i][0] > 0x7F) {
                        hasEnChinese = true;
                        break;
                    }
                }
                Expect(hasEnChinese, std::string("Section 49: Expanded CLDR/OMW @E: surfaces Chinese for '") + expandedWord + "'");
                s49->clearComposition();
            }

            // 49c. Collision guards: OMW expansion must not hijack core Cantonese/Cangjie BlendedMixed queries
            committed.clear();
            TypeKeys(*s49, "tlw", committed, res);
            Expect(res.candidates.size() >= 2 && res.candidates[0] == L"\u82d6" &&
                       res.candidates[1] == L"\u9285\u947c\u7063",
                   "Section 49: BlendedMixed 'tlw' preserves #1 苖 and #2 銅鑼灣");
            s49->clearComposition();

            committed.clear();
            TypeKeys(*s49, "ngo", committed, res);
            Expect(!res.candidates.empty() && res.candidates[0] == L"\u6211",
                   "Section 49: BlendedMixed 'ngo' preserves #1 我 without OMW collision");
            s49->clearComposition();

            committed.clear();
            TypeKeys(*s49, "gam", committed, res);
            bool gamHasEn = false;
            for (const auto& ann : res.candidateAnnotations) {
                if (ann.find(L"gam \u00b7 \u82f1\u8b6f") != std::wstring::npos) gamHasEn = true;
            }
            Expect(!gamHasEn, "Section 49: 3-letter Cantonese syllable guard blocks OMW @E:gam hijack");
            s49->clearComposition();

            committed.clear();
            TypeKeys(*s49, "hqi", committed, res);
            Expect(!res.candidates.empty() && res.candidates[0] == L"\u6211",
                   "Section 49: BlendedMixed 'hqi' preserves #1 我");
            s49->clearComposition();

            committed.clear();
            TypeKeys(*s49, "rrr", committed, res);
            Expect(!res.candidates.empty() && res.candidates[0] == L"\u54c1",
                   "Section 49: BlendedMixed 'rrr' preserves #1 品");
            s49->clearComposition();

            s49->deactivate();
        }
        std::filesystem::remove_all(u49, ec);
    }

    std::filesystem::remove_all(tempUser, ec);

    if (g_failures > 0) {
        std::cerr << "KeyKeyCoreTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyCoreTests PASSED." << std::endl;
    return 0;
}
