//
// PhraseBridge.cpp
// C-ABI user phrase database bridge backed by Manjusri::BPMFUserPhraseHelper & SQLite.
//

#include "PhraseBridge.h"
#include "KeyKeyEngine.h"

#include <OpenVanilla.h>
#include <Mandarin.h>
#include <BPMFUserPhraseHelper.h>

#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace OpenVanilla;
using namespace Formosa::Mandarin;
using namespace Manjusri;
using namespace KeyKeyWin;

namespace {

void CopyWideString(const std::wstring& src, wchar_t* dst, int cap) {
    if (!dst || cap <= 0) {
        return;
    }
    size_t n = (src.size() < static_cast<size_t>(cap - 1)) ? src.size() : static_cast<size_t>(cap - 1);
    if (n > 0) {
        std::wmemcpy(dst, src.data(), n);
    }
    dst[n] = L'\0';
}

OVSQLiteConnection* OpenOrInitUserDb(const wchar_t* userDbPath) {
    if (!userDbPath || !*userDbPath) {
        return nullptr;
    }
    std::string pathUtf8 = KeyKeyEngineRuntime::WideToUtf8(userDbPath);
    std::string parentDir = OVPathHelper::DirectoryFromPath(pathUtf8);
    if (!parentDir.empty()) {
        OVDirectoryHelper::MakeDirectoryWithImmediates(parentDir);
    }

    OVSQLiteConnection* db = OVSQLiteConnection::Open(pathUtf8);
    if (!db) {
        return nullptr;
    }
    sqlite3_busy_timeout(db->connection(), 1000);
    if (!db->hasTable("user_unigrams")) {
        if (!db->createTable("user_unigrams", "qstring, current, probability, backoff") ||
            !db->createIndexOnTable("user_unigrams_index", "user_unigrams", "qstring")) {
            delete db;
            return nullptr;
        }
    }
    if (!db->hasTable("user_bigram_cache")) {
        if (!db->createTable("user_bigram_cache", "qstring, previous, current, probability")) {
            delete db;
            return nullptr;
        }
    }
    if (!db->hasTable("user_candidate_override_cache")) {
        if (!db->createTable("user_candidate_override_cache", "qstring, current")) {
            delete db;
            return nullptr;
        }
    }
    return db;
}

std::string TrimAsciiSpaces(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

bool ParseValidatedReadingQString(const std::string& readingUtf8,
                                  size_t expectedSyllables,
                                  bool enforceCount,
                                  std::string& outQString) {
    outQString.clear();
    std::vector<std::string> rawTokens;
    if (readingUtf8.find(',') != std::string::npos) {
        size_t start = 0;
        while (start <= readingUtf8.size()) {
            size_t comma = readingUtf8.find(',', start);
            if (comma == std::string::npos) {
                rawTokens.push_back(readingUtf8.substr(start));
                break;
            }
            rawTokens.push_back(readingUtf8.substr(start, comma - start));
            start = comma + 1;
        }
    } else {
        rawTokens = OVStringHelper::SplitBySpacesOrTabs(readingUtf8);
    }

    if (rawTokens.empty()) {
        return false;
    }
    if (enforceCount && rawTokens.size() != expectedSyllables) {
        return false;
    }

    std::string built;
    for (const std::string& raw : rawTokens) {
        std::string tok = TrimAsciiSpaces(raw);
        if (tok.empty()) {
            return false;
        }
        BPMF syllable = BPMF::FromComposedString(tok);
        if (syllable.isEmpty()) {
            return false;
        }
        if (OVUTF8Helper::SplitStringByCodePoint(syllable.composedString()).size() !=
            OVUTF8Helper::SplitStringByCodePoint(tok).size()) {
            return false;
        }
        built += syllable.absoluteOrderString();
    }

    if (built.empty()) {
        return false;
    }
    outQString = std::move(built);
    return true;
}

} // namespace

int __stdcall KeyKeyPhrase_GetCount(const wchar_t* userDbPath) {
    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return -1;
    }
    int count = -1;
    OVSQLiteStatement* stmt = db->prepare("SELECT COUNT(*) FROM user_unigrams");
    if (stmt) {
        if (stmt->step() == SQLITE_ROW) {
            count = stmt->intOfColumn(0);
        }
        delete stmt;
    }
    delete db;
    return count;
}

int __stdcall KeyKeyPhrase_GetRow(const wchar_t* userDbPath,
                                  int rowIndex,
                                  wchar_t* phraseOut,
                                  int phraseCap,
                                  wchar_t* readingOut,
                                  int readingCap) {
    if (rowIndex < 0) {
        return 0;
    }
    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }
    int ok = 0;
    OVSQLiteStatement* stmt = db->prepare("SELECT qstring, current FROM user_unigrams ORDER BY rowid ASC LIMIT 1 OFFSET %d", rowIndex);
    if (stmt) {
        if (stmt->step() == SQLITE_ROW) {
            const char* qs = stmt->textOfColumn(0);
            const char* cur = stmt->textOfColumn(1);
            std::string bpmf = qs ? BPMFUserPhraseHelper::BPMFString(qs) : "";
            CopyWideString(KeyKeyEngineRuntime::Utf8ToWide(cur ? cur : ""), phraseOut, phraseCap);
            CopyWideString(KeyKeyEngineRuntime::Utf8ToWide(bpmf), readingOut, readingCap);
            ok = 1;
        }
        delete stmt;
    }
    delete db;
    return ok;
}

int __stdcall KeyKeyPhrase_GetReadingsForChar(const wchar_t* systemDbPath,
                                              const wchar_t* singleChar,
                                              wchar_t* readingsOut,
                                              int readingsCap) {
    if (!systemDbPath || !*systemDbPath || !singleChar || !*singleChar) {
        return 0;
    }
    std::string dbUtf8 = KeyKeyEngineRuntime::WideToUtf8(systemDbPath);
    std::string chUtf8 = KeyKeyEngineRuntime::WideToUtf8(singleChar);

    sqlite3* conn = nullptr;
    if (sqlite3_open_v2(dbUtf8.c_str(), &conn, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !conn) {
        if (conn) {
            sqlite3_close(conn);
        }
        return 0;
    }

    std::vector<std::string> readings;
    std::set<std::string> seen;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(conn, "SELECT key FROM 'Mandarin-bpmf-cin' WHERE value = ?", -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, chUtf8.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char* key = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            if (key && *key && key[0] != '_') {
                BPMF b = BPMF::FromAbsoluteOrderString(key);
                std::string composed = b.composedString();
                if (!composed.empty() && seen.insert(composed).second) {
                    readings.push_back(composed);
                }
            }
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(conn);

    std::string joined;
    for (size_t i = 0; i < readings.size(); ++i) {
        if (i > 0) {
            joined.push_back('|');
        }
        joined += readings[i];
    }
    CopyWideString(KeyKeyEngineRuntime::Utf8ToWide(joined), readingsOut, readingsCap);
    return readings.empty() ? 0 : 1;
}

int __stdcall KeyKeyPhrase_AddOrUpdate(const wchar_t* userDbPath,
                                       const wchar_t* phrase,
                                       const wchar_t* bpmfReading) {
    if (!phrase || !*phrase || !bpmfReading || !*bpmfReading) {
        return 0;
    }
    std::string phraseUtf8 = KeyKeyEngineRuntime::WideToUtf8(phrase);
    std::string readingUtf8 = KeyKeyEngineRuntime::WideToUtf8(bpmfReading);
    const size_t phraseCodePoints = OVUTF8Helper::SplitStringByCodePoint(phraseUtf8).size();
    std::string qstring;
    if (phraseCodePoints == 0 || !ParseValidatedReadingQString(readingUtf8, phraseCodePoints, true, qstring)) {
        return 0;
    }

    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }

    if (db->execute("BEGIN IMMEDIATE") != SQLITE_OK) {
        delete db;
        return 0;
    }

    int delRc = db->execute("DELETE FROM user_unigrams WHERE qstring = %Q AND current = %Q",
                            qstring.c_str(), phraseUtf8.c_str());
    int insRc = (delRc == SQLITE_OK)
        ? db->execute("INSERT INTO user_unigrams VALUES(%Q, %Q, -0.001, 0.0)",
                      qstring.c_str(), phraseUtf8.c_str())
        : delRc;
    if (delRc != SQLITE_OK || insRc != SQLITE_OK || db->execute("COMMIT") != SQLITE_OK) {
        db->execute("ROLLBACK");
        delete db;
        return 0;
    }

    delete db;
    return 1;
}

int __stdcall KeyKeyPhrase_DeletePhrase(const wchar_t* userDbPath,
                                        const wchar_t* phrase,
                                        const wchar_t* bpmfReading) {
    if (!phrase || !*phrase || !bpmfReading || !*bpmfReading) {
        return 0;
    }
    std::string phraseUtf8 = KeyKeyEngineRuntime::WideToUtf8(phrase);
    std::string readingUtf8 = KeyKeyEngineRuntime::WideToUtf8(bpmfReading);
    std::string qstring;
    if (!ParseValidatedReadingQString(readingUtf8, 0, false, qstring)) {
        qstring = BPMFUserPhraseHelper::QString(readingUtf8).first;
    }
    if (qstring.empty()) {
        return 0;
    }

    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }
    int rc = db->execute("DELETE FROM user_unigrams WHERE qstring = %Q AND current = %Q",
                         qstring.c_str(), phraseUtf8.c_str());
    int changes = (rc == SQLITE_OK) ? sqlite3_changes(db->connection()) : 0;
    delete db;
    return (rc == SQLITE_OK && changes > 0) ? 1 : 0;
}

int __stdcall KeyKeyPhrase_DeleteRow(const wchar_t* userDbPath, int rowIndex) {
    if (rowIndex < 0) {
        return 0;
    }
    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }
    int ok = 0;
    OVSQLiteStatement* stmt = db->prepare("SELECT rowid FROM user_unigrams ORDER BY rowid ASC LIMIT 1 OFFSET %d", rowIndex);
    if (stmt) {
        if (stmt->step() == SQLITE_ROW) {
            int rowId = stmt->intOfColumn(0);
            delete stmt;
            ok = (db->execute("DELETE FROM user_unigrams WHERE rowid = %d", rowId) == SQLITE_OK) ? 1 : 0;
        } else {
            delete stmt;
        }
    }
    delete db;
    return ok;
}

int __stdcall KeyKeyPhrase_ImportFile(const wchar_t* userDbPath, const wchar_t* filePath) {
    if (!filePath || !*filePath) {
        return 0;
    }
    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }
    bool ok = BPMFUserPhraseHelper::Import(db, KeyKeyEngineRuntime::WideToUtf8(filePath));
    delete db;
    return ok ? 1 : 0;
}

int __stdcall KeyKeyPhrase_ExportFile(const wchar_t* userDbPath, const wchar_t* filePath) {
    if (!filePath || !*filePath) {
        return 0;
    }
    OVSQLiteConnection* db = OpenOrInitUserDb(userDbPath);
    if (!db) {
        return 0;
    }
    bool ok = BPMFUserPhraseHelper::Export(db, KeyKeyEngineRuntime::WideToUtf8(filePath));
    delete db;
    return ok ? 1 : 0;
}
