//
// PhraseBridge.h
// C-ABI helper for reading, editing, importing, and exporting Smart Mandarin user phrases.
//

#pragma once

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns number of rows in user_unigrams, or -1 on error.
int __stdcall KeyKeyPhrase_GetCount(const wchar_t* userDbPath);

// Copies phrase and comma-separated Bopomofo reading at 0-based rowIndex.
// Returns 1 on success, 0 on out-of-range/error.
int __stdcall KeyKeyPhrase_GetRow(const wchar_t* userDbPath,
                                  int rowIndex,
                                  wchar_t* phraseOut,
                                  int phraseCap,
                                  wchar_t* readingOut,
                                  int readingCap);

// Looks up candidate Bopomofo readings for a single Chinese character from KeyKey.db.
// Writes pipe-separated readings (e.g. L"ㄏㄠˇ|ㄏㄠˋ") into readingsOut.
int __stdcall KeyKeyPhrase_GetReadingsForChar(const wchar_t* systemDbPath,
                                              const wchar_t* singleChar,
                                              wchar_t* readingsOut,
                                              int readingsCap);

// Adds or updates a user phrase with comma-separated Bopomofo reading (e.g. L"ㄋㄧˇ,ㄏㄠˇ").
// Returns 1 on success, 0 on error.
int __stdcall KeyKeyPhrase_AddOrUpdate(const wchar_t* userDbPath,
                                       const wchar_t* phrase,
                                       const wchar_t* bpmfReading);

// Deletes row at 0-based rowid order offset (retained for ABI backwards compatibility).
int __stdcall KeyKeyPhrase_DeleteRow(const wchar_t* userDbPath,
                                     int rowIndex);

// Deletes row(s) matching exact phrase and Bopomofo reading.
// Returns 1 if at least one matching row was deleted, 0 if not found or on error.
int __stdcall KeyKeyPhrase_DeletePhrase(const wchar_t* userDbPath,
                                        const wchar_t* phrase,
                                        const wchar_t* bpmfReading);

// Imports phrases from a UTF-8 text file (compatible with Yahoo! KeyKey PhraseEditor export format).
int __stdcall KeyKeyPhrase_ImportFile(const wchar_t* userDbPath,
                                      const wchar_t* filePath);

// Exports user_unigrams to a UTF-8 text file.
int __stdcall KeyKeyPhrase_ExportFile(const wchar_t* userDbPath,
                                      const wchar_t* filePath);

#ifdef __cplusplus
}
#endif
