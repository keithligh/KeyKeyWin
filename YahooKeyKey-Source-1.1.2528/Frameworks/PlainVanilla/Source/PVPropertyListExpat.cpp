//
// PVPropertyListExpat.cpp
//
// Copyright (c) 2007-2010 Lukhnos D. Liu (http://lukhnos.org)
//
// Permission is hereby granted, free of charge, to any person
// obtaining a copy of this software and associated documentation
// files (the "Software"), to deal in the Software without
// restriction, including without limitation the rights to use,
// copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following
// conditions:
//
// The above copyright notice and this permission notice shall be
// included in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
// EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
// OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
// HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
// WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
// OTHER DEALINGS IN THE SOFTWARE.
//

#include "OVBase.h"
#include "OVKeyValueMap.h"
#include "OVFileHelper.h"
#include "PVPlistValue.h"
#include "PVPropertyList.h"
#include <iostream>
#include <sstream>
#include <string>
#include <expat.h>
#include <stdio.h>
#include <stdlib.h>
#include <set>
#include <sstream>

namespace OpenVanilla {

    class PVExpatPlistParser {
    protected:
        PVPlistValue* last;
        vector<PVPlistValue*> stack;
        vector<string> keyStack;
        PVPlistValue* current;
        string m_stringBuffer;
        
        PVPlistValue* validLast()
        {
            if (!stack.size() && !keyStack.size() && last)
                return last->copy();

            return 0;
        }

    public:
        PVExpatPlistParser()
            : current(0)
            , last(0)
        {
        }

        ~PVExpatPlistParser()
        {
            set<PVPlistValue*> s;

            s.insert(current);
            s.insert(last);
            
            for (vector<PVPlistValue*>::iterator iter = stack.begin() ; iter != stack.end() ; ++iter)
                s.insert(*iter);

            for (set<PVPlistValue*>::iterator siter = s.begin() ; siter != s.end() ; ++siter)
                if (*siter)
                    delete *siter;
        }
        

        static PVPlistValue* Parse(const char* buf, size_t bufSize = 0)
        {
            PVExpatPlistParser parsedData;
            
            size_t readSize = bufSize ? bufSize : strlen(buf);

            XML_Parser parser = XML_ParserCreate("UTF-8");
            XML_SetElementHandler(parser, PVExpatPlistParser::Start, PVExpatPlistParser::End);
            XML_SetCharacterDataHandler(parser, PVExpatPlistParser::CharData);
            XML_SetUserData(parser, &parsedData);

			try {
				XML_Parse(parser, buf, (int)readSize, 1);
			}
			catch (...) {
				XML_ParserFree(parser);
				return 0;
			}
            XML_ParserFree(parser);
            
            PVPlistValue* last = parsedData.validLast();        
            return last;
        }
            
    protected:
        static void Start(void *data, const char *el, const char **attr) {
            PVExpatPlistParser* parsedData = (PVExpatPlistParser*)data;

            string element = el;
            parsedData->m_stringBuffer.clear();

            if (element == "plist") {
            }
            else if (element == "dict") {
                if (parsedData->stack.size())
                    parsedData->stack.push_back(parsedData->current);
                    
                parsedData->current = new PVPlistValue(PVPlistValue::Dictionary);

                if (!parsedData->stack.size()) {
                    parsedData->stack.push_back(parsedData->current);
                }
            }
            else if (element == "array") {
                parsedData->stack.push_back(parsedData->current);            
                parsedData->current = new PVPlistValue(PVPlistValue::Array);
            }    
            else if (element == "string" || element == "real") {
                parsedData->stack.push_back(parsedData->current);            
                parsedData->current = new PVPlistValue(PVPlistValue::String);
            }
            else {
                parsedData->stack.push_back(parsedData->current);
                parsedData->current = 0;
            }
        }
        
        
        static void End(void *data, const char *el)
        {            
            PVExpatPlistParser* parsedData = (PVExpatPlistParser*)data;
            if (!parsedData->stack.size()) return;

            string element = el;

            PVPlistValue* previous = parsedData->stack.back();
            
            parsedData->stack.pop_back();
            if (!parsedData->stack.size()) {
                parsedData->last = previous;                
                parsedData->current = 0;
                return;
            }
            
            PVPlistValue* current = parsedData->current;
            if (current) {
                if (current->type() == PVPlistValue::String)
                    current->setStringValue(parsedData->m_stringBuffer);
                
                if (previous) {
                    switch(previous->type()) {
                    case PVPlistValue::Array:
                        previous->addArrayElement(current);
                        break;
                    case PVPlistValue::Dictionary:
						if (!parsedData->keyStack.size()) {
							throw 1;
						}

                        string key = parsedData->keyStack.back();                        
                        previous->setKeyValue(key, current);
                        parsedData->keyStack.pop_back();
                        break;
                    }
                }
                
                delete current;
            }

            if (element == "key")
                parsedData->keyStack.push_back(parsedData->m_stringBuffer);

            parsedData->current = previous;
        }
            
        static void CharData(void *data, const XML_Char *s, int len)
        {
            PVExpatPlistParser* parsedData = (PVExpatPlistParser*)data;
            parsedData->m_stringBuffer.append(s, len);
        }
    };
};

namespace OpenVanilla {
    
PVPlistValue* PVPropertyList::ParsePlistFromString(const char* stringData)
{
    return PVExpatPlistParser::Parse(stringData, strlen(stringData));  
}
    
PVPlistValue* PVPropertyList::ParsePlist(const string& filename)
{
    pair<char*, size_t> data = OVFileHelper::SlurpFile(filename);
    if (!data.first || !data.second) {
        return 0;
    }
    
    PVPlistValue* dictValue = PVExpatPlistParser::Parse(data.first, data.second);  
    free(data.first);
    return dictValue;
}

bool PVPropertyList::WritePlist(const string& filename, PVPlistValue* rootDictionary)
{
    if (!rootDictionary)
        return false;

    if (rootDictionary->type() != PVPlistValue::Dictionary)
        return false;

	stringstream sst;
    sst << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>" << endl;
    
    #ifndef WIN32
    // we suppress DTD because this really slows .NET's XML parser down...
    sst << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">" << endl;
    #endif
    
    sst << "<plist version=\"1.0\">" << endl;
    sst << *rootDictionary;
    sst << "</plist>" << endl;

    string payload = sst.str();

#ifdef WIN32
    static volatile LONG s_writeSeq = 0;
    LONG seq = InterlockedIncrement(&s_writeSeq);
    stringstream tmpNameStream;
    tmpNameStream << filename << "." << GetCurrentProcessId() << "." << GetCurrentThreadId() << "." << GetTickCount() << "." << seq << ".tmp";
    string tmpFilename = tmpNameStream.str();

    FILE *f = OVFileHelper::OpenStream(tmpFilename, "wb");
    if (!f) {
        return false;
    }

    size_t written = fwrite(payload.data(), 1, payload.size(), f);
    int flushRc = fflush(f);
    int closeRc = fclose(f);

    wstring wTmp = OVUTF16::FromUTF8(tmpFilename);
    wstring wDst = OVUTF16::FromUTF8(filename);
    if (written != payload.size() || flushRc != 0 || closeRc != 0) {
        DeleteFileW(wTmp.c_str());
        return false;
    }

    bool moved = false;
    for (int attempt = 0; attempt <= 10; ++attempt) {
        if (MoveFileExW(wTmp.c_str(), wDst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            moved = true;
            break;
        }
        DWORD err = GetLastError();
        if ((err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) || attempt == 10) {
            break;
        }
        Sleep(10);
    }
    if (!moved) {
        DeleteFileW(wTmp.c_str());
        return false;
    }
    return true;
#else
	FILE *f = OVFileHelper::OpenStream(filename, "w");
	if (!f) {
		return false;
	}
	int putRc = fputs(payload.c_str(), f);
	int closeRc = fclose(f);
	return (putRc != EOF && closeRc == 0);
#endif
}

};
