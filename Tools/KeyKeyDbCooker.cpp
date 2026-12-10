//
// KeyKeyDbCooker.cpp
// Reproducible native C++ database cooker for Yahoo! KeyKey (Windows 11 port).
// Populates CIN tables, Bopomofo absolute-order keys, punctuation unigrams,
// associated phrases, canned messages, and optional pure-source language model fallback.
//

#ifndef WIN32
#define WIN32
#endif
#ifndef OV_USE_SQLITE
#define OV_USE_SQLITE
#endif

#include <OpenVanilla.h>
#include <OVCINToSQLiteConvertor.h>
#include <Mandarin.h>
#include <Manjusri.h>
#include <LMDBHelper.h>
#include <BPMFUserPhraseHelper.h>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using namespace OpenVanilla;
using namespace Formosa::Mandarin;
using namespace Manjusri;

namespace {

string TrimLine(const string& s) {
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

bool IsChardefDirective(const string& trimmed, const char* arg) {
    vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
    return parts.size() >= 2 && parts[0] == "%chardef" && parts[1] == arg;
}

bool ImportCinTable(OVSQLiteConnection* db,
                    const string& cinPath,
                    const string& tableName,
                    bool convertBpmfToAbsOrder,
                    bool createValueIndex) {
    ifstream in(cinPath.c_str(), ios::binary);
    if (!in) {
        cerr << "Error: cannot open CIN file: " << cinPath << endl;
        return false;
    }

    stringstream transformed;
    string line;
    bool inChardef = false;
    const BopomofoKeyboardLayout* stdLayout = BopomofoKeyboardLayout::StandardLayout();

    while (getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (convertBpmfToAbsOrder) {
            string trimmed = TrimLine(line);
            if (IsChardefDirective(trimmed, "begin")) {
                inChardef = true;
                transformed << "%chardef begin\n";
                continue;
            }
            if (IsChardefDirective(trimmed, "end")) {
                inChardef = false;
                transformed << "%chardef end\n";
                continue;
            }
            if (inChardef && !trimmed.empty() && trimmed[0] != '#') {
                vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
                if (parts.size() >= 2) {
                    if (parts[0][0] == '_') {
                        transformed << parts[0] << " " << parts[1] << "\n";
                    } else {
                        BPMF syl = stdLayout->syllableFromKeySequence(parts[0]);
                        string absKey = syl.absoluteOrderString();
                        if (!absKey.empty()) {
                            transformed << absKey << " " << parts[1] << "\n";
                        }
                    }
                    continue;
                }
            }
        }
        transformed << line << "\n";
    }

    string payload = transformed.str();
    OVCINDataTableParser parser;
    OVCINDataTable* table = parser.CINDataTableFromString(payload.c_str(), payload.size());
    if (!table) {
        cerr << "Error: failed to parse CIN file: " << cinPath << endl;
        return false;
    }

    bool ok = OVCINToSQLiteConvertor::Convert(table, db, tableName, true);
    delete table;
    if (!ok) {
        cerr << "Error: failed to convert CIN table: " << tableName << endl;
        return false;
    }

    if (createValueIndex) {
        string valIdx = tableName + "-index-on-value";
        db->execute("CREATE INDEX IF NOT EXISTS %Q ON %Q (value)", valIdx.c_str(), tableName.c_str());
    }
    return true;
}

bool ImportBpmfPunctuations(OVSQLiteConnection* db, const string& punctCinPath) {
    ifstream in(punctCinPath.c_str(), ios::binary);
    if (!in) {
        cerr << "Error: cannot open punctuation CIN: " << punctCinPath << endl;
        return false;
    }

    db->execute("BEGIN");
    OVSQLiteStatement* insCin = db->prepare("INSERT INTO 'Mandarin-bpmf-cin' (key, value) VALUES (?, ?)");
    OVSQLiteStatement* checkUni = db->prepare("SELECT 1 FROM unigrams WHERE qstring = ? AND current = ? LIMIT 1");
    OVSQLiteStatement* insUni = db->prepare("INSERT INTO unigrams (qstring, current, probability, backoff) VALUES (?, ?, ?, 0.0)");

    bool inChardef = false;
    string line;
    map<string, int> orderCounters;
    while (getline(in, line)) {
        string trimmed = TrimLine(line);
        if (trimmed.empty() || trimmed[0] == '#') {
            continue;
        }
        if (IsChardefDirective(trimmed, "begin")) {
            inChardef = true;
            continue;
        }
        if (IsChardefDirective(trimmed, "end")) {
            inChardef = false;
            continue;
        }
        if (!inChardef) {
            continue;
        }
        vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
        if (parts.size() < 2) {
            continue;
        }
        const string& key = parts[0];
        const string& val = parts[1];

        if (insCin) {
            insCin->reset();
            insCin->bindTextToColumn(key, 1);
            insCin->bindTextToColumn(val, 2);
            insCin->step();
        }

        if ((key.rfind("_punctuation_", 0) == 0 || key.rfind("_ctrl_", 0) == 0) && checkUni && insUni) {
            checkUni->reset();
            checkUni->bindTextToColumn(key, 1);
            checkUni->bindTextToColumn(val, 2);
            bool exists = (checkUni->step() == SQLITE_ROW);
            if (!exists) {
                int rank = orderCounters[key]++;
                double prob = -1.0 - (0.01 * rank);
                insUni->reset();
                insUni->bindTextToColumn(key, 1);
                insUni->bindTextToColumn(val, 2);
                insUni->bindDoubleToColumn(prob, 3);
                insUni->step();
            }
        }
    }

    delete insCin;
    delete checkUni;
    delete insUni;
    db->execute("COMMIT");
    return true;
}

bool EnsureCoreLmTables(OVSQLiteConnection* db, const string& dataTablesDir, const string& takaoDataDir) {
    bool needsSeedUnigrams = !db->hasTable("unigrams");
    if (!needsSeedUnigrams) {
        OVSQLiteStatement* st = db->prepare("SELECT COUNT(*) FROM unigrams");
        if (st) {
            if (st->step() == SQLITE_ROW && st->intOfColumn(0) < 1000) {
                needsSeedUnigrams = true;
            }
            delete st;
        }
    }

    if (!db->hasTable("unigrams")) {
        db->execute("CREATE TABLE unigrams (qstring, current, probability, backoff)");
    }
    if (!db->hasTable("bigrams")) {
        db->execute("CREATE TABLE bigrams (qstring, previous, current, probability)");
    }
    db->execute("CREATE INDEX IF NOT EXISTS unigrams_index ON unigrams (qstring)");
    db->execute("CREATE INDEX IF NOT EXISTS unigrams_current_index ON unigrams (current)");
    db->execute("CREATE INDEX IF NOT EXISTS bigrams_index ON bigrams (qstring)");

    // Ensure special BOS / EOS / UNK tokens exist for Manjusri LanguageModel.
    auto ensureSpecial = [&](const char* qstr, double prob, double backoff) {
        OVSQLiteStatement* chk = db->prepare("SELECT 1 FROM unigrams WHERE qstring = %Q LIMIT 1", qstr);
        bool exists = false;
        if (chk) {
            exists = (chk->step() == SQLITE_ROW);
            delete chk;
        }
        if (!exists) {
            db->execute("INSERT INTO unigrams (qstring, current, probability, backoff) VALUES (%Q, '', %f, %f)", qstr, prob, backoff);
        }
    };
    ensureSpecial("!", -99.0, 0.0);
    ensureSpecial("$", -1.5, 0.0);
    ensureSpecial("*", -8.0, 0.0);

    if (!needsSeedUnigrams) {
        return true;
    }

    cout << "[KeyKeyDbCooker] Cooking offline unigram/bigram language model from upstream DataTables + Takao DataSource..." << endl;
    const BopomofoKeyboardLayout* stdLayout = BopomofoKeyboardLayout::StandardLayout();

    // 1. Seed single-character unigrams from DataTables/bpmf.cin (ordered by frequency rank in bpmf.cin)
    map<string, vector<string>> charToAbsKeys;
    map<string, int> keyRank;
    string bpmfCin = OVPathHelper::PathCat(dataTablesDir, "bpmf.cin");
    ifstream in(bpmfCin.c_str(), ios::binary);
    if (!in) {
        cerr << "Error: missing bpmf.cin for offline unigram cooking: " << bpmfCin << endl;
        return false;
    }

    db->execute("BEGIN");
    OVSQLiteStatement* insUni = db->prepare("INSERT INTO unigrams (qstring, current, probability, backoff) VALUES (?, ?, ?, -0.3)");
    bool inChardef = false;
    string line;
    set<pair<string, string>> insertedUnigrams;
    while (getline(in, line)) {
        string trimmed = TrimLine(line);
        if (IsChardefDirective(trimmed, "begin")) { inChardef = true; continue; }
        if (IsChardefDirective(trimmed, "end")) { inChardef = false; continue; }
        if (!inChardef || trimmed.empty() || trimmed[0] == '#') continue;

        vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
        if (parts.size() < 2 || parts[0][0] == '_') continue;
        BPMF syl = stdLayout->syllableFromKeySequence(parts[0]);
        string absKey = syl.absoluteOrderString();
        if (absKey.empty()) continue;

        charToAbsKeys[parts[1]].push_back(absKey);
        if (insertedUnigrams.insert(make_pair(absKey, parts[1])).second && insUni) {
            int r = keyRank[absKey]++;
            double prob = -2.2 - (0.12 * min(r, 40));
            insUni->reset();
            insUni->bindTextToColumn(absKey, 1);
            insUni->bindTextToColumn(parts[1], 2);
            insUni->bindDoubleToColumn(prob, 3);
            insUni->step();
        }
    }

    // 2. Apply explicit +bpmf overrides and curated Addendum phrases using first BPMF mapping.
    string overridesDir = OVPathHelper::PathCat(takaoDataDir, "Overrides");
    string addBpmfPath = OVPathHelper::PathCat(overridesDir, "Keke-AddBpmf.txt");
    ifstream addBpmf(addBpmfPath.c_str(), ios::binary);
    while (addBpmf && getline(addBpmf, line)) {
        string trimmed = TrimLine(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
        if (parts.size() >= 3 && parts[0] == "+bpmf") {
            string qs = BPMFUserPhraseHelper::QString(parts[2]).first;
            if (!qs.empty() && insertedUnigrams.insert(make_pair(qs, parts[1])).second && insUni) {
                insUni->reset();
                insUni->bindTextToColumn(qs, 1);
                insUni->bindTextToColumn(parts[1], 2);
                insUni->bindDoubleToColumn(-1.4, 3);
                insUni->step();
            }
        }
    }

    // Seed common high-frequency phrases from Takao Addendum/*.txt (e.g. FrequentPhrases.txt, Keke-Addendum.txt)
    string addendumDir = OVPathHelper::PathCat(takaoDataDir, "Addendum");
    vector<string> addendumFiles = OVDirectoryHelper::Glob(addendumDir, "*.txt");
    for (const string& af : addendumFiles) {
        ifstream fin(af.c_str(), ios::binary);
        while (fin && getline(fin, line)) {
            string phrase = TrimLine(line);
            if (phrase.empty() || phrase[0] == '#') continue;
            vector<string> cps = OVUTF8Helper::SplitStringByCodePoint(phrase);
            if (cps.size() < 2 || cps.size() > 6) continue;
            string qs;
            bool allMapped = true;
            for (const string& cp : cps) {
                auto it = charToAbsKeys.find(cp);
                if (it == charToAbsKeys.end() || it->second.empty()) {
                    allMapped = false;
                    break;
                }
                qs += it->second[0];
            }
            if (allMapped && insertedUnigrams.insert(make_pair(qs, phrase)).second && insUni) {
                insUni->reset();
                insUni->bindTextToColumn(qs, 1);
                insUni->bindTextToColumn(phrase, 2);
                insUni->bindDoubleToColumn(-1.8, 3);
                insUni->step();
            }
        }
    }

    // Seed common everyday phrases (ensures basic phrases like 你好 / 台灣 / 謝謝 / 輸入法 always rank cleanly offline)
    const vector<pair<string, string>> kEssentialPhrases = {
        {"你好", "ㄋㄧˇ,ㄏㄠˇ"}, {"您好", "ㄋㄧㄣˊ,ㄏㄠˇ"}, {"謝謝", "ㄒㄧㄝˋ,ㄒㄧㄝ˙"},
        {"台灣", "ㄊㄞˊ,ㄨㄢ"}, {"臺灣", "ㄊㄞˊ,ㄨㄢ"}, {"台北", "ㄊㄞˊ,ㄅㄟˇ"},
        {"輸入法", "ㄕㄨ,ㄖㄨˋ,ㄈㄚˇ"}, {"中文", "ㄓㄨㄥ,ㄨㄣˊ"}, {"電腦", "ㄉㄧㄢˋ,ㄋㄠˇ"},
        {"我們", "ㄨㄛˇ,ㄇㄣ˙"}, {"他們", "ㄊㄚ,ㄇㄣ˙"}, {"什麼", "ㄕㄜˊ,ㄇㄜ˙"},
        {"可以", "ㄎㄜˇ,ㄧˇ"}, {"沒有", "ㄇㄟˊ,ㄧㄡˇ"}, {"知道", "ㄓ,ㄉㄠˋ"},
        {"現在", "ㄒㄧㄢˋ,ㄗㄞˋ"}, {"今天", "ㄐㄧㄣ,ㄊㄧㄢ"}, {"明天", "ㄇㄧㄥˊ,ㄊㄧㄢ"},
        {"朋友", "ㄆㄥˊ,ㄧㄡˇ"}, {"時間", "ㄕˊ,ㄐㄧㄢ"}, {"問題", "ㄨㄣˋ,ㄊㄧˊ"},
        {"系統", "ㄒㄧˋ,ㄊㄨㄥˇ"}, {"測試", "ㄘㄜˋ,ㄕˋ"}, {"視窗", "ㄕˋ,ㄔㄨㄤ"},
        {"注音", "ㄓㄨˋ,ㄧㄣ"}, {"倉頡", "ㄘㄤ,ㄐㄧㄝˊ"}, {"設定", "ㄕㄜˋ,ㄉㄧㄥˋ"}
    };
    for (const auto& ep : kEssentialPhrases) {
        string qs = BPMFUserPhraseHelper::QString(ep.second).first;
        if (!qs.empty() && insertedUnigrams.insert(make_pair(qs, ep.first)).second && insUni) {
            insUni->reset();
            insUni->bindTextToColumn(qs, 1);
            insUni->bindTextToColumn(ep.first, 2);
            insUni->bindDoubleToColumn(-1.2, 3);
            insUni->step();
        }
    }

    // 3. Seed bigrams from Takao Overrides/Keke-AddBigram.txt
    OVSQLiteStatement* insBi = db->prepare("INSERT INTO bigrams (qstring, previous, current, probability) VALUES (?, ?, ?, -1.0)");
    string addBiPath = OVPathHelper::PathCat(overridesDir, "Keke-AddBigram.txt");
    ifstream addBi(addBiPath.c_str(), ios::binary);
    while (addBi && getline(addBi, line)) {
        string trimmed = TrimLine(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        vector<string> parts = OVStringHelper::SplitBySpacesOrTabs(trimmed);
        if (parts.size() >= 3 && parts[0] == "+2") {
            auto mapPhrase = [&](const string& ph) -> string {
                vector<string> cps = OVUTF8Helper::SplitStringByCodePoint(ph);
                string qs;
                for (const string& cp : cps) {
                    auto it = charToAbsKeys.find(cp);
                    if (it == charToAbsKeys.end() || it->second.empty()) return "";
                    qs += it->second[0];
                }
                return qs;
            };
            string q1 = mapPhrase(parts[1]);
            string q2 = mapPhrase(parts[2]);
            if (!q1.empty() && !q2.empty() && insBi) {
                insBi->reset();
                insBi->bindTextToColumn(q1 + " " + q2, 1);
                insBi->bindTextToColumn(parts[1], 2);
                insBi->bindTextToColumn(parts[2], 3);
                insBi->step();
            }
        }
    }

    delete insUni;
    delete insBi;
    db->execute("COMMIT");
    return true;
}

bool BuildAssociatedPhrases(OVSQLiteConnection* db) {
    db->execute("DROP TABLE IF EXISTS associated_phrases");
    db->execute("CREATE TABLE associated_phrases (headchar, data)");
    db->execute("CREATE INDEX associated_phrases_index ON associated_phrases (headchar)");

    map<string, vector<pair<double, string>>> byHead;
    OVSQLiteStatement* stmt = db->prepare(
        "SELECT current, probability FROM unigrams "
        "WHERE substr(qstring, 1, 1) != '_' AND length(current) >= 2 AND length(current) <= 4 "
        "ORDER BY probability DESC");
    if (stmt) {
        while (stmt->step() == SQLITE_ROW) {
            const char* cur = stmt->textOfColumn(0);
            double prob = stmt->doubleOfColumn(1);
            if (!cur || !*cur) continue;
            vector<string> cps = OVUTF8Helper::SplitStringByCodePoint(cur);
            if (cps.size() < 2 || cps.size() > 4) continue;
            // Ensure head char is 3-byte UTF-8 CJK character
            if (cps[0].size() != 3) continue;
            string tail;
            for (size_t i = 1; i < cps.size(); ++i) {
                tail += cps[i];
            }
            auto& vec = byHead[cps[0]];
            if (vec.size() < 18) {
                bool dup = false;
                for (const auto& existing : vec) {
                    if (existing.second == tail) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    vec.emplace_back(prob, tail);
                }
            }
        }
        delete stmt;
    }

    db->execute("BEGIN");
    OVSQLiteStatement* ins = db->prepare("INSERT INTO associated_phrases (headchar, data) VALUES (?, ?)");
    for (const auto& kv : byHead) {
        string joined;
        for (size_t i = 0; i < kv.second.size(); ++i) {
            if (i > 0) joined.push_back(',');
            joined += kv.second[i].second;
        }
        if (ins) {
            ins->reset();
            ins->bindTextToColumn(kv.first, 1);
            ins->bindTextToColumn(joined, 2);
            ins->step();
        }
    }
    delete ins;
    db->execute("COMMIT");
    return true;
}

bool PopulatePrepopulatedServiceData(OVSQLiteConnection* db, const string& onlineDataDir) {
    db->execute("CREATE TABLE IF NOT EXISTS prepopulated_service_data (key, value)");
    db->execute("CREATE INDEX IF NOT EXISTS prepopulated_service_data_index ON prepopulated_service_data (key)");

    string cannedPath = OVPathHelper::PathCat(onlineDataDir, "CannedMessages.plist");
    pair<char*, size_t> data = OVFileHelper::SlurpFile(cannedPath, true);
    if (!data.first || !data.second) {
        cerr << "Warning: CannedMessages.plist not found at " << cannedPath << endl;
        return false;
    }

    string content(data.first, data.second);
    free(data.first);

    stringstream ts;
    ts << static_cast<long long>(time(nullptr));

    db->execute("BEGIN");
    db->execute("DELETE FROM prepopulated_service_data WHERE key IN ('canned_messages', 'canned_messages_timestamp', 'onekey_services', 'onekey_services_timestamp')");
    db->execute("INSERT INTO prepopulated_service_data (key, value) VALUES ('canned_messages', %Q)", content.c_str());
    db->execute("INSERT INTO prepopulated_service_data (key, value) VALUES ('canned_messages_timestamp', %Q)", ts.str().c_str());
    db->execute("COMMIT");
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 4) {
        cerr << "Usage: KeyKeyDbCooker <output_db> <DataTables_dir> <Takao_dir> [version]" << endl;
        return 1;
    }

    string dbPath = argv[1];
    string dataTablesDir = argv[2];
    string takaoDir = argv[3];
    string version = (argc >= 5) ? argv[4] : "2.0.0-win11";

    string parentDir = OVPathHelper::DirectoryFromPath(dbPath);
    if (!parentDir.empty()) {
        OVDirectoryHelper::MakeDirectoryWithImmediates(parentDir);
    }

    OVSQLiteConnection* db = OVSQLiteConnection::Open(dbPath);
    if (!db) {
        cerr << "Error: cannot open SQLite DB: " << dbPath << endl;
        return 1;
    }
    db->execute("PRAGMA page_size = 8192");
    db->execute("PRAGMA synchronous = OFF");

    string takaoDataDir = OVPathHelper::PathCat(takaoDir, "DataSource");
    string onlineDataDir = OVPathHelper::PathCat(takaoDir, "OnlineData");

    if (!EnsureCoreLmTables(db, dataTablesDir, takaoDataDir)) {
        delete db;
        return 2;
    }

    cout << "[KeyKeyDbCooker] Importing CIN tables..." << endl;
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "bpmf-ext.cin"), "Mandarin-bpmf-cin", true, true)) { delete db; return 3; }
    if (!ImportBpmfPunctuations(db, OVPathHelper::PathCat(dataTablesDir, "bpmf-punctuations.cin"))) { delete db; return 4; }
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "cj-ext.cin"), "Generic-cj-cin", false, true)) { delete db; return 5; }
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "simplex-ext.cin"), "Generic-simplex-cin", false, false)) { delete db; return 6; }
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "cj-punctuations-halfwidth.cin"), "Punctuations-cj-halfwidth-cin", false, false)) { delete db; return 7; }
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "cj-punctuations-mixedwidth.cin"), "Punctuations-cj-mixedwidth-cin", false, false)) { delete db; return 8; }
    if (!ImportCinTable(db, OVPathHelper::PathCat(dataTablesDir, "bopomofo-correction.cin"), "BopomofoCorrection-bopomofo-correction-cin", false, false)) { delete db; return 9; }

    cout << "[KeyKeyDbCooker] Building associated_phrases and prepopulated_service_data..." << endl;
    BuildAssociatedPhrases(db);
    PopulatePrepopulatedServiceData(db, onlineDataDir);

    {
        LMDBHelper helper(db, false);
        helper.setVersion(version);
    }

    db->execute("ANALYZE");
    db->execute("VACUUM");

    const char* tables[] = {
        "unigrams", "bigrams", "associated_phrases", "Mandarin-bpmf-cin",
        "Generic-cj-cin", "Generic-simplex-cin", "Punctuations-cj-halfwidth-cin",
        "Punctuations-cj-mixedwidth-cin", "BopomofoCorrection-bopomofo-correction-cin",
        "prepopulated_service_data", "cooked_information"
    };
    for (const char* t : tables) {
        OVSQLiteStatement* cnt = db->prepare("SELECT COUNT(*) FROM %Q", t);
        int n = -1;
        if (cnt) {
            if (cnt->step() == SQLITE_ROW) {
                n = cnt->intOfColumn(0);
            }
            delete cnt;
        }
        cout << "  table " << t << ": " << n << " rows" << endl;
        if (n <= 0) {
            cerr << "Error: table " << t << " is empty after cooking!" << endl;
            delete db;
            return 10;
        }
    }

    delete db;
    cout << "[KeyKeyDbCooker] Successfully cooked " << dbPath << " (version " << version << ")" << endl;
    return 0;
}
