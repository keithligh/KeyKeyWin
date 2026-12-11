/*
Copyright (c) 2012, Yahoo! Inc.  All rights reserved.
Copyrights licensed under the New BSD License. See the accompanying LICENSE
file for terms.
*/

#include "BPMFUserPhraseHelper.h"
#include "Mandarin.h"
#include "StringVectorHelper.h"
#include <cstring>
#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO
#include "Minotaur.h"
#endif

#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO
using namespace std;
pair<char*, size_t> ObtenirUserDonneCle();
int sqlite3_rekey(sqlite3 *db, const void *pKey, int nKey);
#endif

#define MANJUSRI_EXPORT_KEY     "mjsrexport"

namespace Manjusri {

using namespace Formosa::Mandarin;

const pair<string, size_t> BPMFUserPhraseHelper::QString(const string& bpmfString)
{
    size_t size = 0;
    string result;
    
    vector<string> bpmfs = OVStringHelper::Split(bpmfString, ',');
    for (vector<string>::const_iterator biter = bpmfs.begin() ; biter != bpmfs.end() ; ++biter) {
        BPMF b = BPMF::FromComposedString(*biter);
        if (b.isEmpty())
            continue;
            
        result += b.absoluteOrderString();
        ++size;
    }
    
    return pair<string, size_t>(result, size);
}

const string BPMFUserPhraseHelper::BPMFString(const string& absString)
{
    vector<string> result;
    size_t len = absString.size();
    if (len % 2)
        return string();
        
    for (size_t i = 0 ; i < len ; i += 2) {
        string as = absString.substr(i, 2);
        BPMF bpmf = BPMF::FromAbsoluteOrderString(as);
        result.push_back(bpmf.composedString());
    }
    
    return SVH::Join(result, ",");
}

bool BPMFUserPhraseHelper::Import(OVSQLiteConnection* db, const string& filename)
{
    if (!db)
        return false;

    ifstream ifs;
    OVFileHelper::OpenIFStream(ifs, filename, ios_base::in);
    if (!ifs.is_open())
        return false;

    string line;
    getline(ifs, line);

    // currently accepts only one format
    if (!OVWildcard::Match(line, "*MJSR version 1.0.0*")) {
        ifs.close();
        return false;
    }

    struct ImportedPhraseRow {
        string qstring;
        string current;
        string probability;
        string backoff;
    };
    vector<ImportedPhraseRow> rows;

    OVWildcard comment("# *");
    OVWildcard dbBegin("*<database>*");
    OVWildcard dbEnd("*</database>*");
    bool sawDatabaseBegin = false;
    bool sawDatabaseEnd = false;

    while (getline(ifs, line)) {
        if (comment.match(line)) {
            continue;
        }
        if (dbBegin.match(line)) {
            sawDatabaseBegin = true;
            break;
        }

        vector<string> entry = OVStringHelper::SplitBySpacesOrTabs(line);
        if (entry.size() < 4)
            continue;

        pair<string, size_t> qstring = QString(entry[1]);
        vector<string> currentBlocks = OVUTF8Helper::SplitStringByCodePoint(entry[0]);

        if (!qstring.first.size() || !qstring.second || qstring.second != currentBlocks.size())
            continue;

        ImportedPhraseRow row;
        row.qstring = qstring.first;
        row.current = entry[0];
        row.probability = entry[2];
        row.backoff = entry[3];
        rows.push_back(row);
    }

    string dbHex;
    if (sawDatabaseBegin) {
        while (getline(ifs, line)) {
            if (dbEnd.match(line)) {
                sawDatabaseEnd = true;
                break;
            }
            dbHex += line;
        }
    }
    ifs.close();

    string cacheImportTempFile;
    bool attachedExport = false;
    if (sawDatabaseBegin) {
        if (!sawDatabaseEnd) {
            return false;
        }

#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO
        pair<char*, size_t> binData = Minotaur::Minos::BinaryFromHexString(dbHex);
        if (!binData.first || binData.second == 0) {
            if (binData.first) {
                free(binData.first);
            }
            return false;
        }
        cacheImportTempFile = OVDirectoryHelper::GenerateTempFilename();
        FILE* f = OVFileHelper::OpenStream(cacheImportTempFile, "wb");
        if (!f) {
            free(binData.first);
            return false;
        }
        size_t written = fwrite(binData.first, 1, binData.second, f);
        int flushRc = fflush(f);
        int closeRc = fclose(f);
        free(binData.first);
        if (written != binData.second || flushRc != 0 || closeRc != 0) {
            OVPathHelper::RemoveEverythingAtPath(cacheImportTempFile);
            return false;
        }
        if (db->execute("ATTACH DATABASE %Q AS export KEY %Q", cacheImportTempFile.c_str(), MANJUSRI_EXPORT_KEY) != SQLITE_OK) {
            OVPathHelper::RemoveEverythingAtPath(cacheImportTempFile);
            return false;
        }
        attachedExport = true;
#else
        vector<unsigned char> decoded;
        decoded.reserve(dbHex.size() / 2);
        int hi = -1;
        for (size_t i = 0; i < dbHex.size(); ++i) {
            char c = dbHex[i];
            int val = -1;
            if (c >= '0' && c <= '9') val = c - '0';
            else if (c >= 'a' && c <= 'f') val = 10 + (c - 'a');
            else if (c >= 'A' && c <= 'F') val = 10 + (c - 'A');
            else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            else return false;

            if (hi < 0) {
                hi = val;
            } else {
                decoded.push_back(static_cast<unsigned char>((hi << 4) | val));
                hi = -1;
            }
        }
        if (hi >= 0 || decoded.size() < 16 || std::memcmp(&decoded[0], "SQLite format 3\0", 16) != 0) {
            return false;
        }

        cacheImportTempFile = OVDirectoryHelper::GenerateTempFilename();
        FILE* f = OVFileHelper::OpenStream(cacheImportTempFile, "wb");
        if (!f) {
            return false;
        }
        size_t written = fwrite(&decoded[0], 1, decoded.size(), f);
        int flushRc = fflush(f);
        int closeRc = fclose(f);
        if (written != decoded.size() || flushRc != 0 || closeRc != 0) {
            OVPathHelper::RemoveEverythingAtPath(cacheImportTempFile);
            return false;
        }
        if (db->execute("ATTACH DATABASE %Q AS export", cacheImportTempFile.c_str()) != SQLITE_OK) {
            OVPathHelper::RemoveEverythingAtPath(cacheImportTempFile);
            return false;
        }
        attachedExport = true;
#endif
    }

    auto cleanupAttached = [&]() {
        if (attachedExport) {
            db->execute("DETACH DATABASE export");
            attachedExport = false;
        }
        if (!cacheImportTempFile.empty()) {
            OVPathHelper::RemoveEverythingAtPath(cacheImportTempFile);
            cacheImportTempFile.clear();
        }
    };

    OVSQLiteStatement* insert = db->prepare("INSERT INTO user_unigrams VALUES(?, ?, ?, ?)");
    OVSQLiteStatement* select = db->prepare("SELECT * FROM user_unigrams where qstring = ? and current = ?");
    if (!insert || !select) {
        delete insert;
        delete select;
        cleanupAttached();
        return false;
    }

    if (db->execute("BEGIN IMMEDIATE") != SQLITE_OK) {
        delete insert;
        delete select;
        cleanupAttached();
        return false;
    }

    bool txOk = true;
    if (sawDatabaseBegin) {
        auto queryExportTableCount = [&](const char* tableName, int& outCount) -> bool {
            outCount = 0;
            OVSQLiteStatement* checkStmt = db->prepare(
                "SELECT count(*) FROM export.sqlite_master WHERE type='table' AND name=%Q", tableName);
            if (!checkStmt) {
                return false;
            }
            bool stepped = (checkStmt->step() == SQLITE_ROW);
            if (stepped) {
                outCount = checkStmt->intOfColumn(0);
            }
            delete checkStmt;
            return stepped;
        };

        int bigramTables = 0;
        int overrideTables = 0;
        if (!queryExportTableCount("user_bigram_cache", bigramTables) || bigramTables <= 0 ||
            !queryExportTableCount("user_candidate_override_cache", overrideTables)) {
            txOk = false;
        }

        if (txOk && db->hasTable("user_bigram_cache")) {
            if (db->execute("DELETE FROM user_bigram_cache") != SQLITE_OK ||
                db->execute("INSERT INTO user_bigram_cache (qstring, previous, current, probability) "
                            "SELECT qstring, previous, current, probability FROM export.user_bigram_cache") != SQLITE_OK) {
                txOk = false;
            }
        }
        if (txOk && db->hasTable("user_candidate_override_cache") && overrideTables > 0) {
            if (db->execute("DELETE FROM user_candidate_override_cache") != SQLITE_OK ||
                db->execute("INSERT INTO user_candidate_override_cache (qstring, current) "
                            "SELECT qstring, current FROM export.user_candidate_override_cache") != SQLITE_OK) {
                txOk = false;
            }
        }
    }

    for (size_t i = 0; txOk && i < rows.size(); ++i) {
        const ImportedPhraseRow& row = rows[i];
        bool found = false;
        select->reset();
        select->bindTextToColumn(row.qstring, 1);
        select->bindTextToColumn(row.current, 2);
        while (select->step() == SQLITE_ROW) {
            found = true;
        }
        if (found) {
            continue;
        }

        insert->reset();
        insert->bindTextToColumn(row.qstring, 1);
        insert->bindTextToColumn(row.current, 2);
        insert->bindTextToColumn(row.probability, 3);
        insert->bindTextToColumn(row.backoff, 4);
        if (insert->step() != SQLITE_DONE) {
            txOk = false;
        }
    }

    delete insert;
    delete select;

    if (txOk) {
        if (db->execute("COMMIT") != SQLITE_OK) {
            db->execute("ROLLBACK");
            txOk = false;
        }
    } else {
        db->execute("ROLLBACK");
    }

    cleanupAttached();
    return txOk;
}

bool BPMFUserPhraseHelper::Export(OVSQLiteConnection* db, const string& filename)
{
    if (!db)
        return false;

    OVSQLiteStatement* select = db->prepare("SELECT * FROM user_unigrams");
    if (!select)
        return false;

    ofstream ofs;
    OVFileHelper::OpenOFStream(ofs, filename, ios_base::out);
    if (!ofs.is_open()) {
        delete select;
        return false;
    }

    ofs << "MJSR version 1.0.0" << endl;
    if (!ofs.good()) {
        delete select;
        ofs.close();
        return false;
    }

    int stepRc = SQLITE_OK;
    while ((stepRc = select->step()) == SQLITE_ROW) {
        const char* c0 = select->textOfColumn(0);
        const char* c1 = select->textOfColumn(1);
        const char* c2 = select->textOfColumn(2);
        const char* c3 = select->textOfColumn(3);
        string qstring = c0 ? c0 : "";
        string current = c1 ? c1 : "";
        string probability = c2 ? c2 : "";
        string backoff = c3 ? c3 : "";

        if (OVWildcard::Match(qstring, "*punctuation*") || OVWildcard::Match(qstring, "*passthru*"))
            continue;

        ofs << current << "\t" << BPMFString(qstring) << "\t" << probability << "\t" << backoff << endl;
        if (!ofs.good()) {
            break;
        }
    }
    delete select;
    if (stepRc != SQLITE_DONE || !ofs.good()) {
        ofs.close();
        return false;
    }

    string cacheExportTempFile = OVDirectoryHelper::GenerateTempFilename();
#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO
    int attachRc = db->execute("ATTACH DATABASE %Q AS export KEY %Q", cacheExportTempFile.c_str(), MANJUSRI_EXPORT_KEY);
#else
    int attachRc = db->execute("ATTACH DATABASE %Q AS export", cacheExportTempFile.c_str());
#endif
    if (attachRc != SQLITE_OK) {
        OVPathHelper::RemoveEverythingAtPath(cacheExportTempFile);
        ofs.close();
        return false;
    }

    bool cacheOk =
        (db->execute("CREATE TABLE export.user_bigram_cache (qstring, previous, current, probability)") == SQLITE_OK) &&
        (db->execute("CREATE TABLE export.user_candidate_override_cache (qstring, current)") == SQLITE_OK);
    if (cacheOk && db->hasTable("user_bigram_cache")) {
        cacheOk = (db->execute("INSERT INTO export.user_bigram_cache (qstring, previous, current, probability) "
                               "SELECT qstring, previous, current, probability FROM user_bigram_cache") == SQLITE_OK);
    }
    if (cacheOk && db->hasTable("user_candidate_override_cache")) {
        cacheOk = (db->execute("INSERT INTO export.user_candidate_override_cache (qstring, current) "
                               "SELECT qstring, current FROM user_candidate_override_cache") == SQLITE_OK);
    }
    if (db->execute("DETACH DATABASE export") != SQLITE_OK) {
        cacheOk = false;
    }
    if (!cacheOk) {
        OVPathHelper::RemoveEverythingAtPath(cacheExportTempFile);
        ofs.close();
        return false;
    }

    pair<char*, size_t> data = OVFileHelper::SlurpFile(cacheExportTempFile);
    OVPathHelper::RemoveEverythingAtPath(cacheExportTempFile);
    if (!data.first || data.second == 0) {
        if (data.first) {
            free(data.first);
        }
        ofs.close();
        return false;
    }

    ofs << endl;
    ofs << "# What follows is the \"Automatic Learning\" database, do not remove this" << endl;
    ofs << "<database>";
    ofs << hex;

    for (size_t i = 0; i < data.second; i++) {
        if (!(i % 30)) {
            ofs << endl;
        }
        ofs.width(2);
        ofs.fill('0');
        unsigned char c = static_cast<unsigned char>(data.first[i]);
        ofs << static_cast<unsigned int>(c);
        if (!ofs.good()) {
            break;
        }
    }

    ofs << endl << "</database>" << endl;
    free(data.first);

    if (!ofs.good()) {
        ofs.close();
        return false;
    }
    ofs.flush();
    if (!ofs.good()) {
        ofs.close();
        return false;
    }
    ofs.close();
    return !ofs.fail();
}

OVSQLiteConnection* BPMFUserPhraseHelper::OpenUserPhraseDB(OVPathInfo* pathInfo, OVLoaderService* loaderService)
{        
    OVDirectoryHelper::CheckDirectory(pathInfo->writablePath);

    string filename = OVPathHelper::PathCat(pathInfo->writablePath, "SmartMandarinUserData.db");
    loaderService->logger("BPMFUserPhraseHelper") << "attempting to open " << filename << endl;
    OVSQLiteConnection* userDB = OVSQLiteConnection::Open(filename);

	#ifdef OVIMSMARTMANDARIN_USE_SQLITE_CRYPTO
    pair<char*, size_t> cle = ObtenirUserDonneCle();
    if (cle.first) {
        sqlite3_key(userDB->connection(), cle.first, (int)cle.second);
        free(cle.first);
    }
	#endif

    return userDB;
}
    
};
