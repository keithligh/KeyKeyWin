//
// KeyKeyTsfTests.cpp
// Automated verification of KeyKeyTSF DLL COM exports, TSF interfaces, DisplayAttributeProvider,
// Virtual-Key routing (Shift tap, CapsLock, idle Space/Tab pass-through, Ctrl+\), UI windows,
// DPI clamping, and taskbar badge icon rendering.
//

#include "../WindowsModern/Core/KeyKeyEngine.h"
#include "../WindowsModern/TSF/ComServer.h"
#include "../WindowsModern/TSF/DisplayAttribute.h"
#include "../WindowsModern/TSF/EditSession.h"
#include "../WindowsModern/TSF/Guids.h"
#include "../WindowsModern/TSF/TextService.h"
#include "../WindowsModern/TSF/CandidateWindow.h"
#include "../WindowsModern/TSF/FloatingBarWindow.h"
#include "../WindowsModern/TSF/InputBufferWindow.h"
#include "../WindowsModern/TSF/NotifyWindow.h"
#include "../WindowsModern/TSF/PunctuationKeyboardWindow.h"
#include "../WindowsModern/TSF/SymbolWindow.h"
#include "../WindowsModern/TSF/LangBarButton.h"
#include "../WindowsModern/TSF/UIElement.h"
#include "../WindowsModern/TSF/ThemeHelper.h"
#include "../WindowsModern/TSF/UiHostClient.h"

#include <aclapi.h>
#include <dwmapi.h>
#include <msctf.h>
#include <ctffunc.h>
#include <inputscope.h>
#include <olectl.h>
#include <sddl.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace KeyKeyWin;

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

using DllGetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
using DllCanUnloadNowFn = HRESULT(STDAPICALLTYPE*)();

struct RecordedAttrSpan {
    LONG start;
    LONG end;
    LONG atom;
};

class MockTfRange final : public ITfRange {
public:
    MockTfRange(LONG start, LONG end) : m_start(start), m_end(end) {}

    LONG start() const { return m_start; }
    LONG end() const { return m_end; }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfRange)) {
            *ppv = static_cast<ITfRange*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }

    STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG* pcch) override {
        if (pcch) *pcch = 0;
        return S_OK;
    }
    STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR*, LONG) override { return S_OK; }
    STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
    STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }

    STDMETHODIMP ShiftStart(TfEditCookie, LONG cchReq, LONG* pcch, const TF_HALTCOND* pHalt) override {
        LONG target = m_start + cchReq;
        if (pHalt && pHalt->pHaltRange) {
            auto* hr = static_cast<MockTfRange*>(pHalt->pHaltRange);
            LONG limit = (pHalt->aHaltPos == TF_ANCHOR_END) ? hr->m_end : hr->m_start;
            if (cchReq > 0 && target > limit) target = limit;
            if (cchReq < 0 && target < limit) target = limit;
        }
        LONG delta = target - m_start;
        m_start = target;
        if (m_start > m_end) m_end = m_start; // Real TSF ShiftStart drags end forward
        if (pcch) *pcch = delta;
        return S_OK;
    }

    STDMETHODIMP ShiftEnd(TfEditCookie, LONG cchReq, LONG* pcch, const TF_HALTCOND* pHalt) override {
        LONG target = m_end + cchReq;
        if (pHalt && pHalt->pHaltRange) {
            auto* hr = static_cast<MockTfRange*>(pHalt->pHaltRange);
            LONG limit = (pHalt->aHaltPos == TF_ANCHOR_END) ? hr->m_end : hr->m_start;
            if (cchReq > 0 && target > limit) target = limit;
            if (cchReq < 0 && target < limit) target = limit;
        }
        LONG delta = target - m_end;
        m_end = target;
        if (m_end < m_start) m_start = m_end;
        if (pcch) *pcch = delta;
        return S_OK;
    }

    STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEmpty(TfEditCookie, BOOL* pfEmpty) override {
        if (pfEmpty) *pfEmpty = (m_start == m_end);
        return S_OK;
    }
    STDMETHODIMP Collapse(TfEditCookie, TfAnchor aPos) override {
        if (aPos == TF_ANCHOR_START) m_end = m_start;
        else m_start = m_end;
        return S_OK;
    }
    STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
    STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(ITfRange** ppClone) override {
        if (!ppClone) return E_INVALIDARG;
        *ppClone = new MockTfRange(m_start, m_end);
        return S_OK;
    }
    STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    LONG m_start;
    LONG m_end;
};

class MockTfProperty final : public ITfProperty {
public:
    std::vector<RecordedAttrSpan> recorded;

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfReadOnlyProperty) || IsEqualIID(riid, IID_ITfProperty)) {
            *ppv = static_cast<ITfProperty*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    LONG refCount() const { return m_ref; }

    STDMETHODIMP GetType(GUID*) override { return E_NOTIMPL; }
    STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges**, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP GetValue(TfEditCookie, ITfRange*, VARIANT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
    STDMETHODIMP FindRange(TfEditCookie, ITfRange*, ITfRange**, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP SetValueStore(TfEditCookie, ITfRange*, ITfPropertyStore*) override { return E_NOTIMPL; }
    STDMETHODIMP SetValue(TfEditCookie, ITfRange* pRange, const VARIANT* pvarValue) override {
        if (pRange && pvarValue && pvarValue->vt == VT_I4) {
            auto* r = static_cast<MockTfRange*>(pRange);
            recorded.push_back({r->start(), r->end(), pvarValue->lVal});
        }
        return S_OK;
    }
    STDMETHODIMP Clear(TfEditCookie, ITfRange*) override { return S_OK; }

private:
    volatile LONG m_ref = 1;
};

class MockTfContext final : public ITfContext {
public:
    explicit MockTfContext(MockTfProperty* prop) : m_prop(prop) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContext)) {
            *ppv = static_cast<ITfContext*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    LONG refCount() const { return m_ref; }

    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession*, DWORD, HRESULT*) override { return E_NOTIMPL; }
    STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override { return E_NOTIMPL; }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
    STDMETHODIMP GetProperty(REFGUID guidProp, ITfProperty** ppProp) override {
        if (!ppProp) return E_INVALIDARG;
        if (IsEqualGUID(guidProp, GUID_PROP_ATTRIBUTE) && m_prop) {
            *ppProp = m_prop;
            m_prop->AddRef();
            return S_OK;
        }
        *ppProp = nullptr;
        return E_FAIL;
    }
    STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    MockTfProperty* m_prop;
};

struct EditableDocBackend {
    bool failSetText = false;
    bool failSetSelection = false;
    bool rejectStartCompositionNullOk = false;
    bool blockSyncAndQueueAsync = false;
    bool rejectAllEditSessionsReadOnly = false;
    bool provideActiveView = false;
    bool returnNoLayout = false;
    HWND viewHwnd = nullptr;
    RECT layoutRect = {0, 0, 0, 0};
    LONG lastTextExtStart = -1;
    LONG lastTextExtEnd = -1;
    int getTextExtCount = 0;

    std::wstring currentComposingText;
    std::vector<std::wstring> committedHistory;
    int endCompositionCount = 0;
    int setSelectionCount = 0;
    int setTextCount = 0;
    int readOnlyEditSessionCount = 0;
    std::vector<ITfEditSession*> queuedAsyncSessions;

    ~EditableDocBackend() {
        for (auto* es : queuedAsyncSessions) {
            if (es) es->Release();
        }
        queuedAsyncSessions.clear();
    }

    HRESULT drainOldestAsyncSession(TfEditCookie ec = 1) {
        if (queuedAsyncSessions.empty()) {
            return E_FAIL;
        }
        ITfEditSession* es = queuedAsyncSessions.front();
        queuedAsyncSessions.erase(queuedAsyncSessions.begin());
        HRESULT hr = es->DoEditSession(ec);
        es->Release();
        return hr;
    }
};

class MockEditableRange final : public ITfRange {
public:
    MockEditableRange(EditableDocBackend* backend, LONG start, LONG end, bool isCompositionRange)
        : m_backend(backend), m_start(start), m_end(end), m_isCompositionRange(isCompositionRange) {}

    LONG rangeStart() const { return m_start; }
    LONG rangeEnd() const { return m_end; }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfRange)) {
            *ppv = static_cast<ITfRange*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }

    STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG* pcch) override {
        if (pcch) *pcch = 0;
        return S_OK;
    }
    STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR* pchText, LONG cch) override {
        if (m_backend) {
            ++m_backend->setTextCount;
        }
        if (m_backend && m_backend->failSetText) {
            return E_FAIL;
        }
        std::wstring text = (pchText && cch > 0)
            ? std::wstring(pchText, static_cast<size_t>(cch))
            : (pchText && cch < 0 ? std::wstring(pchText) : std::wstring());
        if (m_backend && m_isCompositionRange) {
            m_backend->currentComposingText = text;
        }
        m_end = m_start + static_cast<LONG>(text.size());
        return S_OK;
    }
    STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
    STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStart(TfEditCookie, LONG cchReq, LONG* pcch, const TF_HALTCOND* pHalt) override {
        LONG target = m_start + cchReq;
        if (pHalt && pHalt->pHaltRange) {
            auto* hr = static_cast<MockEditableRange*>(pHalt->pHaltRange);
            LONG limit = (pHalt->aHaltPos == TF_ANCHOR_END) ? hr->m_end : hr->m_start;
            if (cchReq > 0 && target > limit) target = limit;
            if (cchReq < 0 && target < limit) target = limit;
        }
        LONG delta = target - m_start;
        m_start = target;
        if (m_start > m_end) m_end = m_start;
        if (pcch) *pcch = delta;
        return S_OK;
    }
    STDMETHODIMP ShiftEnd(TfEditCookie, LONG cchReq, LONG* pcch, const TF_HALTCOND* pHalt) override {
        LONG target = m_end + cchReq;
        if (pHalt && pHalt->pHaltRange) {
            auto* hr = static_cast<MockEditableRange*>(pHalt->pHaltRange);
            LONG limit = (pHalt->aHaltPos == TF_ANCHOR_END) ? hr->m_end : hr->m_start;
            if (cchReq > 0 && target > limit) target = limit;
            if (cchReq < 0 && target < limit) target = limit;
        }
        LONG delta = target - m_end;
        m_end = target;
        if (m_end < m_start) m_start = m_end;
        if (pcch) *pcch = delta;
        return S_OK;
    }
    STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEmpty(TfEditCookie, BOOL* pfEmpty) override {
        if (pfEmpty) *pfEmpty = (m_start == m_end);
        return S_OK;
    }
    STDMETHODIMP Collapse(TfEditCookie, TfAnchor aPos) override {
        if (aPos == TF_ANCHOR_START) m_end = m_start;
        else m_start = m_end;
        return S_OK;
    }
    STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
    STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(ITfRange** ppClone) override {
        if (!ppClone) return E_INVALIDARG;
        *ppClone = new MockEditableRange(m_backend, m_start, m_end, false);
        return S_OK;
    }
    STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    EditableDocBackend* m_backend;
    LONG m_start;
    LONG m_end;
    bool m_isCompositionRange;
};

class MockTfComposition final : public ITfComposition {
public:
    explicit MockTfComposition(EditableDocBackend* backend)
        : m_backend(backend), m_range(new MockEditableRange(backend, 0, 0, true)) {}

    ~MockTfComposition() {
        if (m_range) m_range->Release();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfComposition)) {
            *ppv = static_cast<ITfComposition*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }

    STDMETHODIMP GetRange(ITfRange** ppRange) override {
        if (!ppRange) return E_INVALIDARG;
        *ppRange = m_range;
        m_range->AddRef();
        return S_OK;
    }
    STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return S_OK; }
    STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return S_OK; }
    STDMETHODIMP EndComposition(TfEditCookie) override {
        if (m_backend) {
            if (!m_backend->currentComposingText.empty()) {
                m_backend->committedHistory.push_back(m_backend->currentComposingText);
                m_backend->currentComposingText.clear();
            }
            ++m_backend->endCompositionCount;
        }
        return S_OK;
    }

private:
    volatile LONG m_ref = 1;
    EditableDocBackend* m_backend;
    MockEditableRange* m_range;
};

class MockContextView final : public ITfContextView {
public:
    explicit MockContextView(EditableDocBackend* backend) : m_backend(backend) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContextView)) {
            *ppv = static_cast<ITfContextView*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }

    STDMETHODIMP GetRangeFromPoint(TfEditCookie, const POINT*, DWORD, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetTextExt(TfEditCookie, ITfRange* pRange, RECT* prc, BOOL* pfClipped) override {
        if (!prc || !pfClipped) return E_INVALIDARG;
        *pfClipped = FALSE;
        if (!m_backend) return E_FAIL;
        ++m_backend->getTextExtCount;
        if (pRange) {
            auto* r = static_cast<MockEditableRange*>(pRange);
            m_backend->lastTextExtStart = r->rangeStart();
            m_backend->lastTextExtEnd = r->rangeEnd();
        }
        if (m_backend->returnNoLayout) {
            *prc = RECT{0, 0, 0, 0};
            return TS_E_NOLAYOUT;
        }
        *prc = m_backend->layoutRect;
        return S_OK;
    }
    STDMETHODIMP GetScreenExt(RECT* prc) override {
        if (!prc) return E_INVALIDARG;
        *prc = RECT{0, 0, 1280, 800};
        return S_OK;
    }
    STDMETHODIMP GetWnd(HWND* phwnd) override {
        if (!phwnd) return E_INVALIDARG;
        *phwnd = m_backend ? m_backend->viewHwnd : nullptr;
        return S_OK;
    }

private:
    volatile LONG m_ref = 1;
    EditableDocBackend* m_backend;
};

class MockTfInputScope final : public ITfInputScope {
public:
    explicit MockTfInputScope(InputScope scope) : m_scope(scope) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_ITfInputScope)) {
            *ppv = static_cast<ITfInputScope*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }
    STDMETHODIMP GetInputScopes(InputScope** pprgInputScopes, UINT* pcCount) override {
        if (!pprgInputScopes || !pcCount) return E_INVALIDARG;
        auto* arr = static_cast<InputScope*>(CoTaskMemAlloc(sizeof(InputScope)));
        if (!arr) return E_OUTOFMEMORY;
        arr[0] = m_scope;
        *pprgInputScopes = arr;
        *pcCount = 1;
        return S_OK;
    }
    STDMETHODIMP GetPhrase(BSTR**, UINT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetRegularExpression(BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP GetSRGS(BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP GetXML(BSTR*) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    InputScope m_scope;
};

class MockInputScopeProperty final : public ITfProperty {
public:
    InputScope scope = IS_DEFAULT;
    bool failGetValue = false;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfProperty) ||
            IsEqualIID(riid, IID_ITfReadOnlyProperty)) {
            *ppv = static_cast<ITfProperty*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    STDMETHODIMP GetType(GUID* pguid) override {
        if (pguid) *pguid = kGUID_PROP_INPUTSCOPE;
        return S_OK;
    }
    STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges**, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP GetValue(TfEditCookie, ITfRange*, VARIANT* pvarValue) override {
        if (!pvarValue) return E_INVALIDARG;
        VariantInit(pvarValue);
        if (failGetValue) return E_FAIL;
        pvarValue->vt = VT_UNKNOWN;
        pvarValue->punkVal = new MockTfInputScope(scope);
        return S_OK;
    }
    STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
    STDMETHODIMP FindRange(TfEditCookie, ITfRange*, ITfRange**, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP SetValueStore(TfEditCookie, ITfRange*, ITfPropertyStore*) override { return E_NOTIMPL; }
    STDMETHODIMP SetValue(TfEditCookie, ITfRange*, const VARIANT*) override { return E_NOTIMPL; }
    STDMETHODIMP Clear(TfEditCookie, ITfRange*) override { return S_OK; }

private:
    volatile LONG m_ref = 1;
};

class MockIntCompartment final : public ITfCompartment {
public:
    LONG value = 0;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfCompartment)) {
            *ppv = static_cast<ITfCompartment*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    STDMETHODIMP SetValue(TfClientId, const VARIANT* pvarValue) override {
        if (pvarValue && pvarValue->vt == VT_I4) value = pvarValue->lVal;
        return S_OK;
    }
    STDMETHODIMP GetValue(VARIANT* pvarValue) override {
        if (!pvarValue) return E_INVALIDARG;
        VariantInit(pvarValue);
        pvarValue->vt = VT_I4;
        pvarValue->lVal = value;
        return S_OK;
    }

private:
    volatile LONG m_ref = 1;
};

class MockEditableTfContext final
    : public ITfContext
    , public ITfContextComposition
    , public ITfInsertAtSelection
    , public ITfSource
    , public ITfCompartmentMgr {
public:
    EditableDocBackend backend;
    MockTfProperty prop;
    MockInputScopeProperty inputScopeProp;
    MockIntCompartment disabledComp;
    bool exposeInputScope = false;
    bool exposeInputScopeOnlyViaGetProperty = false;
    bool failAsyncReadNonFatal = false;
    bool readOnlyDynamic = false;
    bool emptySelection = false;
    ITfTextLayoutSink* layoutSink = nullptr;
    ITfTextEditSink* textEditSink = nullptr;
    ITfComposition* lastStartedComposition = nullptr;

    ~MockEditableTfContext() {
        if (lastStartedComposition) {
            lastStartedComposition->Release();
            lastStartedComposition = nullptr;
        }
        if (layoutSink) {
            layoutSink->Release();
            layoutSink = nullptr;
        }
        if (textEditSink) {
            textEditSink->Release();
            textEditSink = nullptr;
        }
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContext)) {
            *ppv = static_cast<ITfContext*>(this);
        } else if (IsEqualIID(riid, IID_ITfContextComposition)) {
            *ppv = static_cast<ITfContextComposition*>(this);
        } else if (IsEqualIID(riid, IID_ITfInsertAtSelection)) {
            *ppv = static_cast<ITfInsertAtSelection*>(this);
        } else if (IsEqualIID(riid, IID_ITfSource)) {
            *ppv = static_cast<ITfSource*>(this);
        } else if (IsEqualIID(riid, IID_ITfCompartmentMgr)) {
            *ppv = static_cast<ITfCompartmentMgr*>(this);
        } else {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    LONG refCount() const { return m_ref; }

    // ITfContext
    TfClientId activeWriteClientId = TF_CLIENTID_NULL;
    STDMETHODIMP RequestEditSession(TfClientId tid, ITfEditSession* pes, DWORD dwFlags, HRESULT* phrSession) override {
        if (!pes || !phrSession) return E_INVALIDARG;
        if ((dwFlags & TF_ES_READWRITE) == TF_ES_READ) {
            ++backend.readOnlyEditSessionCount;
        }
        if (backend.rejectAllEditSessionsReadOnly) {
            *phrSession = TF_E_READONLY;
            return S_OK;
        }
        if ((dwFlags & TF_ES_SYNC) != 0 && backend.blockSyncAndQueueAsync) {
            *phrSession = TF_E_SYNCHRONOUS;
            return S_OK;
        }
        if ((dwFlags & TF_ES_SYNC) == 0 && failAsyncReadNonFatal && (dwFlags & TF_ES_READWRITE) == TF_ES_READ) {
            *phrSession = E_FAIL;
            return E_FAIL;
        }
        if ((dwFlags & TF_ES_SYNC) == 0 && backend.blockSyncAndQueueAsync) {
            pes->AddRef();
            backend.queuedAsyncSessions.push_back(pes);
            *phrSession = TF_S_ASYNC;
            return S_OK;
        }
        const TfClientId prevWriter = activeWriteClientId;
        if ((dwFlags & TF_ES_READWRITE) == TF_ES_READWRITE) {
            activeWriteClientId = tid;
        }
        *phrSession = pes->DoEditSession(1);
        activeWriteClientId = prevWriter;
        return S_OK;
    }
    STDMETHODIMP InWriteSession(TfClientId tid, BOOL* pfWriteSession) override {
        if (!pfWriteSession) return E_INVALIDARG;
        *pfWriteSession = (activeWriteClientId != TF_CLIENTID_NULL && activeWriteClientId == tid) ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG ulCount, TF_SELECTION* pSelection, ULONG* pcFetched) override {
        if (!pSelection || !pcFetched || ulCount == 0) return E_INVALIDARG;
        if (emptySelection) {
            *pcFetched = 0;
            return S_OK;
        }
        pSelection[0].range = new MockEditableRange(&backend, 0, 0, false);
        pSelection[0].style.ase = TF_AE_NONE;
        pSelection[0].style.fInterimChar = FALSE;
        *pcFetched = 1;
        return S_OK;
    }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override {
        ++backend.setSelectionCount;
        return backend.failSetSelection ? E_FAIL : S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView** ppView) override {
        if (!ppView) return E_INVALIDARG;
        *ppView = nullptr;
        if (!backend.provideActiveView) {
            return E_NOTIMPL;
        }
        *ppView = new MockContextView(&backend);
        return S_OK;
    }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS* pdcs) override {
        if (!pdcs) return E_INVALIDARG;
        ZeroMemory(pdcs, sizeof(*pdcs));
        if (readOnlyDynamic) {
            pdcs->dwDynamicFlags |= TF_SD_READONLY;
        }
        return S_OK;
    }
    STDMETHODIMP GetProperty(REFGUID guidProp, ITfProperty** ppProp) override {
        if (!ppProp) return E_INVALIDARG;
        if (IsEqualGUID(guidProp, GUID_PROP_ATTRIBUTE)) {
            *ppProp = &prop;
            prop.AddRef();
            return S_OK;
        }
        if ((exposeInputScope || exposeInputScopeOnlyViaGetProperty) && IsEqualGUID(guidProp, kGUID_PROP_INPUTSCOPE)) {
            *ppProp = &inputScopeProp;
            inputScopeProp.AddRef();
            return S_OK;
        }
        *ppProp = nullptr;
        return E_FAIL;
    }

    // ITfCompartmentMgr
    STDMETHODIMP GetCompartment(REFGUID rguid, ITfCompartment** ppcomp) override {
        if (!ppcomp) return E_INVALIDARG;
        if (IsEqualGUID(rguid, GUID_COMPARTMENT_KEYBOARD_DISABLED)) {
            *ppcomp = &disabledComp;
            disabledComp.AddRef();
            return S_OK;
        }
        *ppcomp = nullptr;
        return E_FAIL;
    }
    STDMETHODIMP ClearCompartment(TfClientId, REFGUID) override { return S_OK; }
    STDMETHODIMP EnumCompartments(IEnumGUID**) override { return E_NOTIMPL; }
    STDMETHODIMP GetAppProperty(REFGUID guidProp, ITfReadOnlyProperty** ppProp) override {
        if (!ppProp) return E_INVALIDARG;
        if (exposeInputScope && IsEqualGUID(guidProp, kGUID_PROP_INPUTSCOPE)) {
            *ppProp = &inputScopeProp;
            inputScopeProp.AddRef();
            return S_OK;
        }
        *ppProp = nullptr;
        return E_FAIL;
    }
    STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }

    // ITfContextComposition
    STDMETHODIMP StartComposition(TfEditCookie, ITfRange*, ITfCompositionSink*, ITfComposition** ppComposition) override {
        if (!ppComposition) return E_INVALIDARG;
        if (backend.rejectStartCompositionNullOk) {
            *ppComposition = nullptr;
            return S_OK;
        }
        auto* comp = new MockTfComposition(&backend);
        if (lastStartedComposition) {
            lastStartedComposition->Release();
        }
        lastStartedComposition = comp;
        lastStartedComposition->AddRef();
        *ppComposition = comp;
        return S_OK;
    }
    STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override { return E_NOTIMPL; }

    // ITfInsertAtSelection
    STDMETHODIMP InsertTextAtSelection(TfEditCookie, DWORD dwFlags, const WCHAR* pchText, LONG cch, ITfRange** ppRange) override {
        if ((dwFlags & TF_IAS_QUERYONLY) != 0) {
            if (!ppRange) return E_INVALIDARG;
            *ppRange = new MockEditableRange(&backend, 0, 0, false);
            return S_OK;
        }
        if (backend.failSetText) {
            if (ppRange) *ppRange = nullptr;
            return E_FAIL;
        }
        std::wstring inserted = (pchText && cch > 0) ? std::wstring(pchText, static_cast<size_t>(cch)) : std::wstring();
        backend.committedHistory.push_back(inserted);
        if (ppRange) {
            *ppRange = new MockEditableRange(&backend, 0, static_cast<LONG>(inserted.size()), false);
        }
        return S_OK;
    }
    STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject*, ITfRange**) override { return E_NOTIMPL; }

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) override {
        if (!punk || !pdwCookie) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_ITfTextLayoutSink)) {
            if (layoutSink) {
                layoutSink->Release();
                layoutSink = nullptr;
            }
            HRESULT hr = punk->QueryInterface(IID_ITfTextLayoutSink, reinterpret_cast<void**>(&layoutSink));
            if (SUCCEEDED(hr)) {
                *pdwCookie = 88;
            }
            return hr;
        }
        if (IsEqualIID(riid, IID_ITfTextEditSink)) {
            if (textEditSink) {
                textEditSink->Release();
                textEditSink = nullptr;
            }
            HRESULT hr = punk->QueryInterface(IID_ITfTextEditSink, reinterpret_cast<void**>(&textEditSink));
            if (SUCCEEDED(hr)) {
                *pdwCookie = 89;
            }
            return hr;
        }
        return CONNECT_E_CANNOTCONNECT;
    }
    STDMETHODIMP UnadviseSink(DWORD dwCookie) override {
        if (dwCookie == 88 && layoutSink) {
            layoutSink->Release();
            layoutSink = nullptr;
            return S_OK;
        }
        if (dwCookie == 89 && textEditSink) {
            textEditSink->Release();
            textEditSink = nullptr;
            return S_OK;
        }
        return CONNECT_E_NOCONNECTION;
    }

private:
    volatile LONG m_ref = 1;
};

struct RecordedMenuItem {
    UINT id;
    DWORD flags;
    std::wstring text;
};

class MockTfMenu final : public ITfMenu {
public:
    std::vector<RecordedMenuItem> items;

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfMenu)) {
            *ppv = static_cast<ITfMenu*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    LONG refCount() const { return m_ref; }

    STDMETHODIMP AddMenuItem(UINT uId, DWORD dwFlags, HBITMAP, HBITMAP, const WCHAR* pch, ULONG cch, ITfMenu** ppMenu) override {
        if (ppMenu) *ppMenu = nullptr;
        items.push_back({uId, dwFlags, (pch && cch > 0) ? std::wstring(pch, cch) : std::wstring()});
        return S_OK;
    }

private:
    volatile LONG m_ref = 1;
};

class MockThreadMgr final
    : public ITfThreadMgrEx
    , public ITfSource
    , public ITfKeystrokeMgr
    , public ITfLangBarItemMgr
    , public ITfUIElementMgr {
public:
    DWORD activeFlags = 0;
    bool disableLangBarItemMgr = false;
    int threadMgrSinkCount = 0;
    int threadFocusSinkCount = 0;
    int activeProfileSinkCount = 0;
    int keyEventSinkCount = 0;
    ITfThreadFocusSink* threadFocusSink = nullptr;
    std::vector<GUID> preservedKeys;
    std::vector<std::pair<GUID, TF_PRESERVEDKEY>> preservedKeySpecs;
    ITfLangBarItem* activeLangBarItem = nullptr;
    ITfUIElement* activeUIElement = nullptr;
    ITfDocumentMgr* focusedDocMgr = nullptr;
    BOOL initialBeginShow = TRUE;
    int beginUIElementCount = 0;
    int updateUIElementCount = 0;
    int endUIElementCount = 0;

    ~MockThreadMgr() {
        if (threadFocusSink) threadFocusSink->Release();
        if (activeLangBarItem) activeLangBarItem->Release();
        if (activeUIElement) activeUIElement->Release();
    }

    bool hasPreservedKey(REFGUID rguid) const {
        for (const auto& g : preservedKeys) {
            if (IsEqualGUID(g, rguid)) return true;
        }
        return false;
    }

    UINT preservedKeyVk(REFGUID rguid) const {
        for (const auto& kv : preservedKeySpecs) {
            if (IsEqualGUID(kv.first, rguid)) return kv.second.uVKey;
        }
        return 0;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfThreadMgr) || IsEqualIID(riid, IID_ITfThreadMgrEx)) {
            *ppv = static_cast<ITfThreadMgrEx*>(this);
        } else if (IsEqualIID(riid, IID_ITfSource)) {
            *ppv = static_cast<ITfSource*>(this);
        } else if (IsEqualIID(riid, IID_ITfKeystrokeMgr)) {
            *ppv = static_cast<ITfKeystrokeMgr*>(this);
        } else if (!disableLangBarItemMgr && IsEqualIID(riid, IID_ITfLangBarItemMgr)) {
            *ppv = static_cast<ITfLangBarItemMgr*>(this);
        } else if (IsEqualIID(riid, IID_ITfUIElementMgr)) {
            *ppv = static_cast<ITfUIElementMgr*>(this);
        } else {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    LONG refCount() const { return m_ref; }

    // ITfThreadMgr
    STDMETHODIMP Activate(TfClientId* ptid) override { if (ptid) *ptid = 1; return S_OK; }
    STDMETHODIMP Deactivate() override { return S_OK; }
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
    STDMETHODIMP GetFocus(ITfDocumentMgr** ppdimFocus) override {
        if (!ppdimFocus) return E_INVALIDARG;
        *ppdimFocus = focusedDocMgr;
        if (focusedDocMgr) focusedDocMgr->AddRef();
        return S_OK;
    }
    STDMETHODIMP SetFocus(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP IsThreadFocus(BOOL* pf) override { if (pf) *pf = TRUE; return S_OK; }
    STDMETHODIMP GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOTIMPL; }

    // ITfThreadMgrEx
    STDMETHODIMP ActivateEx(TfClientId* ptid, DWORD dwFlags) override {
        if (ptid) *ptid = 1;
        activeFlags = dwFlags;
        return S_OK;
    }
    STDMETHODIMP GetActiveFlags(DWORD* lpdwFlags) override {
        if (!lpdwFlags) return E_INVALIDARG;
        *lpdwFlags = activeFlags;
        return S_OK;
    }

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) override {
        if (!punk || !pdwCookie) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
            ++threadMgrSinkCount;
            *pdwCookie = 42;
            return S_OK;
        }
        if (IsEqualIID(riid, IID_ITfActiveLanguageProfileNotifySink)) {
            ++activeProfileSinkCount;
            *pdwCookie = 43;
            return S_OK;
        }
        if (IsEqualIID(riid, IID_ITfThreadFocusSink)) {
            if (threadFocusSink != nullptr) {
                return CONNECT_E_ADVISELIMIT;
            }
            ITfThreadFocusSink* sink = nullptr;
            HRESULT qiHr = punk->QueryInterface(IID_ITfThreadFocusSink, reinterpret_cast<void**>(&sink));
            if (FAILED(qiHr) || !sink) {
                return FAILED(qiHr) ? qiHr : E_NOINTERFACE;
            }
            threadFocusSink = sink;
            ++threadFocusSinkCount;
            *pdwCookie = 44;
            return S_OK;
        }
        return CONNECT_E_CANNOTCONNECT;
    }
    STDMETHODIMP UnadviseSink(DWORD dwCookie) override {
        if (dwCookie == 42 && threadMgrSinkCount > 0) {
            --threadMgrSinkCount;
            return S_OK;
        }
        if (dwCookie == 43 && activeProfileSinkCount > 0) {
            --activeProfileSinkCount;
            return S_OK;
        }
        if (dwCookie == 44 && threadFocusSinkCount > 0) {
            --threadFocusSinkCount;
            if (threadFocusSink) {
                threadFocusSink->Release();
                threadFocusSink = nullptr;
            }
            return S_OK;
        }
        return CONNECT_E_NOCONNECTION;
    }

    // ITfKeystrokeMgr
    STDMETHODIMP AdviseKeyEventSink(TfClientId, ITfKeyEventSink*, BOOL) override {
        ++keyEventSinkCount;
        return S_OK;
    }
    STDMETHODIMP UnadviseKeyEventSink(TfClientId) override {
        if (keyEventSinkCount > 0) --keyEventSinkCount;
        return S_OK;
    }
    STDMETHODIMP GetForeground(CLSID*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetPreservedKey(ITfContext*, const TF_PRESERVEDKEY*, GUID*) override { return E_NOTIMPL; }
    STDMETHODIMP IsPreservedKey(REFGUID rguid, const TF_PRESERVEDKEY*, BOOL* pfRegistered) override {
        if (pfRegistered) *pfRegistered = hasPreservedKey(rguid) ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP PreserveKey(TfClientId, REFGUID rguid, const TF_PRESERVEDKEY* pprekey, const WCHAR*, ULONG) override {
        preservedKeys.push_back(rguid);
        TF_PRESERVEDKEY spec = pprekey ? *pprekey : TF_PRESERVEDKEY{0, 0};
        preservedKeySpecs.push_back(std::make_pair(rguid, spec));
        return S_OK;
    }
    STDMETHODIMP UnpreserveKey(REFGUID rguid, const TF_PRESERVEDKEY* pprekey) override {
        preservedKeys.erase(
            std::remove_if(preservedKeys.begin(), preservedKeys.end(), [&](const GUID& g) {
                return IsEqualGUID(g, rguid) != FALSE;
            }),
            preservedKeys.end());
        preservedKeySpecs.erase(
            std::remove_if(preservedKeySpecs.begin(), preservedKeySpecs.end(), [&](const std::pair<GUID, TF_PRESERVEDKEY>& kv) {
                if (!IsEqualGUID(kv.first, rguid)) return false;
                if (pprekey && (kv.second.uVKey != pprekey->uVKey || kv.second.uModifiers != pprekey->uModifiers)) return false;
                return true;
            }),
            preservedKeySpecs.end());
        return S_OK;
    }
    STDMETHODIMP SetPreservedKeyDescription(REFGUID, const WCHAR*, ULONG) override { return S_OK; }
    STDMETHODIMP GetPreservedKeyDescription(REFGUID, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP SimulatePreservedKey(ITfContext*, REFGUID, BOOL*) override { return E_NOTIMPL; }

    // ITfLangBarItemMgr
    STDMETHODIMP EnumItems(IEnumTfLangBarItems**) override { return E_NOTIMPL; }
    STDMETHODIMP GetItem(REFGUID, ITfLangBarItem**) override { return E_NOTIMPL; }
    STDMETHODIMP AddItem(ITfLangBarItem* punk) override {
        if (activeLangBarItem) activeLangBarItem->Release();
        activeLangBarItem = punk;
        if (activeLangBarItem) activeLangBarItem->AddRef();
        return S_OK;
    }
    STDMETHODIMP RemoveItem(ITfLangBarItem* punk) override {
        if (activeLangBarItem == punk && activeLangBarItem) {
            activeLangBarItem->Release();
            activeLangBarItem = nullptr;
        }
        return S_OK;
    }
    STDMETHODIMP AdviseItemSink(ITfLangBarItemSink*, DWORD*, REFGUID) override { return E_NOTIMPL; }
    STDMETHODIMP UnadviseItemSink(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP GetItemFloatingRect(DWORD, REFGUID, RECT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetItemsStatus(ULONG, const GUID*, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetItemNum(ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP GetItems(ULONG, ITfLangBarItem**, TF_LANGBARITEMINFO*, DWORD*, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP AdviseItemsSink(ULONG, ITfLangBarItemSink**, const GUID*, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP UnadviseItemsSink(ULONG, DWORD*) override { return E_NOTIMPL; }

    // ITfUIElementMgr
    STDMETHODIMP BeginUIElement(ITfUIElement* pElement, BOOL* pbShow, DWORD* pdwUIElementId) override {
        if (!pElement || !pbShow || !pdwUIElementId) return E_INVALIDARG;
        if (activeUIElement) activeUIElement->Release();
        activeUIElement = pElement;
        activeUIElement->AddRef();
        *pbShow = initialBeginShow;
        *pdwUIElementId = 77;
        ++beginUIElementCount;
        return S_OK;
    }
    STDMETHODIMP UpdateUIElement(DWORD) override {
        ++updateUIElementCount;
        return S_OK;
    }
    STDMETHODIMP EndUIElement(DWORD) override {
        ++endUIElementCount;
        if (activeUIElement) {
            activeUIElement->Release();
            activeUIElement = nullptr;
        }
        return S_OK;
    }
    STDMETHODIMP GetUIElement(DWORD, ITfUIElement** ppElement) override {
        if (!ppElement) return E_INVALIDARG;
        *ppElement = activeUIElement;
        if (activeUIElement) activeUIElement->AddRef();
        return activeUIElement ? S_OK : E_FAIL;
    }
    STDMETHODIMP EnumUIElements(IEnumTfUIElements**) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
};

class MockSingleContextDocMgr final : public ITfDocumentMgr {
public:
    explicit MockSingleContextDocMgr(ITfContext* ctx) : m_ctx(ctx) {
        if (m_ctx) m_ctx->AddRef();
    }
    ~MockSingleContextDocMgr() {
        if (m_ctx) m_ctx->Release();
    }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDocumentMgr)) {
            *ppv = static_cast<ITfDocumentMgr*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
    STDMETHODIMP CreateContext(TfClientId, DWORD, IUnknown*, ITfContext**, TfEditCookie*) override { return E_NOTIMPL; }
    STDMETHODIMP Push(ITfContext*) override { return E_NOTIMPL; }
    STDMETHODIMP Pop(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP GetTop(ITfContext** ppic) override {
        if (!ppic) return E_INVALIDARG;
        *ppic = m_ctx;
        if (m_ctx) m_ctx->AddRef();
        return S_OK;
    }
    STDMETHODIMP GetBase(ITfContext** ppic) override { return GetTop(ppic); }
    STDMETHODIMP EnumContexts(IEnumTfContexts**) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    ITfContext* m_ctx = nullptr;
};

class RealMsctfThreadMgrAdapter final : public ITfThreadMgr, public ITfKeystrokeMgr {
public:
    explicit RealMsctfThreadMgrAdapter(ITfThreadMgr* inner) : m_inner(inner) {
        if (m_inner) m_inner->AddRef();
    }
    ~RealMsctfThreadMgrAdapter() {
        if (m_inner) m_inner->Release();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfThreadMgr)) {
            *ppv = static_cast<ITfThreadMgr*>(this);
            AddRef();
            return S_OK;
        }
        if (IsEqualIID(riid, IID_ITfKeystrokeMgr)) {
            *ppv = static_cast<ITfKeystrokeMgr*>(this);
            AddRef();
            return S_OK;
        }
        return m_inner ? m_inner->QueryInterface(riid, ppv) : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return static_cast<ULONG>(c);
    }

    // ITfThreadMgr -> direct pass-through to live msctf.dll
    STDMETHODIMP Activate(TfClientId* ptid) override { return m_inner->Activate(ptid); }
    STDMETHODIMP Deactivate() override { return m_inner->Deactivate(); }
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr** ppdim) override { return m_inner->CreateDocumentMgr(ppdim); }
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs** ppEnum) override { return m_inner->EnumDocumentMgrs(ppEnum); }
    STDMETHODIMP GetFocus(ITfDocumentMgr** ppdimFocus) override { return m_inner->GetFocus(ppdimFocus); }
    STDMETHODIMP SetFocus(ITfDocumentMgr* pdimFocus) override { return m_inner->SetFocus(pdimFocus); }
    STDMETHODIMP AssociateFocus(HWND hwnd, ITfDocumentMgr* pdimNew, ITfDocumentMgr** ppdimPrev) override {
        return m_inner->AssociateFocus(hwnd, pdimNew, ppdimPrev);
    }
    STDMETHODIMP IsThreadFocus(BOOL* pfThreadFocus) override { return m_inner->IsThreadFocus(pfThreadFocus); }
    STDMETHODIMP GetFunctionProvider(REFCLSID clsid, ITfFunctionProvider** ppFuncProv) override {
        return m_inner->GetFunctionProvider(clsid, ppFuncProv);
    }
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders** ppEnum) override {
        return m_inner->EnumFunctionProviders(ppEnum);
    }
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr** ppCompMgr) override {
        return m_inner->GetGlobalCompartment(ppCompMgr);
    }

    // ITfKeystrokeMgr -> in-process stand-in (live msctf.dll requires HKLM-activated TIP TfClientId)
    STDMETHODIMP AdviseKeyEventSink(TfClientId, ITfKeyEventSink*, BOOL) override { return S_OK; }
    STDMETHODIMP UnadviseKeyEventSink(TfClientId) override { return S_OK; }
    STDMETHODIMP GetForeground(CLSID*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetPreservedKey(ITfContext*, const TF_PRESERVEDKEY*, GUID*) override { return E_NOTIMPL; }
    STDMETHODIMP IsPreservedKey(REFGUID, const TF_PRESERVEDKEY*, BOOL* pf) override { if (pf) *pf = FALSE; return S_OK; }
    STDMETHODIMP PreserveKey(TfClientId, REFGUID, const TF_PRESERVEDKEY*, const WCHAR*, ULONG) override { return S_OK; }
    STDMETHODIMP UnpreserveKey(REFGUID, const TF_PRESERVEDKEY*) override { return S_OK; }
    STDMETHODIMP SetPreservedKeyDescription(REFGUID, const WCHAR*, ULONG) override { return S_OK; }
    STDMETHODIMP GetPreservedKeyDescription(REFGUID, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP SimulatePreservedKey(ITfContext*, REFGUID, BOOL*) override { return E_NOTIMPL; }

private:
    volatile LONG m_ref = 1;
    ITfThreadMgr* m_inner = nullptr;
};

HRESULT ActivateRealThreadMgrHermetic(ITfThreadMgr* tm, TfClientId* outTid) {
    if (!tm || !outTid) {
        return E_INVALIDARG;
    }
    *outTid = TF_CLIENTID_NULL;
    ITfThreadMgr2* tm2 = nullptr;
    if (SUCCEEDED(tm->QueryInterface(IID_ITfThreadMgr2, reinterpret_cast<void**>(&tm2))) && tm2) {
        HRESULT hr = tm2->ActivateEx(outTid, TF_TMAE_NOACTIVATETIP);
        tm2->Release();
        if (SUCCEEDED(hr) && *outTid != TF_CLIENTID_NULL) {
            return hr;
        }
    }
    ITfThreadMgrEx* tmEx = nullptr;
    if (SUCCEEDED(tm->QueryInterface(IID_ITfThreadMgrEx, reinterpret_cast<void**>(&tmEx))) && tmEx) {
        HRESULT hr = tmEx->ActivateEx(outTid, TF_TMAE_NOACTIVATETIP);
        tmEx->Release();
        if (SUCCEEDED(hr) && *outTid != TF_CLIENTID_NULL) {
            return hr;
        }
    }
    return tm->Activate(outTid);
}

bool SaveWicBitmapToPng(IWICImagingFactory* wic, IWICBitmap* bmp, const std::filesystem::path& outPath) {
    if (!wic || !bmp) return false;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;
    std::wstring pathW = outPath.wstring();
    if (SUCCEEDED(wic->CreateStream(&stream)) && stream &&
        SUCCEEDED(stream->InitializeFromFilename(pathW.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame &&
        SUCCEEDED(frame->Initialize(nullptr))) {
        UINT w = 0, h = 0;
        bmp->GetSize(&w, &h);
        WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
        if (SUCCEEDED(frame->SetSize(w, h)) &&
            SUCCEEDED(frame->SetPixelFormat(&pf)) &&
            SUCCEEDED(frame->WriteSource(bmp, nullptr)) &&
            SUCCEEDED(frame->Commit()) &&
            SUCCEEDED(encoder->Commit())) {
            ok = true;
        }
    }
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    return ok;
}

bool RenderD2DCallbackToPng(IWICImagingFactory* wic,
                            ID2D1Factory* d2d,
                            int widthPx,
                            int heightPx,
                            const std::filesystem::path& outPath,
                            const std::function<void(ID2D1RenderTarget*)>& drawFn) {
    if (!wic || !d2d || widthPx <= 0 || heightPx <= 0) return false;
    IWICBitmap* bmp = nullptr;
    if (FAILED(wic->CreateBitmap(static_cast<UINT>(widthPx),
                                 static_cast<UINT>(heightPx),
                                 GUID_WICPixelFormat32bppPBGRA,
                                 WICBitmapCacheOnDemand,
                                 &bmp)) || !bmp) {
        return false;
    }
    ID2D1RenderTarget* rt = nullptr;
    auto propsDefault = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    HRESULT hr = d2d->CreateWicBitmapRenderTarget(bmp, propsDefault, &rt);
    if (FAILED(hr) || !rt) {
        auto propsSw = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        hr = d2d->CreateWicBitmapRenderTarget(bmp, propsSw, &rt);
    }
    bool ok = false;
    if (SUCCEEDED(hr) && rt) {
        rt->SetDpi(96.0f, 96.0f);
        drawFn(rt);
        rt->Release();
        ok = SaveWicBitmapToPng(wic, bmp, outPath);
    }
    bmp->Release();
    return ok;
}

bool RenderTrayIconsAuditPng(IWICImagingFactory* wic, const std::filesystem::path& outPath) {
    if (!wic) return false;
    const int kWidth = 820;
    const int kHeight = 200;
    IWICBitmap* bmp = nullptr;
    if (FAILED(wic->CreateBitmap(kWidth, kHeight, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &bmp)) || !bmp) {
        return false;
    }
    WICRect fullRc = {0, 0, kWidth, kHeight};
    IWICBitmapLock* lock = nullptr;
    bool ok = false;
    if (SUCCEEDED(bmp->Lock(&fullRc, WICBitmapLockWrite, &lock)) && lock) {
        UINT stride = 0, bufSize = 0;
        BYTE* ptr = nullptr;
        if (SUCCEEDED(lock->GetStride(&stride)) && SUCCEEDED(lock->GetDataPointer(&bufSize, &ptr)) && ptr) {
            auto fillRect = [&](int x0, int y0, int x1, int y1, BYTE r, BYTE g, BYTE b) {
                for (int y = y0; y < y1 && y < kHeight; ++y) {
                    DWORD* row = reinterpret_cast<DWORD*>(ptr + static_cast<size_t>(y) * stride);
                    DWORD px = (0xFFu << 24) | (static_cast<DWORD>(r) << 16) | (static_cast<DWORD>(g) << 8) | static_cast<DWORD>(b);
                    for (int x = x0; x < x1 && x < kWidth; ++x) {
                        row[x] = px;
                    }
                }
            };
            // Top half: Windows 11 Light taskbar (#F3F3F3); Bottom half: Windows 11 Dark taskbar (#202020)
            fillRect(0, 0, kWidth, 99, 243, 243, 243);
            fillRect(0, 99, kWidth, 101, 180, 180, 185);
            fillRect(0, 101, kWidth, kHeight, 32, 32, 32);

            const std::vector<std::wstring> glyphs = {
                L"\u7CB5", L"\u901F", L"\u5009", L"\u7B46", L"\u6CE8", L"A", L"\u5168", L"\u7B80"
            };
            const int sizes[3] = {16, 24, 32};
            const int groupX[3] = {18, 224, 492};

            HDC screenDc = GetDC(nullptr);
            for (int rowIdx = 0; rowIdx < 2; ++rowIdx) {
                bool lightBar = (rowIdx == 0);
                int centerY = lightBar ? 50 : 150;
                for (int g = 0; g < 3; ++g) {
                    int sz = sizes[g];
                    int step = sz + 8;
                    for (size_t i = 0; i < glyphs.size(); ++i) {
                        HICON icon = KeyKeyLangBarButton::CreateModeGlyphIconForSize(glyphs[i], lightBar, sz);
                        if (!icon) continue;
                        ICONINFO ii = {};
                        if (GetIconInfo(icon, &ii) && ii.hbmColor) {
                            BITMAPINFO bi = {};
                            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                            bi.bmiHeader.biWidth = sz;
                            bi.bmiHeader.biHeight = -sz;
                            bi.bmiHeader.biPlanes = 1;
                            bi.bmiHeader.biBitCount = 32;
                            bi.bmiHeader.biCompression = BI_RGB;
                            std::vector<DWORD> iconPixels(static_cast<size_t>(sz) * sz, 0);
                            if (GetDIBits(screenDc, ii.hbmColor, 0, static_cast<UINT>(sz), iconPixels.data(), &bi, DIB_RGB_COLORS) > 0) {
                                int dstX0 = groupX[g] + static_cast<int>(i) * step;
                                int dstY0 = centerY - (sz / 2);
                                for (int iy = 0; iy < sz; ++iy) {
                                    int dy = dstY0 + iy;
                                    if (dy < 0 || dy >= kHeight) continue;
                                    DWORD* dstRow = reinterpret_cast<DWORD*>(ptr + static_cast<size_t>(dy) * stride);
                                    for (int ix = 0; ix < sz; ++ix) {
                                        int dx = dstX0 + ix;
                                        if (dx < 0 || dx >= kWidth) continue;
                                        DWORD sp = iconPixels[static_cast<size_t>(iy) * sz + ix];
                                        BYTE sa = static_cast<BYTE>((sp >> 24) & 0xFF);
                                        if (sa == 0) continue;
                                        BYTE sr = static_cast<BYTE>((sp >> 16) & 0xFF);
                                        BYTE sg = static_cast<BYTE>((sp >> 8) & 0xFF);
                                        BYTE sb = static_cast<BYTE>(sp & 0xFF);
                                        DWORD dp = dstRow[dx];
                                        BYTE dr = static_cast<BYTE>((dp >> 16) & 0xFF);
                                        BYTE dg = static_cast<BYTE>((dp >> 8) & 0xFF);
                                        BYTE db = static_cast<BYTE>(dp & 0xFF);
                                        BYTE inv = static_cast<BYTE>(255 - sa);
                                        BYTE outR = static_cast<BYTE>((std::min)(255, static_cast<int>(sr) + (static_cast<int>(dr) * inv) / 255));
                                        BYTE outG = static_cast<BYTE>((std::min)(255, static_cast<int>(sg) + (static_cast<int>(dg) * inv) / 255));
                                        BYTE outB = static_cast<BYTE>((std::min)(255, static_cast<int>(sb) + (static_cast<int>(db) * inv) / 255));
                                        dstRow[dx] = (0xFFu << 24) | (static_cast<DWORD>(outR) << 16) | (static_cast<DWORD>(outG) << 8) | static_cast<DWORD>(outB);
                                    }
                                }
                            }
                        }
                        if (ii.hbmColor) DeleteObject(ii.hbmColor);
                        if (ii.hbmMask) DeleteObject(ii.hbmMask);
                        DestroyIcon(icon);
                    }
                }
            }
            if (screenDc) ReleaseDC(nullptr, screenDc);
        }
        lock->Release();
        ok = SaveWicBitmapToPng(wic, bmp, outPath);
    }
    bmp->Release();
    return ok;
}

void DumpNativeTsfUiAuditPngs(const std::filesystem::path& auditDir,
                              const std::wstring& dataDir,
                              const std::filesystem::path& tempUser) {
    std::error_code ec;
    std::filesystem::create_directories(auditDir, ec);

    IWICImagingFactory* wic = nullptr;
    ID2D1Factory* d2d = nullptr;
    HRESULT hrWic = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_IWICImagingFactory, reinterpret_cast<void**>(&wic));
    HRESULT hrD2d = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
    Expect(SUCCEEDED(hrWic) && wic != nullptr && SUCCEEDED(hrD2d) && d2d != nullptr,
           "UI Audit: WIC ImagingFactory and Direct2D factory initialized");
    if (!wic || !d2d) {
        if (wic) wic->Release();
        if (d2d) d2d->Release();
        return;
    }

    auto loadRealCategories = [&](const std::string& locale) -> std::vector<KeyKeySymbolCategory> {
        std::filesystem::path cfgDir = tempUser / ("audit_sym_" + locale);
        std::filesystem::create_directories(cfgDir, ec);
        {
            std::ofstream pl(cfgDir / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict>\n"
               << "  <key>UiLanguage</key><string>" << locale << "</string>\n"
               << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime rt(dataDir, cfgDir.wstring(), locale);
        if (rt.isInitialized()) {
            return rt.symbolCategories();
        }
        return {};
    };

    auto renderCand = [&](const CandidateWindowData& data, UINT dpi, const std::string& filename) {
        CandidateWindow cw;
        int w = 0, h = 0;
        cw.configureForRenderAudit(data, dpi, ScaleByDpi(1200, dpi), w, h);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / filename, [&](ID2D1RenderTarget* rt) {
            cw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), dpi, true);
        });
        Expect(ok, "UI Audit PNG rendered: " + filename);
    };

    // 1. CandidateWindow PNGs (vertical HK + surrogate 𨋢, horizontal Classic, Associated 200% Dark, OneKey en & zh-CN)
    {
        CandidateWindowData d;
        d.candidates = {L"\u9999\u6E2F\u4EBA", L"\u5C4B\u4F01", L"\U000282E2", L"\u5514\u8A72\u6652", L"\u5572", L"\u4FFE", L"\u7D30\u8DEF"};
        d.selectionKeys = {L'1', L'2', L'3', L'4', L'5', L'6', L'7'};
        d.highlightedIndex = 2; // highlight HKSCS surrogate-pair 𨋢
        d.currentPage = 0;
        d.pageCount = 4;
        d.horizontal = false;
        d.fontSizePt = 14;
        d.themeMode = "Light";
        renderCand(d, 144, "cand_vert_150_light_hk.png");
    }
    // 1b. v1.0.35 BlendedMixed annotated CandidateWindow PNGs (Vertical Light/Dark + Horizontal Light)
    {
        CandidateWindowData d;
        d.headerText = L"tlw";
        d.candidates = {L"\u5718", L"\u9285\u947C\u7063", L"\u4F46\u4FC2", L"\u5514\u8A18\u5F97", L"meeting"};
        d.candidateAnnotations = {L"tlw \u00B7 \u5009", L"tlw \u00B7 \u7CB5", L"but \u00B7 \u82F1\u8B6F", L"forget \u00B7 \u82F1\u8B6F", L"EN"};
        d.selectionKeys = {L'1', L'2', L'3', L'4', L'5'};
        d.highlightedIndex = 0;
        d.currentPage = 0;
        d.pageCount = 2;
        d.horizontal = false;
        d.fontSizePt = 14;
        d.themeMode = "Light";
        renderCand(d, 144, "cand_blended_vert_150_light.png");

        d.themeMode = "Dark";
        d.highlightedIndex = 1;
        renderCand(d, 144, "cand_blended_vert_150_dark.png");

        d.themeMode = "Light";
        d.horizontal = true;
        d.highlightedIndex = 0;
        renderCand(d, 144, "cand_blended_horiz_150_light.png");
    }
    {
        CandidateWindowData d;
        d.candidates = {L"\u9999", L"\u6E2F", L"\u7CB5", L"\u8A9E", L"\u5009", L"\u9821", L"\u901F", L"\u6210", L"\u7B46"};
        d.selectionKeys = {L'1', L'2', L'3', L'4', L'5', L'6', L'7', L'8', L'9'};
        d.highlightedIndex = 0;
        d.currentPage = 0;
        d.pageCount = 3;
        d.horizontal = true;
        d.fontSizePt = 14;
        d.themeMode = "Classic";
        renderCand(d, 144, "cand_horiz_150_classic_hk.png");
    }
    {
        CandidateWindowData d;
        d.candidates = {L"\u4EBA", L"\u65E5\u5831", L"\u5927\u5B78", L"\u653F\u5E9C", L"\u7279\u5340", L"\u6A5F\u5834", L"\u91D1\u878D", L"\u7F8E\u98DF", L"\u96FB\u5F71"};
        d.selectionKeys = {L'!', L'@', L'#', L'$', L'%', L'^', L'&', L'*', L'('};
        d.highlightedIndex = 0;
        d.currentPage = 0;
        d.pageCount = 2;
        d.horizontal = true;
        d.fontSizePt = 14;
        d.themeMode = "Dark";
        renderCand(d, 192, "cand_assoc_200_dark_hk.png");
    }
    {
        // One-Key real candidates in English and Simplified Chinese
        for (const auto& pair : std::vector<std::pair<std::string, std::string>>{{"en", "cand_onekey_150_light_en.png"}, {"zh-CN", "cand_onekey_150_light_zhCN.png"}}) {
            std::filesystem::path cfgDir = tempUser / ("audit_ok_" + pair.first);
            std::filesystem::create_directories(cfgDir, ec);
            {
                std::ofstream pl(cfgDir / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict>\n"
                   << "  <key>UiLanguage</key><string>" << pair.first << "</string>\n"
                   << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                   << "  <key>OneKeyTriggerKey</key><string>&#96;</string>\n"
                   << "</dict></plist>\n";
            }
            KeyKeyEngineRuntime rt(dataDir, cfgDir.wstring(), pair.first);
            if (rt.isInitialized()) {
                auto sess = rt.createSession();
                sess->activate();
                KeyKeyStepResult r = sess->handleOVKey('`', 0);
                CandidateWindowData d;
                d.candidates = r.candidates;
                d.selectionKeys = r.selectionKeys;
                d.highlightedIndex = r.highlightedCandidateIndex;
                d.currentPage = r.currentPage;
                d.pageCount = r.pageCount;
                d.horizontal = false;
                d.fontSizePt = 13;
                d.themeMode = "Light";
                renderCand(d, 144, pair.second);
                sess->deactivate();
            }
        }
    }

    // 2. SymbolWindow PNGs (zh-HK p1 Light, zh-HK European Upper/Lower Dark, en p1 Light, en European Classic, 200% snippets)
    auto renderSym = [&](const std::vector<KeyKeySymbolCategory>& cats, size_t selCat, int selSlot,
                         const std::string& theme, UINT dpi, const std::string& uiLang, const std::string& filename) {
        if (cats.empty()) return;
        SymbolWindow sw;
        int w = 0, h = 0;
        sw.configureForRenderAudit(cats, selCat, selSlot, theme, dpi, w, h, uiLang);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / filename, [&](ID2D1RenderTarget* rt) {
            sw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), dpi, true);
        });
        Expect(ok, "UI Audit PNG rendered: " + filename);
    };

    auto hkCats = loadRealCategories("zh-HK");
    auto enCats = loadRealCategories("en");
    size_t hkEuroIdx = 0, hkEmojiIdx = 0;
    for (size_t i = 0; i < hkCats.size(); ++i) {
        if (hkCats[i].name.find(L"\u6B50\u8A9E\u5B57\u6BCD\uFF08\u5927\u5BEB") != std::wstring::npos) hkEuroIdx = i;
        if (hkCats[i].name.find(L"\u984F\u6587\u5B57") != std::wstring::npos) hkEmojiIdx = i;
    }
    size_t enEuroIdx = 0;
    for (size_t i = 0; i < enCats.size(); ++i) {
        if (enCats[i].name.find(L"European Language (Uppercase)") != std::wstring::npos) enEuroIdx = i;
    }
    renderSym(hkCats, 0, 0, "Light", 144, "zh-HK", "symbol_150_light_hk_p1.png");
    renderSym(hkCats, hkEuroIdx, 0, "Dark", 144, "zh-HK", "symbol_150_dark_hk_euro.png");
    renderSym(enCats, 0, 0, "Light", 144, "en", "symbol_150_light_en_p1.png");
    renderSym(enCats, enEuroIdx, 0, "Classic", 144, "en", "symbol_150_classic_en_euro.png");
    renderSym(hkCats, hkEmojiIdx, 1, "Light", 192, "zh-HK", "symbol_200_light_hk_snippets.png");

    // 3. NotifyWindow PNGs (mode toast, reverse lookup, 428-DIP clamped extra-long custom title)
    auto renderNotify = [&](const std::wstring& title, const std::wstring& msg, const std::string& theme, UINT dpi, const std::string& filename) {
        NotifyWindow nw;
        int w = 0, h = 0;
        nw.configureForRenderAudit(title, msg, theme, dpi, w, h);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / filename, [&](ID2D1RenderTarget* rt) {
            nw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), dpi, true);
        });
        Expect(ok, "UI Audit PNG rendered: " + filename);
    };
    renderNotify(L"", L"\u667A\u6167\u7CB5\u8A9E (\u4E2D\u6587)", "Light", 144, "notify_150_light_mode.png");
    renderNotify(L"KeyKey", L"\u8036\u9B6F\u53CD\u67E5 \u9999\u6E2F: h\u0113ung (heung1) \u00B7 g\u00F3ng (gong2)", "Classic", 144, "notify_150_classic_revlookup.png");
    renderNotify(
        L"Custom Ultra-Long Hong Kong Cantonese Classic KeyKey Dictionary Table Input Method Mode v2.1.0",
        L"Added phrase: \u9999\u6E2F\u4EBA\u5C4B\u4F01",
        "Dark",
        144,
        "notify_150_dark_longtitle.png");

    // 4. LangBarButton tray badge strip across 16px (100%), 24px (150%), 32px (200%) on Light & Dark taskbars
    Expect(RenderTrayIconsAuditPng(wic, auditDir / "tray_icons_100_150_200.png"),
           "UI Audit PNG rendered: tray_icons_100_150_200.png");

    // 5. FloatingBarWindow PNGs (Full Light/Dark/Classic/zh-CN long-label ellipsis + Mini 100%/200%)
    auto renderFloatingBar = [&](const FloatingBarState& st,
                                 UINT dpi,
                                 FloatingBarPart hoverPart,
                                 const std::string& filename) {
        FloatingBarWindow fb;
        int w = 0, h = 0;
        fb.configureForRenderAudit(st, dpi, w, h, hoverPart);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / filename, [&](ID2D1RenderTarget* rt) {
            fb.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), dpi, true);
        });
        Expect(ok, "UI Audit PNG rendered: " + filename);
    };
    {
        FloatingBarState st;
        st.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
        st.badgeGlyph = L"\u7CB5";
        st.themeMode = "Light";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 144, FloatingBarPart::None, "floating_bar_150_light_hk_full.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"\u901F\u6210\u4E94\u4EE3\uFF08\u9999\u6E2F\uFF09";
        st.badgeGlyph = L"\u901F";
        st.isFullWidth = true;
        st.isSimplified = true;
        st.themeMode = "Dark";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 144, FloatingBarPart::Settings, "floating_bar_150_dark_hk_states.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"Smart Cantonese";
        st.badgeGlyph = L"EN";
        st.isAlphanumeric = true;
        st.themeMode = "Classic";
        st.uiLanguage = "en";
        renderFloatingBar(st, 144, FloatingBarPart::InputMethod, "floating_bar_150_classic_en_alpha.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"\u81EA\u8A02\u9999\u6E2F\u7CB5\u8A9E\u62FC\u97F3\u8F38\u5165\u6CD5\u8D85\u9577\u540D\u7A31\u6E2C\u8A66";
        st.badgeGlyph = L"\u6CDB";
        st.isSimplified = true;
        st.themeMode = "Light";
        st.uiLanguage = "zh_CN";
        renderFloatingBar(st, 144, FloatingBarPart::None, "floating_bar_150_light_zhCN_long.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
        st.badgeGlyph = L"\u7CB5";
        st.miniMode = true;
        st.themeMode = "Light";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 96, FloatingBarPart::None, "floating_bar_100_light_hk_mini.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
        st.badgeGlyph = L"\u82F1";
        st.isAlphanumeric = true;
        st.miniMode = true;
        st.themeMode = "Dark";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 192, FloatingBarPart::ChiEng, "floating_bar_200_dark_hk_mini_eng.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"HK";
        st.badgeGlyph = L"\u4E2D";
        st.symbolWindowOpen = true;
        st.hideChiEngButton = true;
        st.themeMode = "Classic";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 144, FloatingBarPart::Symbols, "floating_bar_150_classic_caps_symopen.png");
    }
    {
        FloatingBarState st;
        st.imDisplayName = L"\u9B06\u99B3\u8036\u9B6F";
        st.badgeGlyph = L"\u9B06";
        st.punctKeyboardOpen = true;
        st.themeMode = "Dark";
        st.uiLanguage = "zh_HK";
        renderFloatingBar(st, 144, FloatingBarPart::Symbols, "floating_bar_150_dark_kbdopen.png");
    }

    // 6. CoreKeyKeyParityV210 PNGs: InputBufferWindow ([ go| ]), 10-key CandidateWindow ([1]..[0] + ▲/▼ + custom colors),
    //    and PunctuationKeyboardWindow (46-key QWERTY)
    {
        InputBufferWindow ib;
        InputBufferWindowData ibd;
        ibd.composingText = L"go";
        ibd.cursorIndex = 2;
        ibd.readingRangeUtf16 = {0, 2};
        ibd.fontSizePt = 15;
        ibd.themeMode = "Light";
        int w = 0, h = 0;
        ib.configureForRenderAudit(ibd, 144, w, h);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / "input_buffer_150_light_go.png", [&](ID2D1RenderTarget* rt) {
            ib.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), 144, true);
        });
        Expect(ok, "UI Audit PNG rendered: input_buffer_150_light_go.png");
    }
    {
        CandidateWindowData d;
        d.candidates = {L"\u500B", L"\u5462", L"\u9AD8", L"\u6B4C", L"\u54E5", L"\u544A", L"\u5BB6", L"\u904E", L"\u679C", L"\u93AC"};
        d.selectionKeys = {L'1', L'2', L'3', L'4', L'5', L'6', L'7', L'8', L'9', L'0'};
        d.highlightedIndex = 0;
        d.currentPage = 0;
        d.pageCount = 2;
        d.horizontal = false;
        d.fontSizePt = 14;
        d.themeMode = "Classic";
        d.inControl = true;
        d.highlightColor = "Purple";
        d.backgroundColor = "Black";
        d.textColor = "White";
        renderCand(d, 144, "cand_vert_10key_150_classic_hk.png");
    }
    {
        PunctuationKeyboardWindow pkw;
        int w = 0, h = 0;
        pkw.configureForRenderAudit("Light", "zh_HK", 144, w, h, 20);
        bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, auditDir / "punct_keyboard_150_light.png", [&](ID2D1RenderTarget* rt) {
            pkw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), 144, true);
        });
        Expect(ok, "UI Audit PNG rendered: punct_keyboard_150_light.png");
    }

    d2d->Release();
    wic->Release();
}

bool IsCurrentProcessTokenLpac() {
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hTok) || !hTok) {
        return false;
    }
    DWORD isAc = 0;
    DWORD cb = 0;
    const bool okAc = GetTokenInformation(hTok, TokenIsAppContainer, &isAc, sizeof(isAc), &cb) && isAc != 0;

    // On Windows 10/11, NtQueryInformationToken(TokenIsLessPrivilegedAppContainer) returns
    // STATUS_INVALID_INFO_CLASS; the kernel identifies LPAC tokens via TokenSecurityAttributes
    // containing WIN://NOALLAPPPKG == 1 (UINT64).
    bool okLpac = false;
    DWORD secBytes = 0;
    GetTokenInformation(hTok, TokenSecurityAttributes, nullptr, 0, &secBytes);
    if (secBytes > 0) {
        std::vector<uint8_t> secBuf(secBytes);
        if (GetTokenInformation(hTok, TokenSecurityAttributes, secBuf.data(), secBytes, &secBytes)) {
            struct KkUnicodeString {
                USHORT Length;
                USHORT MaximumLength;
                PWSTR Buffer;
            };
            struct KkTokenSecurityAttributeV1 {
                KkUnicodeString Name;
                USHORT ValueType;
                USHORT Reserved;
                ULONG Flags;
                ULONG ValueCount;
                union {
                    PLONG64 pInt64;
                    PULONG64 pUint64;
                    void* pRaw;
                } Values;
            };
            struct KkTokenSecurityAttributesInfo {
                USHORT Version;
                USHORT Reserved;
                ULONG AttributeCount;
                KkTokenSecurityAttributeV1* pAttributeV1;
            };
            const auto* info = reinterpret_cast<const KkTokenSecurityAttributesInfo*>(secBuf.data());
            if (info->Version == 1 && info->pAttributeV1) {
                for (ULONG i = 0; i < info->AttributeCount; ++i) {
                    const auto& attr = info->pAttributeV1[i];
                    if (attr.Name.Buffer && attr.Name.Length > 0) {
                        std::wstring attrName(attr.Name.Buffer, attr.Name.Length / sizeof(wchar_t));
                        if (_wcsicmp(attrName.c_str(), L"WIN://NOALLAPPPKG") == 0) {
                            if ((attr.ValueType == 2 /* UINT64 */ || attr.ValueType == 1 /* INT64 */) &&
                                attr.ValueCount >= 1 && attr.Values.pUint64 && attr.Values.pUint64[0] != 0) {
                                okLpac = true;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    CloseHandle(hTok);
    return okAc && okLpac;
}

bool CaptureWindowOpaqueRatio(HWND hwnd, COLORREF forbiddenBg, double& outNonZeroRatio, double& outNonBgRatio) {
    outNonZeroRatio = 0.0;
    outNonBgRatio = 0.0;
    if (!hwnd || !IsWindow(hwnd)) return false;
    RECT rc = {};
    if (!GetWindowRect(hwnd, &rc)) return false;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 8 || h <= 8) return false;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    void* bits = nullptr;
    HBITMAP hbm = hdcMem ? CreateDIBSection(hdcMem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!hdcMem || !hbm || !bits) {
        if (hbm) DeleteObject(hbm);
        if (hdcMem) DeleteDC(hdcMem);
        if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
        return false;
    }
    std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    HGDIOBJ oldObj = SelectObject(hdcMem, hbm);
    BOOL printed = PrintWindow(hwnd, hdcMem, 2 /* PW_RENDERFULLCONTENT */);
    if (!printed) {
        printed = PrintWindow(hwnd, hdcMem, 0);
    }
    SelectObject(hdcMem, oldObj);

    const uint32_t* px = static_cast<const uint32_t*>(bits);
    const uint8_t bgR = GetRValue(forbiddenBg);
    const uint8_t bgG = GetGValue(forbiddenBg);
    const uint8_t bgB = GetBValue(forbiddenBg);
    size_t total = 0;
    size_t nonZero = 0;
    size_t nonBg = 0;
    for (int y = 4; y < h - 4; ++y) {
        for (int x = 4; x < w - 4; ++x) {
            uint32_t v = px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            uint8_t b = static_cast<uint8_t>(v & 0xFFu);
            uint8_t g = static_cast<uint8_t>((v >> 8) & 0xFFu);
            uint8_t r = static_cast<uint8_t>((v >> 16) & 0xFFu);
            ++total;
            if ((v & 0x00FFFFFFu) != 0) {
                ++nonZero;
            }
            if (r != bgR || g != bgG || b != bgB) {
                ++nonBg;
            }
        }
    }
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
    if (!printed || total == 0) return false;
    outNonZeroRatio = static_cast<double>(nonZero) / static_cast<double>(total);
    outNonBgRatio = static_cast<double>(nonBg) / static_cast<double>(total);
    return true;
}

bool CaptureWindowOpaqueRatioSettled(HWND hwnd,
                                     COLORREF forbiddenBg,
                                     double minNonZero,
                                     double minNonBg,
                                     DWORD timeoutMs,
                                     double& outNonZeroRatio,
                                     double& outNonBgRatio,
                                     int& outAttempts) {
    outNonZeroRatio = 0.0;
    outNonBgRatio = 0.0;
    outAttempts = 0;
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    for (;;) {
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        (void)DwmFlush();
        double nonZero = 0.0;
        double nonBg = 0.0;
        const bool ok = CaptureWindowOpaqueRatio(hwnd, forbiddenBg, nonZero, nonBg);
        outNonZeroRatio = nonZero;
        outNonBgRatio = nonBg;
        ++outAttempts;
        if (ok && nonZero >= minNonZero && nonBg >= minNonBg) {
            return true;
        }
        if (GetTickCount64() >= deadline) {
            return false;
        }
        Sleep(50);
    }
}

bool CaptureWindowPrintClientOpaque(HWND hwnd,
                                    COLORREF sentinelBg,
                                    double& outNonZeroRatio,
                                    double& outNonSentinelRatio,
                                    size_t& outDistinctColors) {
    outNonZeroRatio = 0.0;
    outNonSentinelRatio = 0.0;
    outDistinctColors = 0;
    if (!hwnd || !IsWindow(hwnd)) return false;
    RECT rc = {};
    if (!GetClientRect(hwnd, &rc)) return false;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 8 || h <= 8) return false;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    void* bits = nullptr;
    HBITMAP hbm = hdcMem ? CreateDIBSection(hdcMem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!hdcMem || !hbm || !bits) {
        if (hbm) DeleteObject(hbm);
        if (hdcMem) DeleteDC(hdcMem);
        if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
        return false;
    }

    const uint32_t sentinelBgr =
        static_cast<uint32_t>(GetBValue(sentinelBg)) |
        (static_cast<uint32_t>(GetGValue(sentinelBg)) << 8) |
        (static_cast<uint32_t>(GetRValue(sentinelBg)) << 16) |
        0xFF000000u;
    uint32_t* px = static_cast<uint32_t*>(bits);
    const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < pixelCount; ++i) {
        px[i] = sentinelBgr;
    }

    HGDIOBJ oldObj = SelectObject(hdcMem, hbm);
    SendMessageW(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(hdcMem), PRF_CLIENT);
    SelectObject(hdcMem, oldObj);

    size_t total = 0;
    size_t nonZero = 0;
    size_t nonSentinel = 0;
    std::set<uint32_t> distinctRgb;
    for (int y = 2; y < h - 2; ++y) {
        for (int x = 2; x < w - 2; ++x) {
            const uint32_t rgb = px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] & 0x00FFFFFFu;
            ++total;
            if (rgb != 0) ++nonZero;
            if (rgb != (sentinelBgr & 0x00FFFFFFu)) ++nonSentinel;
            if (distinctRgb.size() < 64) distinctRgb.insert(rgb);
        }
    }

    DeleteObject(hbm);
    DeleteDC(hdcMem);
    if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
    if (total == 0) return false;
    outNonZeroRatio = static_cast<double>(nonZero) / static_cast<double>(total);
    outNonSentinelRatio = static_cast<double>(nonSentinel) / static_cast<double>(total);
    outDistinctColors = distinctRgb.size();
    return true;
}

int RunLpacD2DChild(int anchorX, int anchorY) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int exitCode = 0;
    if (!IsCurrentProcessTokenLpac() || IsCurrentProcessExactMediumIntegrity()) {
        CoUninitialize();
        return 11;
    }

    CandidateWindow cw;
    if (!cw.ensureCreated(GetModuleHandleW(nullptr), nullptr)) {
        CoUninitialize();
        return 12;
    }
    CandidateWindowData data;
    data.candidates = {L"\u4F60", L"\u674E", L"\u7406", L"\u91CC", L"\u79AE"};
    data.selectionKeys = {L'1', L'2', L'3', L'4', L'5'};
    data.highlightedIndex = 0;
    data.currentPage = 0;
    data.pageCount = 1;
    data.horizontal = false;
    data.fontSizePt = 14;
    data.themeMode = "Light";
    RECT caret = {anchorX, anchorY, anchorX + 2, anchorY + 24};
    cw.updateAndShow(data, caret);
    if (cw.hwnd()) {
        UpdateWindow(cw.hwnd());
    }
    MSG msg = {};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (!cw.isVisible() || !cw.hasRenderTargetForTest()) {
        exitCode = 13;
    } else {
        double pcNonZero = 0.0;
        double pcNonSentinel = 0.0;
        size_t distinctColors = 0;
        if (!CaptureWindowPrintClientOpaque(cw.hwnd(), RGB(0, 103, 192),
                                            pcNonZero, pcNonSentinel, distinctColors) ||
            pcNonZero < 0.95 || pcNonSentinel < 0.95 || distinctColors < 8) {
            exitCode = 14;
        } else {
            const DWORD cloaked = GetWindowCloakedStateSafe(cw.hwnd());
            if (cloaked == 0) {
                double pwNonZero = 0.0;
                double pwNonBg = 0.0;
                int pwAttempts = 0;
                if (!CaptureWindowOpaqueRatioSettled(cw.hwnd(), RGB(0, 103, 192), 0.90, 0.90, 2000,
                                                     pwNonZero, pwNonBg, pwAttempts)) {
                    exitCode = 15;
                }
            } else if (!IsPopupRestrictedOrSelfCloaked(cw.hwnd())) {
                exitCode = 16;
            }
        }
    }

    cw.destroy();
    EvictSharedDirect2DFactories();
    CoUninitialize();
    return exitCode;
}

int RunLpacUiHostChild(const std::wstring& testClass, int anchorX, int anchorY) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!IsCurrentProcessTokenLpac()) {
        CoUninitialize();
        return 21;
    }

    UiHostClient::SetHostWindowClassOverrideForTest(testClass.c_str());
    int clickedIndex = -1;
    UiHostClient client;
    if (!client.ensureCallbackWindow(GetModuleHandleW(nullptr),
                                     [&](UiHostCallbackType type, LPARAM lp) {
                                         if (type == UiHostCallbackType::CandidateClick) {
                                             clickedIndex = static_cast<int>(lp);
                                         }
                                     })) {
        CoUninitialize();
        return 22;
    }

    if (!client.isHostAvailable()) {
        client.destroy();
        CoUninitialize();
        return 23;
    }

    CandidateWindowData data;
    data.candidates = {L"\u4F60", L"\u674E", L"\u7406"};
    data.selectionKeys = {L'1', L'2', L'3'};
    data.highlightedIndex = 0;
    data.currentPage = 0;
    data.pageCount = 1;
    data.horizontal = false;
    data.fontSizePt = 14;
    data.themeMode = "Light";
    RECT caret = {anchorX, anchorY, anchorX + 2, anchorY + 24};
    if (!client.sendUpdateCandidate(data, caret, false)) {
        client.destroy();
        CoUninitialize();
        return 24;
    }

    const ULONGLONG deadline = GetTickCount64() + 10000ULL;
    while (clickedIndex < 0 && GetTickCount64() < deadline) {
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (clickedIndex < 0) {
            Sleep(15);
        }
    }

    client.sendHideAll();
    client.destroy();
    CoUninitialize();
    return (clickedIndex == 1) ? 0 : (clickedIndex < 0 ? 25 : 26);
}

bool GrantLpacReadExecuteAcl(const std::wstring& path) {
    PSID sidAc = nullptr;
    PSID sidLpac = nullptr;
    if (!ConvertStringSidToSidW(L"S-1-15-2-1", &sidAc) || !ConvertStringSidToSidW(L"S-1-15-2-2", &sidLpac)) {
        if (sidAc) LocalFree(sidAc);
        if (sidLpac) LocalFree(sidLpac);
        return false;
    }

    PACL oldDacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    DWORD rc = GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                     nullptr, nullptr, &oldDacl, nullptr, &sd);
    bool ok = false;
    if (rc == ERROR_SUCCESS) {
        EXPLICIT_ACCESS_W ea[2] = {};
        for (int i = 0; i < 2; ++i) {
            ea[i].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
            ea[i].grfAccessMode = GRANT_ACCESS;
            ea[i].grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
            ea[i].Trustee.TrusteeForm = TRUSTEE_IS_SID;
            ea[i].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
            ea[i].Trustee.ptstrName = reinterpret_cast<LPWSTR>(i == 0 ? sidAc : sidLpac);
        }
        PACL newDacl = nullptr;
        if (SetEntriesInAclW(2, ea, oldDacl, &newDacl) == ERROR_SUCCESS && newDacl) {
            ok = (SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                                        DACL_SECURITY_INFORMATION, nullptr, nullptr, newDacl, nullptr) == ERROR_SUCCESS);
            LocalFree(newDacl);
        }
        if (sd) LocalFree(sd);
    }
    LocalFree(sidAc);
    LocalFree(sidLpac);
    return ok;
}

struct LpacProcessGuard {
    PROCESS_INFORMATION pi = {};
    std::wstring profileName;
    PSID appContainerSid = nullptr;
    bool launched = false;

    void closeHandles() {
        if (pi.hThread) { CloseHandle(pi.hThread); pi.hThread = nullptr; }
        if (pi.hProcess) { CloseHandle(pi.hProcess); pi.hProcess = nullptr; }
    }
    void cleanupProfile() {
        if (appContainerSid) { FreeSid(appContainerSid); appContainerSid = nullptr; }
        if (!profileName.empty()) {
            HMODULE hUserEnv = LoadLibraryW(L"userenv.dll");
            if (hUserEnv) {
                using DeleteProfileFn = HRESULT(WINAPI*)(PCWSTR);
                auto pDelete = reinterpret_cast<DeleteProfileFn>(GetProcAddress(hUserEnv, "DeleteAppContainerProfile"));
                if (pDelete) {
                    (void)pDelete(profileName.c_str());
                }
                FreeLibrary(hUserEnv);
            }
            profileName.clear();
        }
    }
    ~LpacProcessGuard() {
        closeHandles();
        cleanupProfile();
    }
};

bool SpawnLpacChildProcess(const std::wstring& exePath,
                           const std::wstring& cmdArgs,
                           const std::wstring& profileName,
                           LpacProcessGuard& outGuard,
                           bool withBaselineLpacUiCaps = false) {
    HMODULE hUserEnv = LoadLibraryW(L"userenv.dll");
    if (!hUserEnv) return false;
    using CreateProfileFn = HRESULT(WINAPI*)(PCWSTR, PCWSTR, PCWSTR, PSID_AND_ATTRIBUTES, DWORD, PSID*);
    using DeriveSidFn = HRESULT(WINAPI*)(PCWSTR, PSID*);
    auto pCreate = reinterpret_cast<CreateProfileFn>(GetProcAddress(hUserEnv, "CreateAppContainerProfile"));
    auto pDerive = reinterpret_cast<DeriveSidFn>(GetProcAddress(hUserEnv, "DeriveAppContainerSidFromAppContainerName"));
    if (!pCreate || !pDerive) {
        FreeLibrary(hUserEnv);
        return false;
    }

    PSID acSid = nullptr;
    HRESULT hr = pCreate(profileName.c_str(), L"KeyKeyWin LPAC Test", L"KeyKeyWin LPAC Test",
                         nullptr, 0, &acSid);
    if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
        hr = pDerive(profileName.c_str(), &acSid);
    }
    FreeLibrary(hUserEnv);
    if (FAILED(hr) || !acSid) {
        return false;
    }
    outGuard.profileName = profileName;
    outGuard.appContainerSid = acSid;

    std::vector<SID_AND_ATTRIBUTES> capEntries;
    std::vector<std::pair<PSID*, DWORD>> capAllocations;
    auto freeDerivedSids = [&]() {
        for (auto& pair : capAllocations) {
            if (pair.first) {
                for (DWORD i = 0; i < pair.second; ++i) {
                    if (pair.first[i]) LocalFree(pair.first[i]);
                }
                LocalFree(pair.first);
            }
        }
        capAllocations.clear();
        capEntries.clear();
    };
    if (withBaselineLpacUiCaps) {
        HMODULE hKernelBase = GetModuleHandleW(L"kernelbase.dll");
        using DeriveCapFn = BOOL(WINAPI*)(LPCWSTR, PSID**, DWORD*, PSID**, DWORD*);
        auto pDeriveCap = hKernelBase
            ? reinterpret_cast<DeriveCapFn>(GetProcAddress(hKernelBase, "DeriveCapabilitySidsFromName"))
            : nullptr;
        if (pDeriveCap) {
            const wchar_t* kUiCaps[] = {L"registryRead", L"lpacFonts", L"lpacCom", L"lpacAppExperience"};
            for (const wchar_t* capName : kUiCaps) {
                PSID* grpSids = nullptr;
                DWORD grpCnt = 0;
                PSID* capSids = nullptr;
                DWORD capCnt = 0;
                if (pDeriveCap(capName, &grpSids, &grpCnt, &capSids, &capCnt)) {
                    if (grpSids) {
                        capAllocations.push_back({grpSids, grpCnt});
                    }
                    if (capSids) {
                        capAllocations.push_back({capSids, capCnt});
                        for (DWORD i = 0; i < capCnt; ++i) {
                            if (capSids[i]) {
                                SID_AND_ATTRIBUTES sa = {};
                                sa.Sid = capSids[i];
                                sa.Attributes = SE_GROUP_ENABLED;
                                capEntries.push_back(sa);
                            }
                        }
                    }
                }
            }
        }
    }

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &attrSize);
    std::vector<uint8_t> attrBuf(attrSize);
    auto* attrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    if (!InitializeProcThreadAttributeList(attrList, 2, 0, &attrSize)) {
        freeDerivedSids();
        return false;
    }

    SECURITY_CAPABILITIES secCaps = {};
    secCaps.AppContainerSid = acSid;
    secCaps.Capabilities = capEntries.empty() ? nullptr : capEntries.data();
    secCaps.CapabilityCount = static_cast<DWORD>(capEntries.size());
    DWORD lpacPolicy = 1; // PROCESS_CREATION_ALL_APPLICATION_PACKAGES_POLICY_BLOCK
    constexpr DWORD_PTR kAttrSecCaps = 0x00020009;       // PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES
    constexpr DWORD_PTR kAttrAllAppPkgPolicy = 0x0002000F; // PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY

    bool attrsOk = UpdateProcThreadAttribute(attrList, 0, kAttrSecCaps, &secCaps, sizeof(secCaps), nullptr, nullptr) &&
                   UpdateProcThreadAttribute(attrList, 0, kAttrAllAppPkgPolicy, &lpacPolicy, sizeof(lpacPolicy), nullptr, nullptr);
    if (!attrsOk) {
        DeleteProcThreadAttributeList(attrList);
        freeDerivedSids();
        return false;
    }

    STARTUPINFOEXW siex = {};
    siex.StartupInfo.cb = sizeof(siex);
    siex.lpAttributeList = attrList;
    std::wstring fullCmd = L"\"" + exePath + L"\" " + cmdArgs;
    std::vector<wchar_t> cmdMut(fullCmd.begin(), fullCmd.end());
    cmdMut.push_back(L'\0');

    BOOL created = CreateProcessW(
        exePath.c_str(),
        cmdMut.data(),
        nullptr,
        nullptr,
        FALSE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &siex.StartupInfo,
        &outGuard.pi);
    DeleteProcThreadAttributeList(attrList);
    freeDerivedSids();
    outGuard.launched = (created != FALSE);
    return outGuard.launched;
}

HWND FindVisibleWindowByClassAndPid(const wchar_t* className, DWORD targetPid) {
    struct SearchCtx {
        const wchar_t* cls;
        DWORD pid;
        HWND found;
    } ctx = {className, targetPid, nullptr};
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<SearchCtx*>(lp);
        if (!IsWindowVisible(hwnd)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != c->pid) return TRUE;
        wchar_t clsBuf[128] = {};
        if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) > 0 && wcscmp(clsBuf, c->cls) == 0) {
            c->found = hwnd;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 4 && std::string(argv[1]) == "--lpac-d2d-child") {
        return RunLpacD2DChild(std::atoi(argv[2]), std::atoi(argv[3]));
    }
    if (argc >= 5 && std::string(argv[1]) == "--lpac-uihost-child") {
        std::wstring testClass = KeyKeyEngineRuntime::Utf8ToWide(argv[2]);
        return RunLpacUiHostChild(testClass, std::atoi(argv[3]), std::atoi(argv[4]));
    }
    if (argc < 3 || argv[1][0] == '-' || argv[2][0] == '-') {
        std::cerr << "Usage: KeyKeyTsfTests <path_to_KeyKeyTSF_dll> <cooked_data_dir> [--dump-ui-audit <out_dir>]" << std::endl;
        return 1;
    }

    std::wstring dllPath = KeyKeyEngineRuntime::Utf8ToWide(argv[1]);
    std::wstring dataDir = KeyKeyEngineRuntime::Utf8ToWide(argv[2]);
    std::error_code preEc;
    if (!std::filesystem::is_regular_file(dllPath, preEc)) {
        std::cerr << "Error: TSF DLL not found at: " << argv[1] << std::endl;
        std::cerr << "Usage: KeyKeyTsfTests <path_to_KeyKeyTSF_dll> <cooked_data_dir> [--dump-ui-audit <out_dir>]" << std::endl;
        return 1;
    }
    const auto klmPath = std::filesystem::path(dataDir) / L"Databases" / L"KeyKeyLexicon.klm";
    const auto dbPath = std::filesystem::path(dataDir) / L"Databases" / L"KeyKey.db";
    if (!std::filesystem::is_regular_file(klmPath, preEc) && !std::filesystem::is_regular_file(dbPath, preEc)) {
        std::cerr << "Error: Cooked lexicon not found under data dir: " << argv[2] << std::endl;
        std::cerr << "Usage: KeyKeyTsfTests <path_to_KeyKeyTSF_dll> <cooked_data_dir> [--dump-ui-audit <out_dir>]" << std::endl;
        return 1;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Ensure a deterministic calling-thread keyboard state table regardless of live host
    // Caps Lock / Num Lock / modifier state (SetKeyboardState is thread-local only and never
    // modifies physical keyboard LEDs).
    MSG initGuiMsg = {};
    PeekMessageW(&initGuiMsg, nullptr, 0, 0, PM_NOREMOVE);
    BYTE initialThreadKeys[256] = {};
    GetKeyboardState(initialThreadKeys);
    BYTE cleanThreadKeys[256] = {};
    SetKeyboardState(cleanThreadKeys);

    std::filesystem::path uiAuditOutDir;
    for (int i = 3; i < argc; ++i) {
        if (std::string(argv[i]) == "--dump-ui-audit" && i + 1 < argc) {
            uiAuditOutDir = std::filesystem::path(KeyKeyEngineRuntime::Utf8ToWide(argv[++i]));
        }
    }
    std::filesystem::path tempUser = std::filesystem::temp_directory_path() /
        ("KeyKeyTsfTests_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(tempUser, ec);
    std::filesystem::create_directories(tempUser, ec);

    SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
    SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());

    // 1. Load compiled KeyKeyTSF64.dll / KeyKeyTSF32.dll and verify COM class factory + TSF interfaces
    HMODULE hDll = LoadLibraryW(dllPath.c_str());
    Expect(hDll != nullptr, "LoadLibraryW succeeded on TSF DLL");

    if (hDll) {
        auto pGetClassObj = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(hDll, "DllGetClassObject"));
        auto pCanUnload = reinterpret_cast<DllCanUnloadNowFn>(GetProcAddress(hDll, "DllCanUnloadNow"));
        auto pRegServer = GetProcAddress(hDll, "DllRegisterServer");
        auto pUnregServer = GetProcAddress(hDll, "DllUnregisterServer");

        Expect(pGetClassObj && pCanUnload && pRegServer && pUnregServer,
               "TSF DLL exports DllGetClassObject, DllCanUnloadNow, DllRegisterServer, DllUnregisterServer");

#ifdef _WIN64
        Expect(GetProcAddress(hDll, "KeyKeyRunUiHostW") != nullptr,
               "64-bit TSF DLL exports KeyKeyRunUiHostW for managed KeyKeyUIHost.exe");
        {
            const auto* base = reinterpret_cast<const uint8_t*>(hDll);
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            bool foundAttachThreadInput = false;
            bool walkedImports = false;
            if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
                const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
                if (nt->Signature == IMAGE_NT_SIGNATURE) {
                    const IMAGE_DATA_DIRECTORY& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
                    if (impDir.VirtualAddress != 0 && impDir.Size > 0) {
                        walkedImports = true;
                        const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
                        for (; desc->Name != 0; ++desc) {
                            DWORD thunkRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
                            if (thunkRva == 0) continue;
                            const auto* thunk = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + thunkRva);
                            for (; thunk->u1.AddressOfData != 0; ++thunk) {
                                if ((thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG64) == 0) {
                                    const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData);
                                    if (std::strcmp(reinterpret_cast<const char*>(byName->Name), "AttachThreadInput") == 0) {
                                        foundAttachThreadInput = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Expect(walkedImports && !foundAttachThreadInput,
                   "64-bit TSF DLL PE64 Import Table does not import AttachThreadInput");
        }
#else
        Expect(GetProcAddress(hDll, "KeyKeyRunUiHostW") == nullptr,
               "x86 KeyKeyTSF32.dll does not export x64-only KeyKeyRunUiHostW");
        {
            const auto* base = reinterpret_cast<const uint8_t*>(hDll);
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            bool foundAttachThreadInput = false;
            bool walkedImports = false;
            if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
                const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
                if (nt->Signature == IMAGE_NT_SIGNATURE) {
                    const IMAGE_DATA_DIRECTORY& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
                    if (impDir.VirtualAddress != 0 && impDir.Size > 0) {
                        walkedImports = true;
                        const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
                        for (; desc->Name != 0; ++desc) {
                            DWORD thunkRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
                            if (thunkRva == 0) continue;
                            const auto* thunk = reinterpret_cast<const IMAGE_THUNK_DATA32*>(base + thunkRva);
                            for (; thunk->u1.AddressOfData != 0; ++thunk) {
                                if ((thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG32) == 0) {
                                    const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData);
                                    if (std::strcmp(reinterpret_cast<const char*>(byName->Name), "AttachThreadInput") == 0) {
                                        foundAttachThreadInput = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Expect(walkedImports && !foundAttachThreadInput,
                   "x86 KeyKeyTSF32.dll PE32 Import Table does not import dead AttachThreadInput");
        }
#endif

        if (pGetClassObj) {
            IClassFactory* factory = nullptr;
            HRESULT hr = pGetClassObj(CLSID_KeyKeyTextService, IID_IClassFactory, reinterpret_cast<void**>(&factory));
            Expect(SUCCEEDED(hr) && factory != nullptr, "DllGetClassObject returns IClassFactory for CLSID_KeyKeyTextService");

            if (factory) {
                ITfTextInputProcessorEx* tipEx = nullptr;
                hr = factory->CreateInstance(nullptr, IID_ITfTextInputProcessorEx, reinterpret_cast<void**>(&tipEx));
                Expect(SUCCEEDED(hr) && tipEx != nullptr, "CreateInstance returns ITfTextInputProcessorEx");

                if (tipEx) {
                    auto checkQi = [&](REFIID iid, const char* name) {
                        IUnknown* unk = nullptr;
                        HRESULT qhr = tipEx->QueryInterface(iid, reinterpret_cast<void**>(&unk));
                        Expect(SUCCEEDED(qhr) && unk != nullptr, std::string("QueryInterface supports ") + name);
                        if (unk) unk->Release();
                    };

                    checkQi(IID_ITfTextInputProcessor, "ITfTextInputProcessor");
                    checkQi(IID_ITfThreadMgrEventSink, "ITfThreadMgrEventSink");
                    checkQi(IID_ITfActiveLanguageProfileNotifySink, "ITfActiveLanguageProfileNotifySink");
                    checkQi(IID_ITfKeyEventSink, "ITfKeyEventSink");
                    checkQi(IID_ITfCompositionSink, "ITfCompositionSink");
                    checkQi(IID_ITfTextLayoutSink, "ITfTextLayoutSink");
                    checkQi(IID_ITfCompartmentEventSink, "ITfCompartmentEventSink");
                    checkQi(IID_ITfDisplayAttributeProvider, "ITfDisplayAttributeProvider");
                    checkQi(IID_ITfFnConfigure, "ITfFnConfigure");

                    // Verify DisplayAttributeProvider returns both TF_LS_DOT and TF_LS_SOLID
                    ITfDisplayAttributeProvider* dap = nullptr;
                    if (SUCCEEDED(tipEx->QueryInterface(IID_ITfDisplayAttributeProvider, reinterpret_cast<void**>(&dap))) && dap) {
                        IEnumTfDisplayAttributeInfo* en = nullptr;
                        Expect(SUCCEEDED(dap->EnumDisplayAttributeInfo(&en)) && en != nullptr, "EnumDisplayAttributeInfo succeeds");
                        if (en) {
                            ITfDisplayAttributeInfo* items[4] = {};
                            ULONG fetched = 0;
                            en->Next(4, items, &fetched);
                            Expect(fetched == 2, "DisplayAttributeProvider exposes 2 display attributes");
                            if (fetched == 2) {
                                TF_DISPLAYATTRIBUTE da0 = {}, da1 = {};
                                items[0]->GetAttributeInfo(&da0);
                                items[1]->GetAttributeInfo(&da1);
                                Expect(da0.lsStyle == TF_LS_DOT && da1.lsStyle == TF_LS_SOLID,
                                       "Display attributes are TF_LS_DOT (input) and TF_LS_SOLID (target clause)");
                            }
                            for (ULONG i = 0; i < fetched; ++i) items[i]->Release();
                            en->Release();
                        }
                        dap->Release();
                    }

                    ITfFnConfigure* fnCfg = nullptr;
                    if (SUCCEEDED(tipEx->QueryInterface(IID_ITfFnConfigure, reinterpret_cast<void**>(&fnCfg))) && fnCfg) {
                        BSTR cfgName = nullptr;
                        Expect(SUCCEEDED(fnCfg->GetDisplayName(&cfgName)) && cfgName != nullptr &&
                               std::wstring(cfgName) == L"KeyKey \u504F\u597D\u8A2D\u5B9A",
                               "ITfFnConfigure::GetDisplayName returns KeyKey Preferences");
                        if (cfgName) SysFreeString(cfgName);
                        fnCfg->Release();
                    }

                    tipEx->Release();
                }
                factory->Release();
            }

            if (pCanUnload) {
                Expect(pCanUnload() == S_OK, "DllCanUnloadNow returns S_OK once all COM refs released");
            }
        }
        FreeLibrary(hDll);
    }

    // 2. Verify Virtual-Key TSF routing invariants (idle Space/Tab, Shift tap, Shift+Space, Ctrl+\, multi-context)
    {
        KeyKeyEngineRuntime rt(dataDir, tempUser.wstring(), "zh_TW", false);
        Expect(rt.isInitialized(), "Test runtime initialized for virtual-key tests");

        auto s1 = rt.createSession();
        auto s2 = rt.createSession();
        Expect(s1 != nullptr && s2 != nullptr, "Test runtime created two sessions cleanly");
        if (s1 && s2) {
        s1->activate();
        s2->activate();

        BYTE idleState[256] = {};
        // Idle half-width Space must pass through (not eaten)
        KeyKeyStepResult r = s1->handleVirtualKey(VK_SPACE, 0, idleState, false, true);
        Expect(!r.handled, "Idle half-width Space passes through to host (eaten=FALSE)");

        // Idle Tab must pass through (not eaten)
        r = s1->handleVirtualKey(VK_TAB, 0, idleState, false, true);
        Expect(!r.handled, "Idle Tab passes through to host (eaten=FALSE)");

        // Idle Ctrl+C must pass through to host
        BYTE ctrlState[256] = {};
        ctrlState[VK_CONTROL] = 0x80;
        r = s1->handleVirtualKey('C', 0, ctrlState, false, true);
        Expect(!r.handled, "Idle Ctrl+C passes through to host (eaten=FALSE)");

        // Fresh 1st-time user defaults: Shift+Space full-width toggle, Shift toggle, Ctrl+Alt+S, and Ctrl+Alt+G are disabled
        // so idle Shift+Space and bare Shift / PyCharm Double-Shift pass straight through (*pfEaten = FALSE).
        BYTE shiftState[256] = {};
        shiftState[VK_SHIFT] = 0x80;
        Expect(!rt.appearanceSettings().toggleFullWidthWithShiftSpace,
               "Fresh 1st-time default disables Shift+Space full-width toggle");
        r = s1->handleVirtualKey(VK_SPACE, 0, shiftState, false, false);
        Expect(!r.handled && !s1->isFullWidthMode(),
               "Default idle Shift+Space passes through without toggling Full-Width mode");

        Expect(rt.appearanceSettings().ignoreShiftToggle &&
               rt.appearanceSettings().chineseConverterToggleKey.empty() &&
               rt.appearanceSettings().repeatLastCommitTextKey.empty(),
               "Fresh 1st-time defaults disable Shift toggle, Ctrl+Alt+S, and Ctrl+Alt+G");
        Expect(!s1->isAlphanumericMode(), "Initial mode is Chinese");
        for (int tap = 0; tap < 2; ++tap) {
            KeyKeyStepResult dDown = s1->handleVirtualKey(VK_SHIFT, 0, shiftState, false, true);
            KeyKeyStepResult dUpTest = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, true);
            KeyKeyStepResult dUp = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, false);
            Expect(!dDown.handled && !dUpTest.handled && !dUp.handled && !s1->isAlphanumericMode(),
                   "Default Shift tap passes through for PyCharm Double-Shift without toggling English mode");
        }

        // Opt into Shift toggle (`IgnoreShiftAsAlphanumericModeToggleKey = false`) and Shift+Space full-width toggle
        // (`ToggleFullWidthWithShiftSpace = true`) and verify real TSF gating + Full-Width toggle.
        {
            std::ofstream optShiftPlist(tempUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            optShiftPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          << "<plist version=\"1.0\"><dict>\n"
                          << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                          << "  <key>ToggleFullWidthWithShiftSpace</key><string>true</string>\n"
                          << "</dict></plist>\n";
        }
        rt.checkAndReloadConfigIfNeeded(true);
        // Opt-in Shift+Space toggles Full-width mode; idle Space then emits U+3000
        r = s1->handleVirtualKey(VK_SPACE, 0, shiftState, false, false);
        Expect(r.handled && s1->isFullWidthMode(), "Opt-in Shift+Space enables Full-Width mode");
        r = s1->handleVirtualKey(VK_SPACE, 0, idleState, false, false);
        Expect(r.handled && r.committedText == L"\u3000", "Full-Width idle Space emits U+3000");
        // Toggle back to Half-width
        s1->handleVirtualKey(VK_SPACE, 0, shiftState, false, false);
        Expect(!s1->isFullWidthMode(), "Second opt-in Shift+Space restores Half-Width mode");
        KeyKeyStepResult tDown = s1->handleVirtualKey(VK_SHIFT, 0, shiftState, false, true);
        Expect(!tDown.handled, "TSF OnTestKeyDown(VK_SHIFT) does not eat Shift keydown");
        KeyKeyStepResult tUp = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, true);
        Expect(tUp.handled, "TSF OnTestKeyUp(VK_SHIFT) eats quick Shift tap release when opted in");
        r = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, false);
        Expect(r.handled && s1->isAlphanumericMode(), "Opt-in quick Shift tap under real TSF testOnly gating toggles to English mode");

        // Shift + Right Arrow under TSF OnTestKeyDown must cancel pending Shift tap (no spurious toggle back to Chinese)
        s1->handleVirtualKey(VK_SHIFT, 0, shiftState, false, true);
        KeyKeyStepResult tArrow = s1->handleVirtualKey(VK_RIGHT, 0, shiftState, false, true);
        Expect(!tArrow.handled, "Shift+Right arrow passes through in English mode");
        KeyKeyStepResult tShiftUpAfterArrow = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, true);
        Expect(!tShiftUpAfterArrow.handled && s1->isAlphanumericMode(),
               "Shift+Right cancels pending Shift tap under OnTestKeyDown");

        // Preserved key (Shift+Space) bypasses OnTestKeyDown(VK_SPACE); releasing Shift afterward must NOT toggle English/Chinese!
        s1->handleVirtualKey(VK_SHIFT, 0, shiftState, false, true);
        KeyKeyStepResult preservedFw = s1->toggleFullWidthModeWithToast();
        Expect(preservedFw.handled && s1->isFullWidthMode(), "Preserved Shift+Space toggles Full-Width mode");
        KeyKeyStepResult tShiftUpAfterPreserved = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, true);
        Expect(!tShiftUpAfterPreserved.handled && s1->isAlphanumericMode(),
               "Shift release after OnPreservedKey(Shift+Space) does NOT trigger spurious English/Chinese toggle");
        s1->toggleFullWidthModeWithToast(); // Restore half-width mode

        // Verify multi-context isolation (s2 stays Chinese!)
        Expect(!s2->isAlphanumericMode(), "Multi-context isolation: session 2 remains Chinese");

        // Ctrl+\ cycles primary input method
        std::string beforeIm = rt.primaryInputMethod();
        r = s1->handleVirtualKey(VK_OEM_5, 0, ctrlState, false, false);
        Expect(r.handled && rt.primaryInputMethod() != beforeIm, "Ctrl+\\ cycles to next input method");

        s1->deactivate();
        s2->deactivate();
        }
        std::filesystem::remove(tempUser / "com.keykeywin.KeyKey.plist", ec);
    }

    // 3. Verify Win32/D2D popup windows create with WS_EX_NOACTIVATE, clamp coordinates, and render cleanly
    {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        CandidateWindow cw;
        Expect(cw.ensureCreated(hInst), "CandidateWindow created cleanly");
        LONG_PTR exStyle = GetWindowLongPtrW(cw.hwnd(), GWL_EXSTYLE);
        Expect((exStyle & WS_EX_NOACTIVATE) != 0 && (exStyle & WS_EX_TOOLWINDOW) != 0,
               "CandidateWindow has WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW");

        CandidateWindowData data;
        data.candidates = {L"\u4F60", L"\u59B3", L"\u64EC"};
        data.selectionKeys = {L'1', L'2', L'3'};
        data.pageCount = 2;
        data.horizontal = true;
        data.themeMode = "Dark";
        RECT caret = {100, 100, 102, 124};
        cw.updateAndShow(data, caret);
        Expect(cw.isVisible(), "CandidateWindow renders horizontal dark Win11 bar without error");
        float cwDpiX = 0.0f, cwDpiY = 0.0f;
        Expect(cw.getRenderTargetDpi(cwDpiX, cwDpiY) && cwDpiX == 96.0f && cwDpiY == 96.0f,
               "CandidateWindow D2D render target locked to 96 DPI (zero HiDPI double-scaling)");
        cw.hide();
        cw.destroy();

        NotifyWindow nw;
        Expect(nw.ensureCreated(hInst), "NotifyWindow created cleanly");
        nw.showToast(L"KeyKey", L"\u4E2D\u6587 / \u534A\u5F62", caret, false, "Classic");
        Expect(nw.isVisible(), "NotifyWindow renders toast without error");
        float nwDpiX = 0.0f, nwDpiY = 0.0f;
        Expect(nw.getRenderTargetDpi(nwDpiX, nwDpiY) && nwDpiX == 96.0f && nwDpiY == 96.0f,
               "NotifyWindow D2D render target locked to 96 DPI (zero HiDPI double-scaling)");
        nw.hide();
        nw.destroy();

        SymbolWindow sw;
        Expect(sw.ensureCreated(hInst), "SymbolWindow created cleanly");
        KeyKeySymbolCategory cat;
        cat.name = L"\u5E38\u7528\u6A19\u9EDE";
        cat.isButtonList = true;
        cat.items = {L"\uFF0C", L"\u3002", L"\u3001"};
        sw.show({cat}, caret, "Light");
        Expect(sw.isVisible(), "SymbolWindow renders symbol picker without error");
        float swDpiX = 0.0f, swDpiY = 0.0f;
        Expect(sw.getRenderTargetDpi(swDpiX, swDpiY) && swDpiX == 96.0f && swDpiY == 96.0f,
               "SymbolWindow D2D render target locked to 96 DPI (zero HiDPI double-scaling)");
        sw.hide();
        sw.destroy();

        // Taskbar mode badge HICON generation for both dark and light taskbars
        HICON darkIcon = KeyKeyLangBarButton::CreateModeGlyphIcon(L"\u6CE8", false);
        HICON lightIcon = KeyKeyLangBarButton::CreateModeGlyphIcon(L"\u82F1", true);
        Expect(darkIcon != nullptr && lightIcon != nullptr, "LangBarButton generates dark & light mode HICON badges");
        if (darkIcon) DestroyIcon(darkIcon);
        if (lightIcon) DestroyIcon(lightIcon);

        auto* langBtn = new KeyKeyLangBarButton(nullptr);
        TF_LANGBARITEMINFO lbInfo = {};
        Expect(SUCCEEDED(langBtn->GetInfo(&lbInfo)) && std::wstring(lbInfo.szDescription) == L"KeyKey Mode",
               "LangBarButton::GetInfo returns KeyKey Mode");
        Expect((lbInfo.dwStyle & TF_LBI_STYLE_BTN_BUTTON) != 0 &&
               (lbInfo.dwStyle & TF_LBI_STYLE_BTN_MENU) == 0 &&
               (lbInfo.dwStyle & TF_LBI_STYLE_SHOWNINTRAY) != 0,
               "LangBarButton::GetInfo exposes TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY without conflicting BTN_MENU");
        BSTR lbTip = nullptr;
        Expect(SUCCEEDED(langBtn->GetTooltipString(&lbTip)) && lbTip != nullptr && std::wstring(lbTip) == L"KeyKey",
               "LangBarButton::GetTooltipString fallback returns KeyKey");
        if (lbTip) SysFreeString(lbTip);
        langBtn->Release();

        auto* uiElem = new KeyKeyCandidateUIElement();
        BSTR uiDesc = nullptr;
        Expect(SUCCEEDED(uiElem->GetDescription(&uiDesc)) && uiDesc != nullptr &&
               std::wstring(uiDesc) == L"KeyKey Candidate List",
               "CandidateUIElement::GetDescription returns KeyKey Candidate List");
        if (uiDesc) SysFreeString(uiDesc);
        uiElem->Release();

        // Work-area clamping check
        RECT bottomEdge = {50, 99999, 52, 100020};
        POINT clamped = ClampPopupToMonitorWorkArea(bottomEdge, 200, 180, 6);
        Expect(clamped.y < 99999, "Popup clamping keeps candidate window inside monitor work area");
    }

    // 4. Verify TSF ApplyDisplayAttributesToRange ITfRange::ShiftEnd zero-overshoot & TF_HALTCOND clamping
    {
        MockTfProperty prop;
        MockTfContext ctx(&prop);
        auto* compRange = new MockTfRange(10, 14); // 4-char composition at document offset [10, 14]
        KeyKeyTextService::ApplyDisplayAttributesToRange(
            1, &ctx, compRange, 101, 202, {{2, 2}, {3, 5}});
        compRange->Release();

        Expect(prop.recorded.size() == 3, "ApplyDisplayAttributesToRange records 1 dotted + 2 solid attribute spans");
        if (prop.recorded.size() == 3) {
            Expect(prop.recorded[0].start == 10 && prop.recorded[0].end == 14 && prop.recorded[0].atom == 101,
                   "Dotted input attribute covers exact composition range [10, 14]");
            Expect(prop.recorded[1].start == 12 && prop.recorded[1].end == 14 && prop.recorded[1].atom == 202,
                   "Solid target clause [2, +2] covers exact [12, 14] with zero ShiftEnd overshoot");
            Expect(prop.recorded[2].start == 13 && prop.recorded[2].end == 14 && prop.recorded[2].atom == 202,
                   "Out-of-bounds solid highlight [3, +5] clamps cleanly to [13, 14] via TF_HALTCOND");
        }
    }

    // 5. T1: Verify all TSF category GUIDs match Windows SDK msctf.h / uuid.lib constants
    {
        Expect(IsEqualGUID(kGUID_TFCAT_TIPCAP_UIELEMENTENABLED, GUID_TFCAT_TIPCAP_UIELEMENTENABLED) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_TIPCAP_UIELEMENTENABLED, GUID_TFCAT_TIPCAP_SECUREMODE) == FALSE,
               "kGUID_TFCAT_TIPCAP_UIELEMENTENABLED equals SDK GUID_TFCAT_TIPCAP_UIELEMENTENABLED (49D2F9CF)");
        Expect(IsEqualGUID(kGUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT, GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION) == FALSE,
               "kGUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT equals SDK GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT (CCF05DD7)");
        Expect(IsEqualGUID(kGUID_TFCAT_TIP_KEYBOARD, GUID_TFCAT_TIP_KEYBOARD) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_TIPCAP_COMLESS, GUID_TFCAT_TIPCAP_COMLESS) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_DISPLAYATTRIBUTEPROVIDER, GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_TIPCAP_IMMERSIVESUPPORT, GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT) != FALSE &&
               IsEqualGUID(kGUID_TFCAT_TIPCAP_SYSTRAYSUPPORT, GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT) != FALSE,
               "Remaining TSF category GUIDs match Windows SDK definitions");
    }

    // 6. T2 + T9f + T5: Verify repeated popup destroy/recreate class reuse, horizontal candidate wrapping, and 18-category symbol tab paging
    {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        RECT caret = {120, 120, 122, 144};

        CandidateWindow cw;
        Expect(cw.ensureCreated(hInst) && cw.hwnd() != nullptr, "CandidateWindow cycle 1 creation");
        cw.destroy();
        Expect(cw.ensureCreated(hInst) && cw.hwnd() != nullptr, "CandidateWindow cycle 2 recreation reuses registered class");

        // Horizontal candidate multi-row wrapping within constrained work-area width (T9f)
        CandidateWindowData wrapData;
        wrapData.horizontal = true;
        wrapData.fontSizePt = 28;
        wrapData.maxWorkWidthPx = 420;
        wrapData.pageCount = 2;
        wrapData.currentPage = 0;
        wrapData.candidates = {
            L"\u9999\u6E2F\u4E2D\u74B0", L"\u4E5D\u9F8D\u65FA\u89D2", L"\u9285\u947C\u7063\u7AD9",
            L"\u5C16\u6C99\u5480\u78BC", L"\u6C99\u7530\u65B0\u5E02", L"\u8343\u7063\u5EE3\u5834",
            L"\u5C6F\u9580\u516C\u5712", L"\u8D64\u9C72\u89D2\u6A5F", L"\u555F\u5FB7\u90F5\u8F2A"
        };
        size_t clickedCandIdx = 999;
        cw.setCallbacks([&](size_t idx) { clickedCandIdx = idx; }, nullptr);
        cw.updateAndShow(wrapData, caret);
        RECT cwClient = {};
        GetClientRect(cw.hwnd(), &cwClient);
        int cwWidth = cwClient.right - cwClient.left;
        int cwHeight = cwClient.bottom - cwClient.top;
        Expect(cwWidth <= 420, "Wrapped horizontal CandidateWindow stays within work-area width");
        Expect(cw.itemRects().size() == 9 && cw.itemRects().back().top > cw.itemRects().front().top,
               "Horizontal CandidateWindow wraps overflow candidates onto multiple rows");
        bool allRectsInside = true;
        for (const auto& ir : cw.itemRects()) {
            if (ir.left < 0 || ir.top < 0 || ir.right > cwWidth || ir.bottom > cwHeight) {
                allRectsInside = false;
            }
        }
        Expect(allRectsInside, "Every wrapped horizontal candidate rect fits inside popup client bounds");
        const RECT& lastCandRect = cw.itemRects().back();
        LPARAM candClickPt = MAKELPARAM((lastCandRect.left + lastCandRect.right) / 2,
                                        (lastCandRect.top + lastCandRect.bottom) / 2);
        SendMessageW(cw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, candClickPt);
        SendMessageW(cw.hwnd(), WM_LBUTTONUP, 0, candClickPt);
        Expect(clickedCandIdx == 8, "Wrapped horizontal candidate on trailing row is mouse-clickable");
        cw.destroy();

        NotifyWindow nw;
        Expect(nw.ensureCreated(hInst) && nw.hwnd() != nullptr, "NotifyWindow cycle 1 creation");
        nw.destroy();
        Expect(nw.ensureCreated(hInst) && nw.hwnd() != nullptr, "NotifyWindow cycle 2 recreation reuses registered class");
        nw.destroy();

        SymbolWindow sw;
        Expect(sw.ensureCreated(hInst) && sw.hwnd() != nullptr, "SymbolWindow cycle 1 creation");
        sw.destroy();
        Expect(sw.ensureCreated(hInst) && sw.hwnd() != nullptr, "SymbolWindow cycle 2 recreation reuses registered class");

        // 18 symbol categories dropdown + 10x4 grid + Emoji list paging (T5)
        std::vector<KeyKeySymbolCategory> cats(18);
        for (size_t i = 0; i < cats.size(); ++i) {
            cats[i].name = L"\u985E" + std::to_wstring(i + 1);
            cats[i].isButtonList = true;
            cats[i].items = {L"[" + std::to_wstring(i + 1) + L"]"};
        }
        std::wstring chosenSymbol;
        sw.setOnSymbolSelected([&](const std::wstring& sym) { chosenSymbol = sym; });
        sw.show(cats, caret, "Dark");
        Expect(sw.isVisible() && sw.categoryDropdownRect().right > sw.categoryDropdownRect().left,
               "SymbolWindow shows full-width category dropdown for 18 categories");

        sw.selectCategory(17, false);
        Expect(sw.selectedCategory() == 17 && !sw.itemRects().empty(),
               "Selecting 18th category selects category 17 and lays out its items");
        if (!sw.itemRects().empty()) {
            RECT item0 = sw.itemRects()[0];
            SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON,
                         MAKELPARAM((item0.left + item0.right) / 2, (item0.top + item0.bottom) / 2));
            SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0,
                         MAKELPARAM((item0.left + item0.right) / 2, (item0.top + item0.bottom) / 2));
            Expect(chosenSymbol == L"[18]" && sw.isVisible(),
                   "Clicking symbol in 18th category emits expected item and stays open");
        }

        // Built-in cooked KeyKeyLexicon.klm SymbolWindow 10x4 grid & Emoji list paging:
        // - Greek (48 items) pages across 40 items/page (page 2 reaches index 47 = ω)
        // - Hiragana (87 items) pages across 40 items/page (page 3 reaches index 86 = ゞ)
        // - Emoticons (74 items) scrolls in list mode & commits via [Send] button
        KeyKeyEngineRuntime cookedRt(dataDir, (tempUser / "sym_paging").wstring(), "zh_HK", false);
        auto realCats = cookedRt.symbolCategories();
        size_t greekIdx = realCats.size();
        size_t hiraIdx = realCats.size();
        size_t emojiIdx = realCats.size();
        for (size_t i = 0; i < realCats.size(); ++i) {
            if (realCats[i].name == L"\u5E0C\u81D8\u5B57\u6BCD") {
                greekIdx = i;
            } else if (realCats[i].name == L"\u5E73\u5047\u540D") {
                hiraIdx = i;
            } else if (realCats[i].name == L"\u984F\u6587\u5B57") {
                emojiIdx = i;
            }
        }
        Expect(greekIdx < realCats.size() && realCats[greekIdx].items.size() == 48,
               "Cooked KeyKeyLexicon.klm contains 48 Greek symbol buttons");
        Expect(hiraIdx < realCats.size() && realCats[hiraIdx].items.size() == 87,
               "Cooked KeyKeyLexicon.klm contains 87 Hiragana symbol buttons");
        Expect(emojiIdx < realCats.size() && realCats[emojiIdx].items.size() == 74,
               "Cooked KeyKeyLexicon.klm contains 74 canned emoticons");

        if (greekIdx < realCats.size()) {
            chosenSymbol.clear();
            sw.show(realCats, caret, "Light");
            sw.selectCategory(greekIdx, false);
            Expect(sw.selectedCategory() == greekIdx && sw.itemsPerPage() == 40 &&
                   sw.nextItemPageRect().right > sw.nextItemPageRect().left,
                   "Greek category (48 items) renders compact 10x4 grid with pager");
            RECT nextItemBtn = sw.nextItemPageRect();
            SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((nextItemBtn.left + nextItemBtn.right) / 2, (nextItemBtn.top + nextItemBtn.bottom) / 2));
            SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((nextItemBtn.left + nextItemBtn.right) / 2, (nextItemBtn.top + nextItemBtn.bottom) / 2));
            const auto& visGreek = sw.visibleItemIndices();
            Expect(visGreek.size() == 8 && visGreek.front() == 40 && visGreek.back() == 47,
                   "Greek page 2 reaches trailing indices 40..47");
            if (!sw.itemRects().empty()) {
                RECT lastGreek = sw.itemRects().back();
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((lastGreek.left + lastGreek.right) / 2, (lastGreek.top + lastGreek.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((lastGreek.left + lastGreek.right) / 2, (lastGreek.top + lastGreek.bottom) / 2));
                Expect(chosenSymbol == L"\u03C9", "Clicking final Greek item emits ω");
            }
        }

        if (hiraIdx < realCats.size()) {
            chosenSymbol.clear();
            sw.show(realCats, caret, "Light");
            sw.selectCategory(hiraIdx, false);
            Expect(sw.selectedCategory() == hiraIdx &&
                   sw.nextItemPageRect().right > sw.nextItemPageRect().left &&
                   sw.itemsPerPage() == 40,
                   "Hiragana category (87 items) displays 10x4 pager with 40 items per page");
            for (int p = 0; p < 2; ++p) {
                RECT nextItemBtn = sw.nextItemPageRect();
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((nextItemBtn.left + nextItemBtn.right) / 2, (nextItemBtn.top + nextItemBtn.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((nextItemBtn.left + nextItemBtn.right) / 2, (nextItemBtn.top + nextItemBtn.bottom) / 2));
            }
            const auto& visHira = sw.visibleItemIndices();
            Expect(visHira.size() == 7 && visHira.front() == 80 && visHira.back() == 86,
                   "Clicking next item page twice in Hiragana reaches trailing items (indices 80..86)");
            if (!sw.itemRects().empty()) {
                RECT lastHira = sw.itemRects().back();
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((lastHira.left + lastHira.right) / 2, (lastHira.top + lastHira.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((lastHira.left + lastHira.right) / 2, (lastHira.top + lastHira.bottom) / 2));
                Expect(chosenSymbol == realCats[hiraIdx].items.back(),
                       "Clicking paged final Hiragana item emits trailing character (ゞ)");
            }
        }

        if (emojiIdx < realCats.size()) {
            chosenSymbol.clear();
            sw.show(realCats, caret, "Dark");
            sw.selectCategory(emojiIdx, false);
            Expect(sw.selectedCategory() == emojiIdx && sw.itemsPerPage() >= 4 &&
                   sw.sendButtonRect().right > sw.sendButtonRect().left,
                   "Emoticons category (74 items) uses scrollable list mode with [Send] button");
            for (int w = 0; w < 30; ++w) {
                SendMessageW(sw.hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(static_cast<short>(-WHEEL_DELTA))), 0);
            }
            const auto& visEmoji = sw.visibleItemIndices();
            Expect(!visEmoji.empty() && visEmoji.back() == 73,
                   "WM_MOUSEWHEEL scrolling reaches final emoticon row (index 73)");
            if (!sw.itemRects().empty()) {
                RECT lastEmoji = sw.itemRects().back();
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((lastEmoji.left + lastEmoji.right) / 2, (lastEmoji.top + lastEmoji.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((lastEmoji.left + lastEmoji.right) / 2, (lastEmoji.top + lastEmoji.bottom) / 2));
                RECT sendBtn = sw.sendButtonRect();
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((sendBtn.left + sendBtn.right) / 2, (sendBtn.top + sendBtn.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((sendBtn.left + sendBtn.right) / 2, (sendBtn.top + sendBtn.bottom) / 2));
                Expect(chosenSymbol == realCats[emojiIdx].items.back(),
                       "Selecting final scrolled emoticon and clicking [Send] emits exact trailing emoticon");
            }
        }

        sw.destroy();
    }

    // 7. T9d & T9e: EditSession bad_alloc handling and DisplayAttribute Skip + SetAttributeInfo persistence
    {
        int badAllocCalls = 0;
        auto* throwingSession = new KeyKeyEditSession([&](TfEditCookie) -> HRESULT {
            ++badAllocCalls;
            throw std::bad_alloc();
        });
        Expect(throwingSession->DoEditSession(1) == E_OUTOFMEMORY && badAllocCalls == 1,
               "KeyKeyEditSession catches std::bad_alloc and returns E_OUTOFMEMORY without retry");
        throwingSession->Release();

        auto* passthroughSession = new KeyKeyEditSession([](TfEditCookie) -> HRESULT {
            return E_ACCESSDENIED;
        });
        Expect(passthroughSession->DoEditSession(1) == E_ACCESSDENIED,
               "KeyKeyEditSession returns callback HRESULT unchanged");
        passthroughSession->Release();

        auto* service = new KeyKeyTextService();
        IEnumTfDisplayAttributeInfo* en = nullptr;
        Expect(SUCCEEDED(service->EnumDisplayAttributeInfo(&en)) && en != nullptr,
               "EnumDisplayAttributeInfo created for Skip tests");
        if (en) {
            Expect(en->Skip(2) == S_OK, "DisplayAttribute Skip(2) from index 0 returns S_OK");
            ITfDisplayAttributeInfo* item = nullptr;
            ULONG fetched = 0;
            Expect(en->Next(1, &item, &fetched) == S_FALSE && fetched == 0,
                   "Next after Skip(2) returns S_FALSE with 0 items");
            en->Reset();
            Expect(en->Skip(1) == S_OK, "DisplayAttribute Skip(1) returns S_OK");
            Expect(en->Skip(ULONG_MAX) == S_FALSE,
                   "DisplayAttribute Skip(ULONG_MAX) from index 1 avoids unsigned overflow and returns S_FALSE");
            Expect(en->Next(1, &item, &fetched) == S_FALSE && fetched == 0,
                   "Index remains at end (2) after Skip(ULONG_MAX)");
            en->Release();
        }

        ITfDisplayAttributeInfo* info1 = nullptr;
        Expect(SUCCEEDED(service->GetDisplayAttributeInfo(GUID_KeyKeyDisplayAttrInput, &info1)) && info1 != nullptr,
               "GetDisplayAttributeInfo returns input attribute");
        if (info1) {
            TF_DISPLAYATTRIBUTE custom = KeyKeyDisplayAttributeInfo::InputDefaultAttribute();
            custom.lsStyle = TF_LS_DASH;
            custom.fBoldLine = TRUE;
            Expect(SUCCEEDED(info1->SetAttributeInfo(&custom)), "SetAttributeInfo succeeds");

            ITfDisplayAttributeInfo* info2 = nullptr;
            Expect(SUCCEEDED(service->GetDisplayAttributeInfo(GUID_KeyKeyDisplayAttrInput, &info2)) && info2 != nullptr,
                   "Fresh GetDisplayAttributeInfo succeeds");
            if (info2) {
                TF_DISPLAYATTRIBUTE readBack = {};
                Expect(SUCCEEDED(info2->GetAttributeInfo(&readBack)) &&
                       readBack.lsStyle == TF_LS_DASH && readBack.fBoldLine == TRUE,
                       "SetAttributeInfo customization persists across fresh GetDisplayAttributeInfo lookups");
                info2->Release();
            }

            IEnumTfDisplayAttributeInfo* enCheck = nullptr;
            if (SUCCEEDED(service->EnumDisplayAttributeInfo(&enCheck)) && enCheck) {
                ITfDisplayAttributeInfo* enumerated[2] = {};
                ULONG fetched = 0;
                if (SUCCEEDED(enCheck->Next(2, enumerated, &fetched)) && fetched == 2) {
                    TF_DISPLAYATTRIBUTE enumAttr0 = {}, enumAttr1 = {};
                    enumerated[0]->GetAttributeInfo(&enumAttr0);
                    enumerated[1]->GetAttributeInfo(&enumAttr1);
                    Expect(enumAttr0.lsStyle == TF_LS_DASH && enumAttr1.lsStyle == TF_LS_SOLID,
                           "SetAttributeInfo customization is visible in EnumDisplayAttributeInfo without affecting target attribute");
                    for (ULONG i = 0; i < fetched; ++i) enumerated[i]->Release();
                }
                enCheck->Release();
            }

            Expect(SUCCEEDED(info1->Reset()), "DisplayAttribute Reset succeeds");
            ITfDisplayAttributeInfo* info3 = nullptr;
            if (SUCCEEDED(service->GetDisplayAttributeInfo(GUID_KeyKeyDisplayAttrInput, &info3)) && info3) {
                TF_DISPLAYATTRIBUTE restored = {};
                Expect(SUCCEEDED(info3->GetAttributeInfo(&restored)) &&
                       restored.lsStyle == TF_LS_DOT && restored.fBoldLine == FALSE,
                       "DisplayAttribute Reset restores default TF_LS_DOT across fresh lookups");
                info3->Release();
            }
            info1->Release();
        }
        service->Release();
    }

    // 8. T8: Verify Registrar growing path helper, same-bitness upgrade rollback, and idempotent/error unregister under HKCU
    {
        std::wstring selfPath;
        Expect(SUCCEEDED(GetModuleFullPath(nullptr, selfPath)) && !selfPath.empty(),
               "GetModuleFullPath retrieves current executable path cleanly");

        // Verify ARM64X pure-forwarder registration path normalization (remaps KeyKeyTSF_arm64.dll /
        // KeyKeyTSF_x64.dll -> sibling KeyKeyTSF64.dll only when that sibling exists as a regular file).
        {
            const std::filesystem::path canonRoot = tempUser / "registrar_canon_paths";
            const std::filesystem::path withFwdDir = canonRoot / "with_forwarder";
            const std::filesystem::path noFwdDir = canonRoot / "no_forwarder";
            const std::filesystem::path dirCollisionDir = canonRoot / "dir_collision";
            std::filesystem::remove_all(canonRoot, ec);
            std::filesystem::create_directories(withFwdDir, ec);
            std::filesystem::create_directories(noFwdDir, ec);
            std::filesystem::create_directories(dirCollisionDir / "KeyKeyTSF64.dll", ec);
            { std::ofstream(withFwdDir / "KeyKeyTSF64.dll", std::ios::binary) << "fwd"; }
            { std::ofstream(withFwdDir / "KeyKeyTSF_arm64.dll", std::ios::binary) << "arm64"; }
            { std::ofstream(withFwdDir / "KeyKeyTSF_x64.dll", std::ios::binary) << "x64"; }
            { std::ofstream(withFwdDir / "KeyKeyTSF32.dll", std::ios::binary) << "x86"; }
            { std::ofstream(noFwdDir / "KeyKeyTSF_arm64.dll", std::ios::binary) << "arm64"; }
            { std::ofstream(dirCollisionDir / "KeyKeyTSF_arm64.dll", std::ios::binary) << "arm64"; }

            const std::wstring expectedFwd = (withFwdDir / "KeyKeyTSF64.dll").wstring();
            Expect(ResolveCanonicalRegistrationModulePath((withFwdDir / "KeyKeyTSF_arm64.dll").wstring()) == expectedFwd,
                   "Section 8: ResolveCanonicalRegistrationModulePath remaps KeyKeyTSF_arm64.dll to sibling KeyKeyTSF64.dll");
            Expect(ResolveCanonicalRegistrationModulePath((withFwdDir / "KEYKEYTSF_X64.DLL").wstring()) == expectedFwd,
                   "Section 8: ResolveCanonicalRegistrationModulePath remaps KeyKeyTSF_x64.dll (case-insensitive) to sibling KeyKeyTSF64.dll");
            Expect(ResolveCanonicalRegistrationModulePath(expectedFwd) == expectedFwd,
                   "Section 8: ResolveCanonicalRegistrationModulePath leaves KeyKeyTSF64.dll unchanged");
            const std::wstring dll32Path = (withFwdDir / "KeyKeyTSF32.dll").wstring();
            Expect(ResolveCanonicalRegistrationModulePath(dll32Path) == dll32Path,
                   "Section 8: ResolveCanonicalRegistrationModulePath leaves KeyKeyTSF32.dll unchanged");
            const std::wstring standaloneArm64 = (noFwdDir / "KeyKeyTSF_arm64.dll").wstring();
            Expect(ResolveCanonicalRegistrationModulePath(standaloneArm64) == standaloneArm64,
                   "Section 8: ResolveCanonicalRegistrationModulePath leaves standalone KeyKeyTSF_arm64.dll unchanged without sibling forwarder");
            const std::wstring dirCollisionArm64 = (dirCollisionDir / "KeyKeyTSF_arm64.dll").wstring();
            Expect(ResolveCanonicalRegistrationModulePath(dirCollisionArm64) == dirCollisionArm64,
                   "Section 8: ResolveCanonicalRegistrationModulePath ignores directory named KeyKeyTSF64.dll");
            std::filesystem::remove_all(canonRoot, ec);
        }

        std::wstring testSubkey = L"Software\\KeyKeyWin_RegistrarTest_" + std::to_wstring(GetCurrentProcessId());
        HKEY hTestRoot = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, testSubkey.c_str(), 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr, &hTestRoot, nullptr) == ERROR_SUCCESS) {
            std::wstring priorLongPath = L"C:\\Program Files\\KeyKeyWin\\";
            while (priorLongPath.size() <= MAX_PATH + 40) {
                priorLongPath += L"LongSubdirectorySegment\\";
            }
            priorLongPath += L"KeyKeyTSF64.dll";

            Expect(SUCCEEDED(RegisterTextServiceAtRoot(hTestRoot, priorLongPath, [](const std::wstring&) { return S_OK; })),
                   "RegisterTextServiceAtRoot writes >MAX_PATH InprocServer32 path without truncation");

            // Simulate failed same-bitness upgrade to a different DLL path -> must restore priorLongPath!
            std::wstring brokenUpgradePath = L"D:\\BrokenUpgrade\\KeyKeyTSF64.dll";
            HRESULT hrFailedUpgrade = RegisterTextServiceAtRoot(
                hTestRoot, brokenUpgradePath, [](const std::wstring&) { return E_ACCESSDENIED; });
            Expect(hrFailedUpgrade == E_ACCESSDENIED,
                   "RegisterTextServiceAtRoot propagates TSF registration failure");

            wchar_t guidBuf[64] = {};
            StringFromGUID2(CLSID_KeyKeyTextService, guidBuf, ARRAYSIZE(guidBuf));
            std::wstring inprocSub = std::wstring(L"CLSID\\") + guidBuf + L"\\InprocServer32";
            HKEY hInproc = nullptr;
            std::wstring restoredPath;
            std::wstring restoredModel;
            if (RegOpenKeyExW(hTestRoot, inprocSub.c_str(), 0, KEY_READ, &hInproc) == ERROR_SUCCESS) {
                std::vector<wchar_t> buf(priorLongPath.size() + 16, L'\0');
                DWORD cb = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
                if (RegQueryValueExW(hInproc, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf.data()), &cb) == ERROR_SUCCESS) {
                    restoredPath.assign(buf.data());
                }
                wchar_t modelBuf[64] = {};
                DWORD cbModel = sizeof(modelBuf);
                if (RegQueryValueExW(hInproc, L"ThreadingModel", nullptr, nullptr, reinterpret_cast<LPBYTE>(modelBuf), &cbModel) == ERROR_SUCCESS) {
                    restoredModel.assign(modelBuf);
                }
                RegCloseKey(hInproc);
            }
            Expect(restoredPath == priorLongPath && restoredModel == L"Apartment",
                   "Failed same-bitness upgrade restores previous >MAX_PATH InprocServer32 registration intact");

            Expect(FAILED(UnregisterComServerAtRoot(nullptr)),
                   "UnregisterComServerAtRoot propagates substantive cleanup error on invalid registry handle");
            Expect(UnregisterComServerAtRoot(hTestRoot) == S_OK, "First UnregisterComServerAtRoot removes CLSID tree");
            Expect(UnregisterComServerAtRoot(hTestRoot) == S_OK, "Second UnregisterComServerAtRoot treats absent CLSID as S_OK");

            // Verify UnregisterTsfTipTreeAtRoot deletes orphan SOFTWARE\Microsoft\CTF\TIP\{CLSID} skeletons cleanly
            std::wstring tipBase = std::wstring(L"SOFTWARE\\Microsoft\\CTF\\TIP\\") + guidBuf;
            std::wstring tipLang = tipBase + L"\\LanguageProfile\\0x00000c04";
            std::wstring tipCat = tipBase + L"\\Category";
            HKEY hTmp = nullptr;
            LONG langCreateRc = RegCreateKeyExW(hTestRoot, tipLang.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hTmp, nullptr);
            if (hTmp) {
                RegCloseKey(hTmp);
                hTmp = nullptr;
            }
            LONG catCreateRc = RegCreateKeyExW(hTestRoot, tipCat.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hTmp, nullptr);
            if (hTmp) {
                RegCloseKey(hTmp);
                hTmp = nullptr;
            }
            Expect(langCreateRc == ERROR_SUCCESS && catCreateRc == ERROR_SUCCESS,
                   "Fixture created populated CTF\\TIP\\{CLSID} LanguageProfile and Category subkeys");
            Expect(FAILED(UnregisterTsfTipTreeAtRoot(nullptr)),
                   "UnregisterTsfTipTreeAtRoot rejects null registry handle");
            Expect(UnregisterTsfTipTreeAtRoot(hTestRoot) == S_OK,
                   "First UnregisterTsfTipTreeAtRoot removes CTF\\TIP\\{CLSID} skeleton tree");
            HKEY hCheckTip = nullptr;
            LONG tipCheckRc = RegOpenKeyExW(hTestRoot, tipBase.c_str(), 0, KEY_READ, &hCheckTip);
            if (hCheckTip) RegCloseKey(hCheckTip);
            Expect(tipCheckRc == ERROR_FILE_NOT_FOUND || tipCheckRc == ERROR_PATH_NOT_FOUND,
                   "CTF\\TIP\\{CLSID} skeleton tree no longer exists after UnregisterTsfTipTreeAtRoot");
            Expect(UnregisterTsfTipTreeAtRoot(hTestRoot) == S_OK,
                   "Second UnregisterTsfTipTreeAtRoot treats absent CTF\\TIP tree as S_OK");

            // Wave 2B B-17: Verify explicit KEY_WOW64_64KEY CTF\TIP\{CLSID} tree creation & removal
            // works cleanly from both x64 and x86 (WOW64) test binaries using a least-privilege KEY_READ root handle.
            HKEY hTip64 = nullptr;
            LONG create64Rc = RegCreateKeyExW(
                hTestRoot, tipLang.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hTip64, nullptr);
            if (hTip64) {
                RegCloseKey(hTip64);
                hTip64 = nullptr;
            }
            Expect(create64Rc == ERROR_SUCCESS,
                   "Wave 2B B-17: Created explicit KEY_WOW64_64KEY CTF\\TIP\\{CLSID} fixture");
            HKEY hTestRootReadOnly = nullptr;
            LONG roRootRc = RegOpenKeyExW(HKEY_CURRENT_USER, testSubkey.c_str(), 0, KEY_READ, &hTestRootReadOnly);
            Expect(roRootRc == ERROR_SUCCESS && hTestRootReadOnly != nullptr,
                   "Wave 2B B-17: Opened least-privilege KEY_READ root handle");
            Expect(UnregisterTsfTipTreeAtRoot(hTestRootReadOnly) == S_OK,
                   "Wave 2B B-17: UnregisterTsfTipTreeAtRoot deletes KEY_WOW64_64KEY CTF\\TIP tree via KEY_READ root handle");
            if (hTestRootReadOnly) RegCloseKey(hTestRootReadOnly);
            HKEY hCheckTip64 = nullptr;
            LONG check64Rc = RegOpenKeyExW(hTestRoot, tipBase.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hCheckTip64);
            if (hCheckTip64) RegCloseKey(hCheckTip64);
            Expect(check64Rc == ERROR_FILE_NOT_FOUND || check64Rc == ERROR_PATH_NOT_FOUND,
                   "Wave 2B B-17: KEY_WOW64_64KEY CTF\\TIP tree completely removed (zero residue on x86/x64)");

            // Wave 2B B-18: Verify isolated Classes root registration/unregistration works through a
            // least-privilege KEY_READ parent handle (mirroring TrustedInstaller HKLM\SOFTWARE\Classes)
            // and is unaffected by a separate conflicting shadow Classes root (HKCU\Software\Classes).
            HKEY hMachineSimInit = nullptr;
            HKEY hMachineSimRo = nullptr;
            HKEY hShadowSim = nullptr;
            if (RegCreateKeyExW(hTestRoot, L"MachineClassesSim\\CLSID", 0, nullptr, REG_OPTION_NON_VOLATILE,
                                KEY_WRITE, nullptr, &hMachineSimInit, nullptr) == ERROR_SUCCESS &&
                RegOpenKeyExW(hTestRoot, L"MachineClassesSim", 0, KEY_READ, &hMachineSimRo) == ERROR_SUCCESS &&
                RegCreateKeyExW(hTestRoot, L"ShadowHkcuClassesSim", 0, nullptr, REG_OPTION_NON_VOLATILE,
                                KEY_ALL_ACCESS, nullptr, &hShadowSim, nullptr) == ERROR_SUCCESS) {
                Expect(SUCCEEDED(RegisterTextServiceAtRoot(hShadowSim, L"C:\\Shadow\\StaleKeyKeyTSF.dll",
                                                           [](const std::wstring&) { return S_OK; })),
                       "Wave 2B B-18: Seeded conflicting shadow Classes registration");
                Expect(SUCCEEDED(RegisterTextServiceAtRoot(hMachineSimRo, L"C:\\Program Files\\KeyKeyWin\\runtime-new\\KeyKeyTSF64.dll",
                                                           [](const std::wstring&) { return S_OK; })),
                       "Wave 2B B-18: Machine Classes registration succeeds via KEY_READ parent handle independently of shadow root");
                Expect(UnregisterComServerAtRoot(hMachineSimRo) == S_OK,
                       "Wave 2B B-18: UnregisterComServerAtRoot removes machine Classes CLSID cleanly via KEY_READ parent handle");
                HKEY hShadowCheck = nullptr;
                LONG shadowCheckRc = RegOpenKeyExW(hShadowSim, inprocSub.c_str(), 0, KEY_READ, &hShadowCheck);
                if (hShadowCheck) RegCloseKey(hShadowCheck);
                Expect(shadowCheckRc == ERROR_SUCCESS,
                       "Wave 2B B-18: Explicit machine Classes unregistration leaves unrelated shadow root isolated");
            }
            if (hMachineSimInit) RegCloseKey(hMachineSimInit);
            if (hMachineSimRo) RegCloseKey(hMachineSimRo);
            if (hShadowSim) RegCloseKey(hShadowSim);

            RegCloseKey(hTestRoot);
        }
        RegDeleteTreeW(HKEY_CURRENT_USER, testSubkey.c_str());
    }

    // 9. T6 + T9b + T9c + T4 + T7a/T7b/T7c/T7d + T9a: End-to-end KeyKeyTextService lifecycle & edit-session tests
    {
        MockThreadMgr tm;

        // T6: ActivateEx must fail before advising sinks when KeyKey.db is missing/invalid, and recover once fixed
        std::filesystem::path badDataDir = tempUser / "empty_bad_data";
        std::filesystem::create_directories(badDataDir, ec);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", badDataDir.wstring().c_str());
        {
            auto* badSvc = new KeyKeyTextService();
            HRESULT hrBad = badSvc->ActivateEx(&tm, 1, 0);
            Expect(FAILED(hrBad) && tm.threadMgrSinkCount == 0 && tm.keyEventSinkCount == 0,
                   "ActivateEx fails with E_FAIL before advising sinks when KeyKey.db is missing");
            badSvc->Release();
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());

        // T9b & T9c: UILess / Secure mode gating
        {
            auto* uiLessSvc = new KeyKeyTextService();
            Expect(SUCCEEDED(uiLessSvc->ActivateEx(&tm, 1, TF_TMF_UIELEMENTENABLEDONLY)),
                   "ActivateEx succeeds after restoring valid KEYKEYWIN_DATA_DIR (failed runtime was released)");
            Expect(!uiLessSvc->isSymbolPickerAvailable() && !tm.hasPreservedKey(GUID_KeyKeyPreservedKey_Symbol),
                   "UILess mode omits Ctrl+Alt+, preserved key when SymbolWindow is unavailable");

            BYTE savedKeys[256] = {};
            GetKeyboardState(savedKeys);
            BYTE ctrlAltKeys[256] = {};
            ctrlAltKeys[VK_CONTROL] = 0x80;
            ctrlAltKeys[VK_MENU] = 0x80;
            SetKeyboardState(ctrlAltKeys);
            BOOL eaten = TRUE;
            uiLessSvc->OnTestKeyDown(nullptr, VK_OEM_COMMA, 0, &eaten);
            Expect(eaten == FALSE, "UILess OnTestKeyDown does not eat Ctrl+Alt+,");
            eaten = TRUE;
            uiLessSvc->OnKeyDown(nullptr, VK_OEM_COMMA, 0, &eaten);
            Expect(eaten == FALSE, "UILess OnKeyDown does not eat Ctrl+Alt+,");
            SetKeyboardState(savedKeys);

            if (tm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(tm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    MockTfMenu menu;
                    Expect(SUCCEEDED(lbBtn->InitMenu(&menu)), "LangBarButton::InitMenu succeeds in UILess mode");
                    bool foundGrayedSymbol = false;
                    for (const auto& mi : menu.items) {
                        if (mi.id == 1004) {
                            foundGrayedSymbol = ((mi.flags & TF_LBMENUF_GRAYED) != 0);
                        }
                    }
                    Expect(foundGrayedSymbol, "LangBarButton::InitMenu grays out symbol picker action in UILess mode");
                    lbBtn->Release();
                }
            }
            uiLessSvc->Deactivate();
            uiLessSvc->Release();

            auto* secureSvc = new KeyKeyTextService();
            Expect(SUCCEEDED(secureSvc->ActivateEx(&tm, 1, TF_TMF_SECUREMODE)), "ActivateEx succeeds in secure mode");
            Expect(secureSvc->Show(nullptr, kKeyKeyLangId, GUID_KeyKeyProfile) == E_ACCESSDENIED,
                   "ITfFnConfigure::Show propagates E_ACCESSDENIED failure in secure mode");
            secureSvc->Deactivate();
            secureSvc->Release();
        }

        // Desktop activation + T2 repeated Deactivate/Activate + T4 UIElement::Show(FALSE) + T7a/b/c/d + T9a
        {
            auto* svc = new KeyKeyTextService();
            Expect(SUCCEEDED(svc->ActivateEx(&tm, 1, 0)) && svc->isSymbolPickerAvailable() &&
                   tm.hasPreservedKey(GUID_KeyKeyPreservedKey_Symbol),
                   "Desktop ActivateEx enables symbol picker and registers Ctrl+Alt+, preserved key");
            svc->Deactivate();
            Expect(SUCCEEDED(svc->ActivateEx(&tm, 1, 0)) && svc->isSymbolPickerAvailable(),
                   "Second ActivateEx after Deactivate recreates popup windows cleanly");

            MockEditableTfContext editCtx;

            // T7b: StartComposition returning S_OK with null ITfComposition* automatically falls back
            //      to InputBufferWindow in desktop mode (preserving engine state & candidates) and commits via InsertTextAtSelection!
            editCtx.backend.rejectStartCompositionNullOk = true;
            KeyKeyStepResult rejectedStep;
            rejectedStep.handled = true;
            rejectedStep.composingText = L"\u4F60";
            rejectedStep.readingRangeUtf16 = {0, 1};
            rejectedStep.candidateVisible = true;
            rejectedStep.candidates = {L"\u4F60", L"\u59B3"};
            rejectedStep.allCandidates = rejectedStep.candidates;
            Expect(svc->engineSessionForTest() != nullptr, "Desktop ActivateEx initialized engine session");
            if (svc->engineSessionForTest()) {
                svc->engineSessionForTest()->handleOVKey('u', 0); // prime engine composition ("ㄧ")
            }
            Expect(svc->engineSessionForTest() && svc->engineSessionForTest()->isComposing(), "Engine session has active composition before StartComposition fallback");
            HRESULT hrReject = svc->applyStepResultForTest(&editCtx, rejectedStep);
            Expect(SUCCEEDED(hrReject) &&
                   svc->isUsingFloatingInputBufferForTest() &&
                   svc->inputBufferWindowForTest().isVisible() &&
                   svc->engineSessionForTest()->isComposing() &&
                   svc->candidateWindowForTest().isVisible(),
                   "Desktop StartComposition rejection falls back cleanly to InputBufferWindow + CandidateWindow");
            // Commit via floating buffer path -> inserts text at selection and hides InputBufferWindow
            KeyKeyStepResult commitAfterFallback;
            commitAfterFallback.handled = true;
            commitAfterFallback.committedText = L"\u4F60";
            size_t commitsBeforeFallback = editCtx.backend.committedHistory.size();
            Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, commitAfterFallback)) &&
                   !svc->isUsingFloatingInputBufferForTest() &&
                   !svc->inputBufferWindowForTest().isVisible() &&
                   editCtx.backend.committedHistory.size() > commitsBeforeFallback &&
                   editCtx.backend.committedHistory.back() == L"\u4F60",
                   "Floating InputBufferWindow fallback commits via InsertTextAtSelection and hides cleanly");
            svc->engineSessionForTest()->clearComposition();
            editCtx.backend.rejectStartCompositionNullOk = false;

            // T4: UIElement::Show(FALSE) hides native CandidateWindow and persists across candidate updates
            KeyKeyStepResult candStep1;
            candStep1.handled = true;
            candStep1.composingText = L"\u4F60";
            candStep1.candidateVisible = true;
            candStep1.candidates = {L"\u4F60", L"\u59B3"};
            candStep1.allCandidates = candStep1.candidates;
            candStep1.candidatesPerPage = 8;
            candStep1.pageCount = 1;
            Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, candStep1)) &&
                   svc->candidateWindowForTest().isVisible() &&
                   tm.activeUIElement != nullptr,
                   "Candidate presentation shows native CandidateWindow and begins UIElement");

            Expect(SUCCEEDED(tm.activeUIElement->Show(FALSE)) && !svc->candidateWindowForTest().isVisible(),
                   "ITfUIElement::Show(FALSE) immediately hides native CandidateWindow");

            KeyKeyStepResult candStep2 = candStep1;
            candStep2.candidates = {L"\u4F60", L"\u59B3", L"\u64EC"};
            candStep2.allCandidates = candStep2.candidates;
            candStep2.highlightedCandidateIndex = 1;
            Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, candStep2)), "Candidate update step succeeds");
            BOOL uiShown = TRUE;
            tm.activeUIElement->IsShown(&uiShown);
            UINT uiCount = 0;
            svc->candidateUIElementForTest()->GetCount(&uiCount);
            Expect(!svc->candidateWindowForTest().isVisible() && uiShown == FALSE && uiCount == 3,
                   "Subsequent candidate update preserves Show(FALSE) hidden window while publishing updated candidate list");

            Expect(SUCCEEDED(tm.activeUIElement->Show(TRUE)) && svc->candidateWindowForTest().isVisible(),
                   "ITfUIElement::Show(TRUE) re-shows native CandidateWindow with latest candidates");

            // T7d: Non-clearing actions (Shift+Space, Ctrl+Alt+S, Ctrl+Alt+,) mid-composition keep preedit & candidates intact
            for (const auto& im : svc->availableInputMethods()) {
                if (im.identifier.find("SmartMandarin") != std::string::npos) {
                    svc->selectInputMethodFromLangBar(im.identifier);
                    break;
                }
            }
            BYTE plainKeys[256] = {};
            svc->applyStepResultForTest(&editCtx, svc->engineSessionForTest()->handleVirtualKey('S', 0, plainKeys, false, false));
            svc->applyStepResultForTest(&editCtx, svc->engineSessionForTest()->handleVirtualKey('U', 0, plainKeys, false, false));
            svc->applyStepResultForTest(&editCtx, svc->engineSessionForTest()->handleVirtualKey('3', 0, plainKeys, false, false));
            KeyKeyStepResult ovPrime = svc->engineSessionForTest()->handleVirtualKey(VK_DOWN, 0, plainKeys, false, false);
            svc->applyStepResultForTest(&editCtx, ovPrime);
            Expect(svc->engineSessionForTest()->isComposing() &&
                   !editCtx.backend.currentComposingText.empty() &&
                   svc->candidateWindowForTest().isVisible(),
                   "Engine session primed with real SmartMandarin preedit and candidate popup for T7d");
            std::wstring preeditBefore = editCtx.backend.currentComposingText;
            int endCountBefore = editCtx.backend.endCompositionCount;
            BOOL preservedEaten = FALSE;
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_FullWidth, &preservedEaten);
            Expect(editCtx.backend.currentComposingText == preeditBefore &&
                   editCtx.backend.endCompositionCount == endCountBefore &&
                   svc->candidateWindowForTest().isVisible(),
                   "Shift+Space mid-composition preserves active preedit and candidate popup");
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_SimpToggle, &preservedEaten);
            Expect(editCtx.backend.currentComposingText == preeditBefore &&
                   editCtx.backend.endCompositionCount == endCountBefore &&
                   svc->candidateWindowForTest().isVisible(),
                   "Ctrl+Alt+S mid-composition preserves active preedit and candidate popup");
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_SymbolTable, &preservedEaten);
            Expect(editCtx.backend.currentComposingText == preeditBefore &&
                   editCtx.backend.endCompositionCount == endCountBefore &&
                   svc->candidateWindowForTest().isVisible() &&
                   svc->symbolWindowForTest().isVisible(),
                   "Ctrl+Alt+. mid-composition opens SymbolWindow while preserving active preedit and candidate popup");
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_Symbol, &preservedEaten);
            Expect(svc->punctuationKeyboardWindowForTest().isVisible(),
                   "Ctrl+Alt+, opens PunctuationKeyboardWindow");
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_Symbol, &preservedEaten);
            Expect(!svc->punctuationKeyboardWindowForTest().isVisible(),
                   "Second Ctrl+Alt+, toggles PunctuationKeyboardWindow closed");
            // Restore modes toggled above
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_FullWidth, &preservedEaten);
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_SimpToggle, &preservedEaten);

            // Close symbol popup on first Escape, dismiss candidates on second Escape, cancel preedit on third Escape
            BOOL escEaten = FALSE;
            svc->OnKeyDown(&editCtx, VK_ESCAPE, 0, &escEaten); // closes SymbolWindow
            svc->OnKeyDown(&editCtx, VK_ESCAPE, 0, &escEaten); // closes SmartMandarin candidate list
            svc->OnKeyDown(&editCtx, VK_ESCAPE, 0, &escEaten); // cancels composition preedit
            Expect(!svc->engineSessionForTest()->isComposing() &&
                   editCtx.backend.currentComposingText.empty() &&
                   !svc->candidateWindowForTest().isVisible(),
                   "Actual Escape cancellation still clears inline preedit and hides candidate popup");

            // T3: Verify LangBarButton left-click OnClick toggle and Win32 right-click popup menu builder
            if (tm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(tm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    bool beforeAlpha = svc->isAlphanumericMode();
                    POINT pt = {};
                    RECT rc = {};
                    Expect(SUCCEEDED(lbBtn->OnClick(TF_LBI_CLK_LEFT, pt, &rc)) &&
                           svc->isAlphanumericMode() != beforeAlpha,
                           "LangBarButton left-click toggles alphanumeric mode cleanly");
                    lbBtn->OnClick(TF_LBI_CLK_LEFT, pt, &rc); // restore Chinese mode

                    auto* concreteBtn = static_cast<KeyKeyLangBarButton*>(lbBtn);
                    HMENU hPopup = concreteBtn->buildWin32PopupMenu();
                    int itemCount = hPopup ? GetMenuItemCount(hPopup) : -1;
                    Expect(hPopup != nullptr && itemCount >= 8,
                           "LangBarButton::buildWin32PopupMenu builds native Win32 tray context menu");
                    if (hPopup) {
                        MENUITEMINFOW prefInfo = {};
                        prefInfo.cbSize = sizeof(prefInfo);
                        prefInfo.fMask = MIIM_ID | MIIM_STATE;
                        Expect(GetMenuItemInfoW(hPopup, 1006, FALSE, &prefInfo) != FALSE,
                               "Win32 tray popup menu contains Preferences entry (ID 1006)");
                        DestroyMenu(hPopup);
                    }
                    lbBtn->Release();
                }
            }

            // Win11 async layout (TS_E_NOLAYOUT -> ITfTextLayoutSink::OnLayoutChange) and cursor-range GetTextExt
            {
                editCtx.backend.provideActiveView = true;
                editCtx.backend.returnNoLayout = false;
                editCtx.backend.layoutRect = RECT{410, 290, 412, 314};
                editCtx.backend.lastTextExtStart = -1;
                editCtx.backend.lastTextExtEnd = -1;

                KeyKeyStepResult cursorStep;
                cursorStep.handled = true;
                cursorStep.composingText = L"\u4F60\u597D\u53F0\u7063";
                cursorStep.cursorIndex = 2;
                cursorStep.candidateVisible = true;
                cursorStep.candidates = {L"\u53F0\u7063", L"\u81FA\u7063"};
                cursorStep.allCandidates = cursorStep.candidates;
                cursorStep.candidatesPerPage = 8;
                cursorStep.pageCount = 1;
                Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, cursorStep)),
                       "Async-layout baseline step succeeds");
                Expect(editCtx.backend.lastTextExtStart == 2 && editCtx.backend.lastTextExtEnd == 2,
                       "GetTextExt queries exact caretRange at cursorIndex (2) instead of full compRange (0..4)");
                Expect(svc->hasValidCaretRectForTest() &&
                       svc->lastCaretRectForTest().left == 410 &&
                       svc->lastCaretRectForTest().top == 290,
                       "Measured GetTextExt updates m_lastCaretRect to (410, 290)");
                Expect(editCtx.layoutSink != nullptr,
                       "KeyKeyTextService advises ITfTextLayoutSink on active ITfContext");

                // Simulate Chromium / WinUI 3 returning TS_E_NOLAYOUT during DoEditSession
                editCtx.backend.returnNoLayout = true;
                cursorStep.cursorIndex = 3;
                Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, cursorStep)),
                       "TS_E_NOLAYOUT during DoEditSession does not fail edit session");
                Expect(svc->lastCaretRectForTest().left == 410 && svc->lastCaretRectForTest().top == 290,
                       "TS_E_NOLAYOUT preserves last valid caret rect instead of overwriting with (0, 0) fallback");

                // Host finishes async layout and fires ITfTextLayoutSink::OnLayoutChange
                editCtx.backend.returnNoLayout = false;
                editCtx.backend.layoutRect = RECT{620, 440, 622, 464};
                if (editCtx.layoutSink) {
                    Expect(SUCCEEDED(editCtx.layoutSink->OnLayoutChange(&editCtx, TF_LC_CHANGE, nullptr)),
                           "ITfTextLayoutSink::OnLayoutChange succeeds");
                }
                Expect(svc->lastCaretRectForTest().left == 620 && svc->lastCaretRectForTest().top == 440,
                       "OnLayoutChange re-queries caretRange via TF_ES_READ and updates caret rect to (620, 440)");
                RECT candWinRc = {};
                if (svc->candidateWindowForTest().hwnd()) {
                    GetWindowRect(svc->candidateWindowForTest().hwnd(), &candWinRc);
                }
                Expect(svc->candidateWindowForTest().isVisible() && candWinRc.left > 0 && candWinRc.top > 0,
                       "CandidateWindow repositions cleanly on OnLayoutChange without pinning to (0, 0)");

                // Detached foreign composition termination must not clear current active composition or CandidateWindow
                {
                    EditableDocBackend detachedBackend;
                    auto* detachedComp = new MockTfComposition(&detachedBackend);
                    svc->OnCompositionTerminated(1, detachedComp);
                    detachedComp->Release();
                    Expect(svc->hasActiveCompositionForTest() && svc->candidateWindowForTest().isVisible(),
                           "OnCompositionTerminated for detached composition leaves active composition and CandidateWindow intact");
                }

                // Clean up composition before T7a tests below
                KeyKeyStepResult clearLayoutComp;
                clearLayoutComp.handled = true;
                svc->applyStepResultForTest(&editCtx, clearLayoutComp);
                editCtx.backend.provideActiveView = false;
            }

            // Re-establish an active inline composition so T7a tests commit replacement over an active m_composition
            KeyKeyStepResult reopenComp;
            reopenComp.handled = true;
            reopenComp.composingText = L"\u4F60\u597D";
            svc->applyStepResultForTest(&editCtx, reopenComp);
            endCountBefore = editCtx.backend.endCompositionCount;

            // T7a: Failed SetText on commit preserves pending commit and active composition; succeeded SetText never replays on SetSelection failure
            svc->engineSessionForTest()->clearComposition();
            editCtx.backend.failSetText = true;
            KeyKeyStepResult commitStep;
            commitStep.handled = true;
            commitStep.committedText = L"\u4F60\u597D";
            HRESULT hrCommitFail = svc->applyStepResultForTest(&editCtx, commitStep);
            Expect(FAILED(hrCommitFail) &&
                   svc->pendingCommitText() == L"\u4F60\u597D" &&
                   editCtx.backend.endCompositionCount == endCountBefore,
                   "Failed SetText preserves pending commit text without ending active composition");

            editCtx.backend.failSetText = false;
            editCtx.backend.failSetSelection = true;
            KeyKeyStepResult retryFlushStep;
            retryFlushStep.handled = true;
            HRESULT hrFlush = svc->applyStepResultForTest(&editCtx, retryFlushStep);
            Expect(SUCCEEDED(hrFlush) &&
                   svc->pendingCommitText().empty() &&
                   !editCtx.backend.committedHistory.empty() &&
                   editCtx.backend.committedHistory.back() == L"\u4F60\u597D" &&
                   editCtx.backend.endCompositionCount == endCountBefore + 1,
                   "Succeeded SetText marks text committed immediately even when SetSelection fails");
            editCtx.backend.failSetSelection = false;

            size_t commitsBeforeNoop = editCtx.backend.committedHistory.size();
            KeyKeyStepResult postFlushComposing;
            postFlushComposing.handled = true;
            postFlushComposing.composingText = L"\u3108";
            svc->applyStepResultForTest(&editCtx, postFlushComposing);
            KeyKeyStepResult cancelStep;
            cancelStep.handled = true;
            svc->applyStepResultForTest(&editCtx, cancelStep);
            // Note: MockTfComposition::EndComposition records non-empty composingText; cancelStep sets L"" before EndComposition so committedHistory count stays unchanged
            Expect(editCtx.backend.committedHistory.size() == commitsBeforeNoop,
                   "Committed text is never replayed on subsequent edit sessions");

            // T7c: Synchronous write blocked with TF_E_SYNCHRONOUS retains commit (U+3000) and commits via async fallback
            editCtx.backend.blockSyncAndQueueAsync = true;
            KeyKeyStepResult fwSpaceStep;
            fwSpaceStep.handled = true;
            fwSpaceStep.committedText = L"\u3000";
            HRESULT hrDeferred = svc->applyStepResultForTest(&editCtx, fwSpaceStep);
            Expect(hrDeferred == TF_S_ASYNC &&
                   svc->pendingCommitText() == L"\u3000" &&
                   editCtx.backend.queuedAsyncSessions.size() == 1,
                   "TF_E_SYNCHRONOUS retains U+3000 pending commit and queues TF_ES_ASYNCDONTCARE fallback");
            Expect(SUCCEEDED(editCtx.backend.drainOldestAsyncSession()) &&
                   svc->pendingCommitText().empty() &&
                   !editCtx.backend.committedHistory.empty() &&
                   editCtx.backend.committedHistory.back() == L"\u3000",
                   "Draining queued async edit session commits retained U+3000 cleanly");

            // T9a: Superseded deferred async candidate/page callback must not overwrite newer synchronous step
            KeyKeyStepResult staleAsyncStep;
            staleAsyncStep.handled = true;
            staleAsyncStep.composingText = L"\u820A\u9801";
            staleAsyncStep.candidateVisible = true;
            staleAsyncStep.candidates = {L"\u820A"};
            staleAsyncStep.allCandidates = staleAsyncStep.candidates;
            Expect(svc->applyStepResultForTest(&editCtx, staleAsyncStep) == TF_S_ASYNC &&
                   editCtx.backend.queuedAsyncSessions.size() == 1,
                   "Deferred page/composition step queued while synchronous lock is blocked");

            editCtx.backend.blockSyncAndQueueAsync = false;
            KeyKeyStepResult newerSyncStep;
            newerSyncStep.handled = true;
            newerSyncStep.composingText = L"\u65B0\u5B57";
            Expect(SUCCEEDED(svc->applyStepResultForTest(&editCtx, newerSyncStep)) &&
                   editCtx.backend.currentComposingText == L"\u65B0\u5B57",
                   "Newer synchronous edit applies immediately");

            Expect(SUCCEEDED(editCtx.backend.drainOldestAsyncSession()) &&
                   editCtx.backend.currentComposingText == L"\u65B0\u5B57" &&
                   !svc->candidateWindowForTest().isVisible(),
                   "Superseded async edit callback skips stale composition and candidate overwrite");

            svc->Deactivate();
            svc->Release();
        }

        // T9d: m_compositionContext COM ownership, OnPopContext/ensureActiveContext caret reset & context precedence
        {
            auto* svc2 = new KeyKeyTextService();
            Expect(SUCCEEDED(svc2->ActivateEx(&tm, 1, 0)),
                   "ActivateEx succeeds for transient composition context ownership test");

            MockEditableTfContext transientCtx;
            transientCtx.backend.provideActiveView = true;
            transientCtx.backend.layoutRect = RECT{120, 140, 122, 164};

            KeyKeyStepResult transientComp;
            transientComp.handled = true;
            transientComp.composingText = L"\u3105";
            Expect(SUCCEEDED(svc2->applyStepResultForTest(&transientCtx, transientComp)) &&
                   svc2->hasActiveCompositionForTest() &&
                   svc2->hasValidCaretRectForTest() &&
                   transientCtx.refCount() >= 3,
                   "Starting composition on transient context holds owned COM references for m_compositionContext and layout sink");

            Expect(SUCCEEDED(svc2->OnPopContext(&transientCtx)) &&
                   transientCtx.backend.endCompositionCount == 1 &&
                   !svc2->hasActiveCompositionForTest() &&
                   !svc2->hasValidCaretRectForTest() &&
                   transientCtx.refCount() == 1,
                   "OnPopContext ends transient composition, resets caret validity, and releases all COM references cleanly");

            MockEditableTfContext ctxA;
            ctxA.backend.provideActiveView = true;
            ctxA.backend.layoutRect = RECT{210, 230, 212, 254};
            MockEditableTfContext ctxB;

            Expect(SUCCEEDED(svc2->applyStepResultForTest(&ctxA, transientComp)) &&
                   svc2->hasActiveCompositionForTest() &&
                   svc2->hasValidCaretRectForTest() &&
                   ctxA.refCount() >= 3,
                   "Composition on ctxA acquires owned references and valid measured caret rect");

            BOOL eatenSwitch = FALSE;
            Expect(SUCCEEDED(svc2->OnTestKeyDown(&ctxB, 'A', 0, &eatenSwitch)) &&
                   ctxA.backend.endCompositionCount == 1 &&
                   !svc2->hasActiveCompositionForTest() &&
                   !svc2->hasValidCaretRectForTest() &&
                   ctxA.refCount() == 1,
                   "ensureActiveContext switching to ctxB ends ctxA composition via m_compositionContext precedence, resets caret validity, and releases ctxA");

            svc2->Deactivate();
            Expect(ctxB.refCount() == 1, "Deactivate releases remaining active/layout references on ctxB cleanly");
            svc2->Release();
        }
    }

    // 10. Real Windows 11 msctf.dll (CLSID_TF_ThreadMgr) Integration Suite:
    //     Live ActivateEx (forwarding ITfThreadMgr/ITfSource/ITfCompartmentMgr/ITfLangBarItemMgr/ITfUIElementMgr
    //     straight to real msctf.dll while adapting ITfKeystrokeMgr, which msctf.dll restricts to HKLM-registered TIP tokens),
    //     bidirectional OPENCLOSE + INPUTMODE_CONVERSION compartment events, and mid-composition focus switching
    //     across two real msctf.dll ITfDocumentMgr contexts.
    {
        ITfThreadMgr* realTm = nullptr;
        HRESULT hrTm = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_ITfThreadMgr, reinterpret_cast<void**>(&realTm));
        Expect(SUCCEEDED(hrTm) && realTm != nullptr, "Real Windows 11 CLSID_TF_ThreadMgr instantiated via msctf.dll");
        if (realTm) {
            TfClientId realTid = TF_CLIENTID_NULL;
            HRESULT hrActTm = ActivateRealThreadMgrHermetic(realTm, &realTid);
            Expect(SUCCEEDED(hrActTm) && realTid != TF_CLIENTID_NULL, "Real ITfThreadMgr::Activate succeeded");
            if (SUCCEEDED(hrActTm)) {
                auto* adaptedTm = new RealMsctfThreadMgrAdapter(realTm);
                auto* liveSvc = new KeyKeyTextService();
                HRESULT hrTipAct = liveSvc->ActivateEx(adaptedTm, realTid, 0);
                Expect(SUCCEEDED(hrTipAct), "KeyKeyTextService::ActivateEx succeeded against real Windows 11 msctf.dll");
                {
                    ITfActiveLanguageProfileNotifySink* profSink = nullptr;
                    HRESULT hrProfQi = liveSvc->QueryInterface(IID_ITfActiveLanguageProfileNotifySink, reinterpret_cast<void**>(&profSink));
                    Expect(SUCCEEDED(hrProfQi) && profSink != nullptr && liveSvc->hasActiveProfileSinkForTest(),
                           "KeyKeyTextService implements and advises ITfActiveLanguageProfileNotifySink against live Windows 11 msctf.dll");
                    if (profSink) {
                        profSink->Release();
                    }
                }

                if (SUCCEEDED(hrTipAct)) {
                    // Verify bidirectional OPENCLOSE & INPUTMODE_CONVERSION compartments on real ITfCompartmentMgr
                    ITfCompartmentMgr* compMgr = nullptr;
                    if (SUCCEEDED(realTm->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) && compMgr) {
                        auto readCompI4 = [&](REFGUID guid, LONG& outVal) -> bool {
                            ITfCompartment* c = nullptr;
                            if (FAILED(compMgr->GetCompartment(guid, &c)) || !c) return false;
                            VARIANT v;
                            VariantInit(&v);
                            bool ok = (SUCCEEDED(c->GetValue(&v)) && v.vt == VT_I4);
                            if (ok) outVal = v.lVal;
                            VariantClear(&v);
                            c->Release();
                            return ok;
                        };
                        auto writeCompI4 = [&](REFGUID guid, LONG val) -> HRESULT {
                            ITfCompartment* c = nullptr;
                            HRESULT hr = compMgr->GetCompartment(guid, &c);
                            if (FAILED(hr) || !c) return FAILED(hr) ? hr : E_FAIL;
                            VARIANT v;
                            VariantInit(&v);
                            v.vt = VT_I4;
                            v.lVal = val;
                            hr = c->SetValue(realTid, &v);
                            c->Release();
                            return hr;
                        };

                        LONG openVal = -1, convVal = -1;
                        Expect(readCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, openVal) && openVal == 1,
                               "Real msctf.dll OPENCLOSE initialized to 1 (Chinese mode)");
                        Expect(readCompI4(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, convVal) &&
                               (convVal & TF_CONVERSIONMODE_NATIVE) != 0 &&
                               (convVal & TF_CONVERSIONMODE_FULLSHAPE) == 0,
                               "Real msctf.dll INPUTMODE_CONVERSION initialized to TF_CONVERSIONMODE_NATIVE half-width");

                        // Simulate Windows 11 taskbar indicator toggling OPENCLOSE -> 0 (English)
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 0)),
                               "External write to real OPENCLOSE=0 succeeds");
                        convVal = -1;
                        Expect(liveSvc->isAlphanumericMode() &&
                               readCompI4(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, convVal) &&
                               (convVal & TF_CONVERSIONMODE_NATIVE) == 0,
                               "ITfCompartmentEventSink syncs external OPENCLOSE=0 into Alphanumeric mode and INPUTMODE_CONVERSION");

                        // Simulate host app setting INPUTMODE_CONVERSION -> NATIVE | FULLSHAPE
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION,
                                                     TF_CONVERSIONMODE_NATIVE | TF_CONVERSIONMODE_FULLSHAPE)),
                               "External write to real INPUTMODE_CONVERSION=(NATIVE|FULLSHAPE) succeeds");
                        openVal = -1;
                        Expect(!liveSvc->isAlphanumericMode() && liveSvc->isFullWidthMode() &&
                               readCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, openVal) && openVal == 1,
                               "ITfCompartmentEventSink syncs external INPUTMODE_CONVERSION into Chinese + FullWidth and OPENCLOSE=1");

                        // Restore half-width Chinese for typing check below
                        writeCompI4(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, TF_CONVERSIONMODE_NATIVE);
                        Expect(!liveSvc->isAlphanumericMode() && !liveSvc->isFullWidthMode(),
                               "Restored Chinese half-width mode via real INPUTMODE_CONVERSION");

                        // Verify foreign OPENCLOSE=0 on real msctf.dll while KeyKey profile is deactivated
                        // does NOT flip KeyKey into English mode, and switching back restores OPENCLOSE=1.
                        Expect(SUCCEEDED(liveSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE)) &&
                               !liveSvc->isProfileActiveForTest(),
                               "Real msctf.dll OnActivated(KeyKey, FALSE) marks profile inactive");
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 0)),
                               "Real msctf.dll external OPENCLOSE=0 write while KeyKey inactive succeeds");
                        Expect(!liveSvc->isAlphanumericMode(),
                               "Real msctf.dll foreign OPENCLOSE=0 while inactive does NOT flip KeyKey into English mode");
                        Expect(SUCCEEDED(liveSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, TRUE)) &&
                               liveSvc->isProfileActiveForTest(),
                               "Real msctf.dll OnActivated(KeyKey, TRUE) reactivates profile");
                        openVal = -1;
                        Expect(!liveSvc->isAlphanumericMode() &&
                               readCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, openVal) && openVal == 1,
                               "Real msctf.dll OnActivated(KeyKey, TRUE) restores OPENCLOSE=1 (Chinese mode)");

                        // v1.0.36: OnChange ignores foreign-layout OPENCLOSE=0 arriving before OnActivated(FALSE)
                        // when active keyboard profile has already switched away from KeyKey, while honoring genuine toggles.
                        liveSvc->setActiveProfileOverrideForTest(1);
                        liveSvc->setActiveProfileOverrideForTest(0);
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 0)) &&
                               !liveSvc->isAlphanumericMode(),
                               "Section 10 (v1.0.36): Real msctf.dll OnChange ignores foreign-layout OPENCLOSE=0 once active keyboard profile switched away");
                        liveSvc->setActiveProfileOverrideForTest(1);
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 1)) &&
                               SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 0)) &&
                               liveSvc->isAlphanumericMode(),
                               "Section 10 (v1.0.36): Real msctf.dll OnChange still honors genuine OPENCLOSE=0 while KeyKey is active profile");
                        Expect(SUCCEEDED(writeCompI4(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, 1)) &&
                               !liveSvc->isAlphanumericMode(),
                               "Section 10 (v1.0.36): Restored Chinese mode via real msctf.dll OPENCLOSE=1");
                        liveSvc->setActiveProfileOverrideForTest(-1);
                        compMgr->Release();
                    }

                    // Create two real msctf.dll ITfDocumentMgr contexts and verify mid-composition focus switch
                    ITfDocumentMgr* docA = nullptr;
                    ITfDocumentMgr* docB = nullptr;
                    ITfContext* ctxA = nullptr;
                    ITfContext* ctxB = nullptr;
                    TfEditCookie ecA = TF_INVALID_EDIT_COOKIE;
                    TfEditCookie ecB = TF_INVALID_EDIT_COOKIE;

                    auto initSelectionAtStart = [&](ITfContext* ctx) -> bool {
                        if (!ctx) return false;
                        auto* es = new (std::nothrow) KeyKeyEditSession([ctx](TfEditCookie ec) -> HRESULT {
                            ITfRange* startRange = nullptr;
                            HRESULT hr = ctx->GetStart(ec, &startRange);
                            if (FAILED(hr) || !startRange) return FAILED(hr) ? hr : E_FAIL;
                            TF_SELECTION sel = {};
                            sel.range = startRange;
                            sel.style.ase = TF_AE_NONE;
                            sel.style.fInterimChar = FALSE;
                            hr = ctx->SetSelection(ec, 1, &sel);
                            startRange->Release();
                            return hr;
                        });
                        if (!es) return false;
                        HRESULT hrSess = S_OK;
                        HRESULT hrReq = ctx->RequestEditSession(realTid, es, TF_ES_SYNC | TF_ES_READWRITE, &hrSess);
                        es->Release();
                        return SUCCEEDED(hrReq) && SUCCEEDED(hrSess);
                    };

                    auto readAllContextText = [&](ITfContext* ctx) -> std::wstring {
                        std::wstring out;
                        if (!ctx) return out;
                        auto* es = new (std::nothrow) KeyKeyEditSession([ctx, &out](TfEditCookie ec) -> HRESULT {
                            ITfRange* startR = nullptr;
                            ITfRange* endR = nullptr;
                            if (FAILED(ctx->GetStart(ec, &startR)) || !startR) return E_FAIL;
                            if (FAILED(ctx->GetEnd(ec, &endR)) || !endR) {
                                startR->Release();
                                return E_FAIL;
                            }
                            startR->ShiftEndToRange(ec, endR, TF_ANCHOR_END);
                            WCHAR buf[256] = {};
                            ULONG cch = 0;
                            HRESULT hr = startR->GetText(ec, 0, buf, ARRAYSIZE(buf) - 1, &cch);
                            if (SUCCEEDED(hr) && cch > 0) {
                                out.assign(buf, cch);
                            }
                            endR->Release();
                            startR->Release();
                            return hr;
                        });
                        if (es) {
                            HRESULT hrSess = S_OK;
                            ctx->RequestEditSession(realTid, es, TF_ES_SYNC | TF_ES_READ, &hrSess);
                            es->Release();
                        }
                        return out;
                    };

                    bool docsReady = SUCCEEDED(realTm->CreateDocumentMgr(&docA)) && docA &&
                                     SUCCEEDED(realTm->CreateDocumentMgr(&docB)) && docB &&
                                     SUCCEEDED(docA->CreateContext(realTid, 0, nullptr, &ctxA, &ecA)) && ctxA &&
                                     SUCCEEDED(docB->CreateContext(realTid, 0, nullptr, &ctxB, &ecB)) && ctxB &&
                                     SUCCEEDED(docA->Push(ctxA)) &&
                                     SUCCEEDED(docB->Push(ctxB)) &&
                                     initSelectionAtStart(ctxA) &&
                                     initSelectionAtStart(ctxB);
                    Expect(docsReady, "Created and initialized two real msctf.dll ITfDocumentMgr contexts (docA & docB)");

                    if (docsReady) {
                        for (const auto& im : liveSvc->availableInputMethods()) {
                            if (im.identifier.find("SmartMandarin") != std::string::npos) {
                                liveSvc->selectInputMethodFromLangBar(im.identifier);
                                break;
                            }
                        }

                        class MsctfFocusProbeSink final : public ITfThreadMgrEventSink {
                        public:
                            ITfDocumentMgr* lastFocusDoc = nullptr;
                            int focusEvents = 0;

                            STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                                if (!ppv) return E_INVALIDARG;
                                if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
                                    *ppv = static_cast<ITfThreadMgrEventSink*>(this);
                                    AddRef();
                                    return S_OK;
                                }
                                *ppv = nullptr;
                                return E_NOINTERFACE;
                            }
                            STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
                            STDMETHODIMP_(ULONG) Release() override {
                                LONG c = InterlockedDecrement(&m_ref);
                                if (c == 0) delete this;
                                return static_cast<ULONG>(c);
                            }
                            STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
                            STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
                            STDMETHODIMP OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr*) override {
                                lastFocusDoc = pdimFocus;
                                ++focusEvents;
                                return S_OK;
                            }
                            STDMETHODIMP OnPushContext(ITfContext*) override { return S_OK; }
                            STDMETHODIMP OnPopContext(ITfContext*) override { return S_OK; }

                        private:
                            volatile LONG m_ref = 1;
                        };

                        HWND focusHwnd = CreateWindowExW(
                            WS_EX_TOOLWINDOW, L"EDIT", L"", WS_POPUP | WS_VISIBLE,
                            10, 10, 100, 30, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                        if (focusHwnd) {
                            ::SetFocus(focusHwnd);
                        }

                        auto* probeSink = new MsctfFocusProbeSink();
                        ITfSource* realTmSource = nullptr;
                        DWORD probeCookie = TF_INVALID_COOKIE;
                        if (SUCCEEDED(realTm->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&realTmSource))) && realTmSource) {
                            realTmSource->AdviseSink(IID_ITfThreadMgrEventSink,
                                                     static_cast<ITfThreadMgrEventSink*>(probeSink),
                                                     &probeCookie);
                        }

                        int eventsBeforeA = probeSink->focusEvents;
                        Expect(SUCCEEDED(realTm->SetFocus(docA)), "Real ITfThreadMgr::SetFocus(docA) succeeds");
                        if (probeSink->focusEvents == eventsBeforeA || probeSink->lastFocusDoc != docA) {
                            // Windows foreground lock suppresses msctf.dll OnSetFocus broadcast when another app owns foreground focus.
                            liveSvc->OnSetFocus(docA, nullptr);
                        }
                        BYTE plainKeys[256] = {};
                        liveSvc->applyStepResultForTest(ctxA, liveSvc->engineSessionForTest()->handleVirtualKey('S', 0, plainKeys, false, false));
                        liveSvc->applyStepResultForTest(ctxA, liveSvc->engineSessionForTest()->handleVirtualKey('U', 0, plainKeys, false, false));
                        liveSvc->applyStepResultForTest(ctxA, liveSvc->engineSessionForTest()->handleVirtualKey('3', 0, plainKeys, false, false));
                        Expect(SUCCEEDED(liveSvc->lastEditResult()) && liveSvc->hasActiveCompositionForTest(),
                               "Real msctf.dll ctxA establishes active inline composition (你)");

                        // Switch focus mid-composition from docA -> docB via real msctf.dll
                        int eventsBeforeB = probeSink->focusEvents;
                        Expect(SUCCEEDED(realTm->SetFocus(docB)), "Real ITfThreadMgr::SetFocus(docB) mid-composition succeeds");
                        if (probeSink->focusEvents == eventsBeforeB || probeSink->lastFocusDoc != docB) {
                            liveSvc->OnSetFocus(docB, docA);
                        }
                        Expect(!liveSvc->hasActiveCompositionForTest() &&
                               !liveSvc->engineSessionForTest()->isComposing(),
                               "OnSetFocus(docB) detaches docA composition and clears engine preedit before docB typing");

                        // Type 好 (cl3 + Enter) into real msctf.dll ctxB and verify text store commit
                        liveSvc->applyStepResultForTest(ctxB, liveSvc->engineSessionForTest()->handleVirtualKey('C', 0, plainKeys, false, false));
                        liveSvc->applyStepResultForTest(ctxB, liveSvc->engineSessionForTest()->handleVirtualKey('L', 0, plainKeys, false, false));
                        liveSvc->applyStepResultForTest(ctxB, liveSvc->engineSessionForTest()->handleVirtualKey('3', 0, plainKeys, false, false));
                        liveSvc->applyStepResultForTest(ctxB, liveSvc->engineSessionForTest()->handleVirtualKey(VK_RETURN, 0, plainKeys, false, false));
                        std::wstring ctxBText = readAllContextText(ctxB);
                        Expect(SUCCEEDED(liveSvc->lastEditResult()) && ctxBText == L"\u597D",
                               "Typing in real msctf.dll ctxB after focus switch succeeds cleanly (committed 好, zero TF_E_INVALIDCOOKIE)");

                        realTm->SetFocus(nullptr);
                        if (realTmSource) {
                            if (probeCookie != TF_INVALID_COOKIE) {
                                realTmSource->UnadviseSink(probeCookie);
                            }
                            realTmSource->Release();
                        }
                        probeSink->Release();
                        if (focusHwnd) {
                            DestroyWindow(focusHwnd);
                        }
                    }

                    if (docA) {
                        docA->Pop(TF_POPF_ALL);
                        docA->Release();
                    }
                    if (docB) {
                        docB->Pop(TF_POPF_ALL);
                        docB->Release();
                    }
                    if (ctxA) ctxA->Release();
                    if (ctxB) ctxB->Release();

                    liveSvc->Deactivate();
                }
                liveSvc->Release();
                adaptedTm->Release();
                realTm->Deactivate();
            }
            realTm->Release();
        }
    }

    // 11. Generic Module Management in TSF LangBar menu, disabled Ctrl+\ preserved key, and Space selection badge
    {
        std::filesystem::path genericUser = tempUser / "generic_mgmt_tsf";
        std::filesystem::path genericCinDir = genericUser / "DataTables" / "Generic";
        std::filesystem::create_directories(genericCinDir, ec);
        {
            std::ofstream ofs(genericCinDir / "HK.cin", std::ios::binary);
            ofs << "%gen_inp\n%ename HK\n%cname HK\n%selkey 123456789\n"
                << "%keyname begin\na A\n%keyname end\n"
                << "%chardef begin\na \xE9\xA6\x99\na \xE6\xB8\xAF\n%chardef end\n";
        }
        {
            std::ofstream ofs(genericUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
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
                << "  </array>\n"
                << "</dict></plist>\n";
        }

        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", genericUser.wstring().c_str());
        MockThreadMgr genTm;
        auto* genSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(genSvc->ActivateEx(&genTm, 1, 0)),
               "Section 11: ActivateEx succeeds with custom HK.cin & suppressed built-in modules");
        Expect(genSvc->primaryInputMethod() == "Generic-HK-cin",
               "Section 11: TSF service reconciles primary IM to Generic-HK-cin when built-ins are suppressed");

        BOOL cycleEaten = TRUE;
        Expect(SUCCEEDED(genSvc->OnPreservedKey(nullptr, GUID_KeyKeyPreservedKey_CycleIM, &cycleEaten)) &&
               cycleEaten == FALSE && genSvc->primaryInputMethod() == "Generic-HK-cin",
               "Section 11: OnPreservedKey(Ctrl+\\) passes through (eaten=FALSE) when disabled in preferences");

        if (genTm.activeLangBarItem) {
            ITfLangBarItemButton* lbBtn = nullptr;
            if (SUCCEEDED(genTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                MockTfMenu menu;
                Expect(SUCCEEDED(lbBtn->InitMenu(&menu)), "Section 11: LangBarButton::InitMenu succeeds");
                std::vector<RecordedMenuItem> imItems;
                for (const auto& mi : menu.items) {
                    if (mi.id >= 2000) {
                        imItems.push_back(mi);
                    }
                }
                Expect(imItems.size() == 1 &&
                       imItems[0].text == L"HK" &&
                       (imItems[0].flags & TF_LBMENUF_RADIOCHECKED) != 0,
                       "Section 11: LangBar menu shows only unsuppressed HK module (radio-checked)");
                lbBtn->Release();
            }
        }

        // Verify Space selection key badge (' ' -> '␣') renders cleanly in CandidateWindow
        CandidateWindow spaceCw;
        Expect(spaceCw.ensureCreated(GetModuleHandleW(nullptr)), "Section 11: CandidateWindow created for Space key badge");
        CandidateWindowData spData;
        spData.candidates = {L"\u9999", L"\u6E2F"};
        spData.selectionKeys = {L' ', L'1'};
        spData.horizontal = true;
        RECT caret = {100, 100, 102, 124};
        spaceCw.updateAndShow(spData, caret);
        Expect(spaceCw.isVisible(), "Section 11: CandidateWindow renders Space-as-first-selection-key badge cleanly");
        spaceCw.destroy();

        genSvc->Deactivate();
        genSvc->Release();
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
    }

    // 12. SmartCantonese & HK built-in TSF taskbar mode badge glyphs (粵 / 速 / 筆 / 倉 / 簡 / 注)
    {
        std::filesystem::path badgeUser = tempUser / "hk_badges_tsf";
        std::filesystem::create_directories(badgeUser, ec);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", badgeUser.wstring().c_str());

        MockThreadMgr badgeTm;
        auto* badgeSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(badgeSvc->ActivateEx(&badgeTm, 1, 0)),
               "Section 12: ActivateEx succeeds for HK mode badge test");

        Expect(badgeSvc->primaryInputMethod() == "SmartCantonese" &&
               badgeSvc->currentModeBadgeGlyph() == L"\u7CB5",
               "Section 12: Default fresh TSF PrimaryInputMethod remains SmartCantonese with 粵 badge");

        badgeSvc->selectInputMethodFromLangBar("SmartCantonese");
        Expect(badgeSvc->primaryInputMethod() == "SmartCantonese" &&
               badgeSvc->currentModeBadgeGlyph() == L"\u7CB5",
               "Section 12: SmartCantonese taskbar badge glyph is 粵");

        badgeSvc->selectInputMethodFromLangBar("HanyuPinyin");
        Expect(badgeSvc->primaryInputMethod() == "HanyuPinyin" &&
               badgeSvc->currentModeBadgeGlyph() == L"\u62FC",
               "Section 12: HanyuPinyin taskbar badge glyph is 拼");

        badgeSvc->selectInputMethodFromLangBar("Generic-Relaxhk-cin");
        Expect(badgeSvc->primaryInputMethod() == "Generic-Relaxhk-cin" &&
               badgeSvc->currentModeBadgeGlyph() == L"\u9B06",
               "Section 12: RelaxHK Cantonese taskbar badge glyph is 鬆");

        badgeSvc->selectInputMethodFromLangBar("Generic-NewYale-cin");
        Expect(badgeSvc->primaryInputMethod() == "Generic-NewYale-cin" &&
               badgeSvc->currentModeBadgeGlyph() == L"\u8036",
               "Section 12: NewYale Cantonese taskbar badge glyph is 耶");

        badgeSvc->selectInputMethodFromLangBar("Generic-simplex5-hk-cin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u901F",
               "Section 12: Quick 5 HK taskbar badge glyph is 速");

        badgeSvc->selectInputMethodFromLangBar("Generic-stroke5-cin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u7B46",
               "Section 12: 5-Stroke taskbar badge glyph is 筆");

        badgeSvc->selectInputMethodFromLangBar("Generic-cj5-hk-cin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u5009",
               "Section 12: Cangjie 5 HK taskbar badge glyph is 倉");

        badgeSvc->selectInputMethodFromLangBar("Generic-cj-cin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u5009",
               "Section 12: Cangjie 3 taskbar badge glyph is 倉");

        badgeSvc->selectInputMethodFromLangBar("Generic-simplex-cin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u901F",
               "Section 12: Quick 3 taskbar badge glyph is 速");

        badgeSvc->selectInputMethodFromLangBar("SmartMandarin");
        Expect(badgeSvc->currentModeBadgeGlyph() == L"\u6CE8",
               "Section 12: SmartMandarin taskbar badge glyph is 注");

        // Verify trilingual LangBar context menu + quick Generic / .cin item (id == 1007)
        if (badgeTm.activeLangBarItem) {
            ITfLangBarItemButton* lbBtn = nullptr;
            if (SUCCEEDED(badgeTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                MockTfMenu hkMenu;
                Expect(SUCCEEDED(lbBtn->InitMenu(&hkMenu)), "Section 12: LangBarButton::InitMenu succeeds for zh-HK");
                bool foundGenericHk = false;
                bool foundUpdateHk = false;
                for (const auto& mi : hkMenu.items) {
                    if (mi.id == 1007 && mi.text.find(L".cin") != std::wstring::npos) {
                        foundGenericHk = true;
                    }
                    if (mi.id == 1011 && mi.text == L"\u6AA2\u67E5\u66F4\u65B0...") {
                        foundUpdateHk = true;
                    }
                }
                Expect(foundGenericHk, "Section 12: LangBar menu exposes quick Generic / Import .cin item (id=1007)");
                Expect(foundUpdateHk && KeyKeyLangBarButton::IsPreferencesLaunchMenuId(1011),
                       "Section 12: LangBar menu exposes zh-HK Check for Updates item (id=1011) classified as Preferences launch");
                lbBtn->Release();
            }
        }

        badgeSvc->Deactivate();
        badgeSvc->Release();

        // Verify English UI locale localizes LangBar menu items cleanly (after badgeSvc releases SharedInstance)
        std::filesystem::path enBadgeUser = tempUser / "hk_badges_en_tsf";
        std::filesystem::create_directories(enBadgeUser, ec);
        {
            std::ofstream f(enBadgeUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              << "<plist version=\"1.0\"><dict>"
              << "<key>UiLanguage</key><string>en</string>"
              << "<key>ChineseConverterToggleKey</key><string>k</string>"
              << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", enBadgeUser.wstring().c_str());
        MockThreadMgr enTm;
        auto* enSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(enSvc->ActivateEx(&enTm, 1, 0)), "Section 12: ActivateEx succeeds for en tray menu test");
        if (enTm.activeLangBarItem) {
            ITfLangBarItemButton* lbBtn = nullptr;
            if (SUCCEEDED(enTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                MockTfMenu enMenu;
                Expect(SUCCEEDED(lbBtn->InitMenu(&enMenu)), "Section 12: LangBarButton::InitMenu succeeds for en");
                bool foundEnPrefs = false;
                bool foundEnGeneric = false;
                bool foundEnUpdate = false;
                bool foundDynamicKey = false;
                for (const auto& mi : enMenu.items) {
                    if (mi.id == 1006 && mi.text == L"Preferences...") foundEnPrefs = true;
                    if (mi.id == 1007 && mi.text == L"Generic & Import .cin...") foundEnGeneric = true;
                    if (mi.id == 1011 && mi.text == L"Check for Updates...") foundEnUpdate = true;
                    if (mi.id == 1003 && mi.text.find(L"Ctrl+Alt+K") != std::wstring::npos) foundDynamicKey = true;
                }
                Expect(foundEnPrefs && foundEnGeneric && foundEnUpdate && foundDynamicKey,
                       "Section 12: English LangBar menu localizes items, Check for Updates, and reflects dynamic Ctrl+Alt+K shortcut");
                lbBtn->Release();
            }
        }
        Expect(enTm.preservedKeyVk(GUID_KeyKeyPreservedKey_SimpToggle) == 'K',
               "Section 12b: Initial ActivateEx preserves configured ChineseConverterToggleKey 'K'");

        // 12b. Live hot-reload of ChineseConverterToggleKey: changing plist from 'k' -> 'm' rejects stale
        // OnPreservedKey trigger, unpreserves 'K', preserves 'M', and accepts subsequent toggle on 'M'.
        {
            std::ofstream f(enBadgeUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              << "<plist version=\"1.0\"><dict>"
              << "<key>UiLanguage</key><string>en</string>"
              << "<key>ChineseConverterToggleKey</key><string>m</string>"
              << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime::SignalConfigReloadEvent();
        MockEditableTfContext reloadCtx;
        bool simpBeforeStale = enSvc->isSimplifiedChineseEnabled();
        BOOL staleEaten = TRUE;
        enSvc->OnPreservedKey(&reloadCtx, GUID_KeyKeyPreservedKey_SimpToggle, &staleEaten);
        Expect(staleEaten == FALSE &&
               enSvc->isSimplifiedChineseEnabled() == simpBeforeStale &&
               enTm.preservedKeyVk(GUID_KeyKeyPreservedKey_SimpToggle) == 'M',
               "Section 12b: Stale SimpToggle preserved key returns pfEaten=FALSE, does not toggle, and hot-reloads VK to 'M'");

        BOOL newKeyEaten = FALSE;
        enSvc->OnPreservedKey(&reloadCtx, GUID_KeyKeyPreservedKey_SimpToggle, &newKeyEaten);
        Expect(newKeyEaten == TRUE &&
               enSvc->isSimplifiedChineseEnabled() != simpBeforeStale,
               "Section 12b: Updated SimpToggle preserved key 'M' toggles Simplified Chinese cleanly");

        // 12c. Changing plist from 'm' -> 'z' and regaining document focus immediately re-binds VK to 'Z' before any keystroke.
        {
            std::ofstream f(enBadgeUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              << "<plist version=\"1.0\"><dict>"
              << "<key>UiLanguage</key><string>en</string>"
              << "<key>ChineseConverterToggleKey</key><string>z</string>"
              << "</dict></plist>\n";
        }
        KeyKeyEngineRuntime::SignalConfigReloadEvent();
        class SimpleFocusDocMgr final : public ITfDocumentMgr {
        public:
            explicit SimpleFocusDocMgr(ITfContext* c) : m_ctx(c) {}
            STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                if (!ppv) return E_INVALIDARG;
                if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDocumentMgr)) {
                    *ppv = static_cast<ITfDocumentMgr*>(this);
                    AddRef();
                    return S_OK;
                }
                *ppv = nullptr;
                return E_NOINTERFACE;
            }
            STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
            STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
            STDMETHODIMP CreateContext(TfClientId, DWORD, IUnknown*, ITfContext**, TfEditCookie*) override { return E_NOTIMPL; }
            STDMETHODIMP Push(ITfContext*) override { return E_NOTIMPL; }
            STDMETHODIMP Pop(DWORD) override { return E_NOTIMPL; }
            STDMETHODIMP GetTop(ITfContext** ppic) override {
                if (!ppic) return E_INVALIDARG;
                *ppic = m_ctx;
                if (m_ctx) m_ctx->AddRef();
                return S_OK;
            }
            STDMETHODIMP GetBase(ITfContext** ppic) override { return GetTop(ppic); }
            STDMETHODIMP EnumContexts(IEnumTfContexts**) override { return E_NOTIMPL; }
        private:
            ITfContext* m_ctx = nullptr;
            volatile LONG m_ref = 1;
        };
        SimpleFocusDocMgr focusDoc(&reloadCtx);
        enSvc->OnSetFocus(&focusDoc, nullptr);
        Expect(enTm.preservedKeyVk(GUID_KeyKeyPreservedKey_SimpToggle) == 'Z',
               "Section 12c: OnSetFocus immediately hot-reloads SimpToggle preserved key VK to 'Z' before any keystroke");
        enSvc->OnSetFocus(nullptr, &focusDoc);

        enSvc->Deactivate();
        enSvc->Release();

        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
    }

    // 13. Password / Disabled-IME / Read-Only TSF Context Pass-Through (modern browser & WinUI 3 fields)
    {
        std::filesystem::path pwdUser = tempUser / "pwd_guard_tsf";
        std::filesystem::create_directories(pwdUser, ec);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", pwdUser.wstring().c_str());

        MockThreadMgr pwdTm;
        auto* pwdSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(pwdSvc->ActivateEx(&pwdTm, 1, 0)),
               "Section 13: ActivateEx succeeds for password/disabled context pass-through test");

        MockEditableTfContext pwdCtx;
        BYTE savedKeys[256] = {};
        GetKeyboardState(savedKeys);
        BYTE plainKeys[256] = {};
        SetKeyboardState(plainKeys);

        // 13a. Normal editable context eats Chinese input key ('A')
        BOOL eaten = FALSE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE, "Section 13a: Normal editable context eats Chinese keystroke 'A'");

        // 13b. GUID_COMPARTMENT_KEYBOARD_DISABLED == 1 passes keys straight through
        pwdCtx.disabledComp.value = 1;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE, "Section 13b: GUID_COMPARTMENT_KEYBOARD_DISABLED passes OnTestKeyDown through");
        eaten = TRUE;
        pwdSvc->OnKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE, "Section 13b: GUID_COMPARTMENT_KEYBOARD_DISABLED passes OnKeyDown through");
        pwdCtx.disabledComp.value = 0;

        // 13c. TF_SD_READONLY passes keys straight through
        pwdCtx.readOnlyDynamic = true;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE, "Section 13c: TF_SD_READONLY context passes OnTestKeyDown through");
        pwdCtx.readOnlyDynamic = false;

        // 13d. GUID_PROP_INPUTSCOPE = IS_PASSWORD / IS_NUMERIC_PIN passes keys straight through
        pwdCtx.exposeInputScope = true;
        pwdCtx.inputScopeProp.scope = IS_PASSWORD;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE, "Section 13d: IS_PASSWORD InputScope passes OnTestKeyDown through");
        eaten = TRUE;
        pwdSvc->OnKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE, "Section 13d: IS_PASSWORD InputScope passes OnKeyDown through");

        pwdCtx.inputScopeProp.scope = IS_NUMERIC_PIN;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&pwdCtx, '5', 0, &eaten);
        Expect(eaten == FALSE, "Section 13d: IS_NUMERIC_PIN InputScope passes OnTestKeyDown through");

        // Restoring IS_DEFAULT resumes Chinese input cleanly
        pwdCtx.inputScopeProp.scope = IS_DEFAULT;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE, "Section 13d: Restoring IS_DEFAULT resumes Chinese key handling");

        // 13e. Transitioning to disabled context cleans up active composition in OnTestKeyDown alone
        // (matching real TSF where returning *pfEaten=FALSE skips OnKeyDown).
        pwdCtx.exposeInputScope = false;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'H', 0, &eaten);
        Expect(eaten == TRUE, "Section 13e: OnTestKeyDown eats 'H' before disabled transition");
        eaten = FALSE;
        pwdSvc->OnKeyDown(&pwdCtx, 'H', 0, &eaten);
        Expect(eaten == TRUE && !pwdCtx.backend.currentComposingText.empty(),
               "Section 13e: OnKeyDown starts active composition before disabled transition");
        int endCountBefore = pwdCtx.backend.endCompositionCount;
        pwdCtx.disabledComp.value = 1;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&pwdCtx, 'O', 0, &eaten);
        Expect(eaten == FALSE, "Section 13e: OnTestKeyDown passes key through when context becomes disabled");
        Expect(pwdCtx.backend.endCompositionCount > endCountBefore && pwdCtx.backend.currentComposingText.empty(),
               "Section 13e: OnTestKeyDown terminates stale composition immediately when context becomes disabled");
        pwdCtx.disabledComp.value = 0;

        // 13f. v1.0.37: Denied TF_ES_SYNC on an unconfirmed GUID_PROP_INPUTSCOPE context fails open
        // immediately (zero Chinese-to-English keystroke drops!), deduplicates in-flight async probes,
        // and lets late async IS_PASSWORD clean up active composition and lock subsequent keys.
        MockEditableTfContext asyncScopeCtx;
        asyncScopeCtx.exposeInputScope = true;
        asyncScopeCtx.inputScopeProp.scope = IS_DEFAULT;
        asyncScopeCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncScopeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && asyncScopeCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13f: Denied TF_ES_SYNC on unconfirmed InputScope context fails open immediately and queues 1 async probe");
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncScopeCtx, 'B', 0, &eaten);
        Expect(eaten == TRUE && asyncScopeCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13f: Repeated keystrokes while async probe is in flight do not queue duplicate probes");
        while (!asyncScopeCtx.backend.queuedAsyncSessions.empty()) {
            asyncScopeCtx.backend.drainOldestAsyncSession();
        }
        bool cached13fDef = true;
        Expect(pwdSvc->hasCachedInputScopeForTest(&asyncScopeCtx, &cached13fDef) && !cached13fDef,
               "Section 13f: Drained async IS_DEFAULT probe caches non-password state");
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncScopeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE,
               "Section 13f: Cached IS_DEFAULT context keeps Chinese key handling active");

        MockEditableTfContext asyncPwdCtx;
        asyncPwdCtx.exposeInputScope = true;
        asyncPwdCtx.inputScopeProp.scope = IS_PASSWORD;
        asyncPwdCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncPwdCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && asyncPwdCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13f: Unconfirmed context queues 1 async InputScope probe on denied TF_ES_SYNC");
        while (!asyncPwdCtx.backend.queuedAsyncSessions.empty()) {
            asyncPwdCtx.backend.drainOldestAsyncSession();
        }
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&asyncPwdCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE,
               "Section 13f: Drained async IS_PASSWORD probe locks password field fail-closed (pass-through)");

        // 13g. Succeeded sync read with empty/missing GetSelection must NOT lock out typing or spam async probes
        MockEditableTfContext emptySelCtx;
        emptySelCtx.exposeInputScope = true;
        emptySelCtx.emptySelection = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&emptySelCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && emptySelCtx.backend.queuedAsyncSessions.empty(),
               "Section 13g: Succeeded sync InputScope read with empty selection does not block typing or queue async probes");

        // 13g-async. Denied TF_ES_SYNC + empty GetSelection in async DoEditSession caches non-password
        // (matching sync 13g) without ever overwriting an already-cached IS_PASSWORD verdict.
        MockEditableTfContext asyncEmptySelCtx;
        asyncEmptySelCtx.exposeInputScope = true;
        asyncEmptySelCtx.emptySelection = true;
        asyncEmptySelCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncEmptySelCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && asyncEmptySelCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13g-async: Denied TF_ES_SYNC on unconfirmed empty-selection context fails open and queues 1 async probe");
        while (!asyncEmptySelCtx.backend.queuedAsyncSessions.empty()) {
            asyncEmptySelCtx.backend.drainOldestAsyncSession();
        }
        bool cachedEmpty13g = true;
        Expect(pwdSvc->hasCachedInputScopeForTest(&asyncEmptySelCtx, &cachedEmpty13g) && !cachedEmpty13g,
               "Section 13g-async: Drained async empty-selection read caches non-password verdict");
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncEmptySelCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE,
               "Section 13g-async: Cached non-password empty-selection context keeps Chinese typing active");
        MockEditableTfContext asyncPwdThenEmptyCtx;
        asyncPwdThenEmptyCtx.exposeInputScope = true;
        asyncPwdThenEmptyCtx.inputScopeProp.scope = IS_PASSWORD;
        asyncPwdThenEmptyCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&asyncPwdThenEmptyCtx, 'A', 0, &eaten);
        while (!asyncPwdThenEmptyCtx.backend.queuedAsyncSessions.empty()) {
            asyncPwdThenEmptyCtx.backend.drainOldestAsyncSession();
        }
        asyncPwdThenEmptyCtx.emptySelection = true;
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&asyncPwdThenEmptyCtx, 'A', 0, &eaten);
        while (!asyncPwdThenEmptyCtx.backend.queuedAsyncSessions.empty()) {
            asyncPwdThenEmptyCtx.backend.drainOldestAsyncSession();
        }
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&asyncPwdThenEmptyCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE,
               "Section 13g-async: Subsequent empty selection never overwrites cached IS_PASSWORD verdict");

        // 13h. Stale async callback after OnPopContext is rejected (prevents ABA password-field cache poisoning)
        MockEditableTfContext staleCtx;
        staleCtx.exposeInputScope = true;
        staleCtx.inputScopeProp.scope = IS_DEFAULT;
        staleCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&staleCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && staleCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13h: Stale-callback test queues initial async probe");
        pwdSvc->OnPopContext(&staleCtx);
        while (!staleCtx.backend.queuedAsyncSessions.empty()) {
            staleCtx.backend.drainOldestAsyncSession();
        }
        Expect(!pwdSvc->hasCachedInputScopeForTest(&staleCtx),
               "Section 13h: Stale IS_DEFAULT async callback after OnPopContext is ignored and does not poison cache");
        staleCtx.inputScopeProp.scope = IS_PASSWORD;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&staleCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && staleCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13h: Fresh keydown re-probes cleanly after OnPopContext");
        while (!staleCtx.backend.queuedAsyncSessions.empty()) {
            staleCtx.backend.drainOldestAsyncSession();
        }
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&staleCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE,
               "Section 13h: Fresh IS_PASSWORD async probe locks password field after OnPopContext");

        // 13i. Dropped TF_ES_ASYNCDONTCARE input-scope probe (released by msctf.dll without calling
        // DoEditSession) must clear m_pendingInputScopeProbeContext via RAII so the next keystroke
        // re-probes cleanly instead of leaking pending probe state.
        MockEditableTfContext droppedProbeCtx;
        droppedProbeCtx.exposeInputScope = true;
        droppedProbeCtx.inputScopeProp.scope = IS_DEFAULT;
        droppedProbeCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&droppedProbeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && droppedProbeCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13i: Initial denied sync read fails open and queues 1 async InputScope probe");
        for (auto* es : droppedProbeCtx.backend.queuedAsyncSessions) {
            if (es) es->Release();
        }
        droppedProbeCtx.backend.queuedAsyncSessions.clear();
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&droppedProbeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && droppedProbeCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13i: Dropped async InputScope probe un-wedges via RAII and allows a fresh probe");
        while (!droppedProbeCtx.backend.queuedAsyncSessions.empty()) {
            droppedProbeCtx.backend.drainOldestAsyncSession();
        }
        bool cachedDrop13i = true;
        Expect(pwdSvc->hasCachedInputScopeForTest(&droppedProbeCtx, &cachedDrop13i) && !cachedDrop13i,
               "Section 13i: Fresh async IS_DEFAULT probe caches non-password verdict after dropped session");

        // 13j. Read-only async InputScope cache survives transient OnKillThreadFocus without showing UI,
        // live keystrokes clear stale m_hasThreadFocusLoss so CandidateWindow appears immediately even
        // without OnSetThreadFocus, and ITfKeyEventSink::OnSetFocus(TRUE) clears m_hasThreadFocusLoss
        // and restores wanted SymbolWindow.
        MockEditableTfContext staleFocusCtx;
        staleFocusCtx.exposeInputScope = true;
        staleFocusCtx.inputScopeProp.scope = IS_DEFAULT;
        staleFocusCtx.backend.provideActiveView = true;
        staleFocusCtx.backend.layoutRect = RECT{220, 220, 222, 244};
        staleFocusCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&staleFocusCtx, 'N', 0, &eaten);
        Expect(eaten == TRUE && staleFocusCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13j: Queues initial async IS_DEFAULT probe before transient OnKillThreadFocus");
        pwdSvc->OnKillThreadFocus();
        Expect(pwdSvc->hasThreadFocusLossForTest(),
               "Section 13j: OnKillThreadFocus marks m_hasThreadFocusLoss=true");
        while (!staleFocusCtx.backend.queuedAsyncSessions.empty()) {
            staleFocusCtx.backend.drainOldestAsyncSession();
        }
        Expect(pwdSvc->hasThreadFocusLossForTest() && !pwdSvc->candidateWindowForTest().isVisible(),
               "Section 13j: Draining read-only InputScope probe preserves m_hasThreadFocusLoss and shows no UI");
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&staleFocusCtx, 'N', 0, &eaten);
        Expect(!pwdSvc->hasThreadFocusLossForTest() && eaten == TRUE,
               "Section 13j: Live OnTestKeyDown clears stale m_hasThreadFocusLoss and reuses cached IS_DEFAULT verdict");
        eaten = FALSE;
        pwdSvc->OnKeyDown(&staleFocusCtx, 'N', 0, &eaten);
        while (!staleFocusCtx.backend.queuedAsyncSessions.empty()) {
            staleFocusCtx.backend.drainOldestAsyncSession();
        }
        Expect(eaten == TRUE && pwdSvc->candidateWindowForTest().isVisible(),
               "Section 13j: Live OnKeyDown immediately displays CandidateWindow without waiting for OnSetThreadFocus");
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&staleFocusCtx, VK_ESCAPE, 0, &eaten);
        pwdSvc->OnKeyDown(&staleFocusCtx, VK_ESCAPE, 0, &eaten);
        while (!staleFocusCtx.backend.queuedAsyncSessions.empty()) {
            staleFocusCtx.backend.drainOldestAsyncSession();
        }
        RECT symAnchor13j = {220, 220, 222, 244};
        pwdSvc->toggleSymbolWindowForTest(&symAnchor13j, false);
        Expect(pwdSvc->symbolWindowForTest().isVisible(),
               "Section 13j: SymbolWindow visible before OnKillThreadFocus");
        pwdSvc->OnKillThreadFocus();
        Expect(pwdSvc->hasThreadFocusLossForTest() && !pwdSvc->symbolWindowForTest().isVisible(),
               "Section 13j: OnKillThreadFocus hides SymbolWindow and sets m_hasThreadFocusLoss=true");
        static_cast<ITfKeyEventSink*>(pwdSvc)->OnSetFocus(TRUE);
        Expect(!pwdSvc->hasThreadFocusLossForTest() && pwdSvc->symbolWindowForTest().isVisible(),
               "Section 13j: ITfKeyEventSink::OnSetFocus(TRUE) clears stale m_hasThreadFocusLoss and restores SymbolWindow");
        pwdSvc->toggleSymbolWindowForTest(&symAnchor13j, false);

        // 13k. v1.0.36: GetProperty()-only context (emulating real msctf.dll synthesizing empty
        //      GUID_PROP_INPUTSCOPE on non-InputScope apps) must NOT enter sync/async read lock gates.
        MockEditableTfContext getPropOnlyCtx;
        getPropOnlyCtx.exposeInputScope = false;
        getPropOnlyCtx.exposeInputScopeOnlyViaGetProperty = true;
        getPropOnlyCtx.inputScopeProp.scope = IS_DEFAULT;
        getPropOnlyCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&getPropOnlyCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && getPropOnlyCtx.backend.queuedAsyncSessions.empty(),
               "Section 13k: GetProperty()-only non-AppProperty context skips InputScope lock gate and eats keys immediately");

        // 13l. v1.0.36: OnSetFocus proactively pre-probes InputScope before keystroke 1, and
        //      same-context refocus clears stale IS_PASSWORD stickiness (Chromium shared ITfContext*).
        MockEditableTfContext focusPreProbeCtx;
        focusPreProbeCtx.exposeInputScope = true;
        focusPreProbeCtx.inputScopeProp.scope = IS_DEFAULT;
        focusPreProbeCtx.backend.blockSyncAndQueueAsync = true;
        {
            MockSingleContextDocMgr focusPreProbeDoc(&focusPreProbeCtx);
            pwdSvc->OnSetFocus(&focusPreProbeDoc, nullptr);
            Expect(focusPreProbeCtx.backend.queuedAsyncSessions.size() == 1,
                   "Section 13l: OnSetFocus proactively queues InputScope probe before keystroke 1");
            while (!focusPreProbeCtx.backend.queuedAsyncSessions.empty()) {
                focusPreProbeCtx.backend.drainOldestAsyncSession();
            }
            eaten = FALSE;
            pwdSvc->OnTestKeyDown(&focusPreProbeCtx, 'A', 0, &eaten);
            Expect(eaten == TRUE,
                   "Section 13l: Pre-probed IS_DEFAULT context handles keystroke 1 immediately with zero English leak");
            focusPreProbeCtx.backend.blockSyncAndQueueAsync = false;
            focusPreProbeCtx.inputScopeProp.scope = IS_PASSWORD;
            eaten = TRUE;
            pwdSvc->OnTestKeyDown(&focusPreProbeCtx, 'A', 0, &eaten);
            bool cachedPwd13l = false;
            Expect(eaten == FALSE && pwdSvc->hasCachedInputScopeForTest(&focusPreProbeCtx, &cachedPwd13l) && cachedPwd13l,
                   "Section 13l: Password field caches IS_PASSWORD=true on shared context");
            focusPreProbeCtx.inputScopeProp.scope = IS_DEFAULT;
            pwdSvc->OnSetFocus(&focusPreProbeDoc, &focusPreProbeDoc);
            cachedPwd13l = true;
            Expect(pwdSvc->hasCachedInputScopeForTest(&focusPreProbeCtx, &cachedPwd13l) && !cachedPwd13l,
                   "Section 13l: Same-context OnSetFocus invalidates stale IS_PASSWORD and refreshes IS_DEFAULT");
        }

        // 13m. v1.0.37: Unconfirmed context fails open immediately on TF_E_SYNCHRONOUS (no timer bandaid)
        //      while staying armed so late async IS_PASSWORD still caches password and cleans up composition;
        //      then OnEndEdit selection change on the same single-context Chromium ITfContext* clears sticky
        //      IS_PASSWORD without needing ITfThreadMgrEventSink::OnSetFocus.
        MockEditableTfContext stalledProbeCtx;
        stalledProbeCtx.exposeInputScope = true;
        stalledProbeCtx.inputScopeProp.scope = IS_PASSWORD;
        stalledProbeCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && stalledProbeCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13m: Unconfirmed denied sync read fails open immediately and arms 1 async probe");
        eaten = FALSE;
        pwdSvc->OnKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE && pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing(),
               "Section 13m: Composition starts cleanly on keystroke 1 with zero English drop");
        while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
            stalledProbeCtx.backend.drainOldestAsyncSession();
        }
        bool latePwd13m = false;
        Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &latePwd13m) && latePwd13m &&
               pwdSvc->engineSessionForTest() && !pwdSvc->engineSessionForTest()->isComposing(),
               "Section 13m: Late IS_PASSWORD async callback caches password and cleans up active composition");
        eaten = TRUE;
        pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
        Expect(eaten == FALSE,
               "Section 13m: Confirmed IS_PASSWORD stays fail-closed even while TF_ES_SYNC is denied");

        // 13r. v1.0.37: Single-context Chromium (<input type="password"> <-> <textarea> in same tab):
        //      OnEndEdit uses its own ecReadOnly cookie zero-lock so intra-password selection changes
        //      never drop confirmed IS_PASSWORD (even while TF_ES_SYNC is denied or ecReadOnly cannot
        //      read a range), IS_PASSWORD -> IS_DEFAULT resumes Chinese immediately, and
        //      IS_DEFAULT -> IS_PASSWORD locks password entry & cleans up active composition immediately.
        {
            struct MockSelChangeEditRecord final : public ITfEditRecord {
                STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                    if (!ppv) return E_INVALIDARG;
                    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditRecord)) {
                        *ppv = static_cast<ITfEditRecord*>(this);
                        return S_OK;
                    }
                    *ppv = nullptr;
                    return E_NOINTERFACE;
                }
                STDMETHODIMP_(ULONG) AddRef() override { return 1; }
                STDMETHODIMP_(ULONG) Release() override { return 1; }
                STDMETHODIMP GetSelectionStatus(BOOL* pfChanged) override {
                    if (pfChanged) *pfChanged = TRUE;
                    return S_OK;
                }
                STDMETHODIMP GetTextAndPropertyUpdates(DWORD, const GUID**, ULONG, IEnumTfRanges** ppEnum) override {
                    if (ppEnum) *ppEnum = nullptr;
                    return E_NOTIMPL;
                }
            } selChangeRec;

            // 13r-1: Selection change inside the SAME password field while TF_ES_SYNC is blocked
            //        (both with valid ecReadOnly=1 and unevaluable TF_INVALID_COOKIE) must preserve
            //        confirmed IS_PASSWORD fail-closed before any queued async session drains.
            stalledProbeCtx.inputScopeProp.scope = IS_PASSWORD;
            stalledProbeCtx.backend.blockSyncAndQueueAsync = true;
            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }
            pwdSvc->OnEndEdit(&stalledProbeCtx, 1, &selChangeRec);
            bool stillPwdValidCookie = false;
            eaten = TRUE;
            pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &stillPwdValidCookie) &&
                   stillPwdValidCookie && eaten == FALSE,
                   "Section 13r: Intra-password OnEndEdit(ecReadOnly=1) keeps IS_PASSWORD fail-closed while TF_ES_SYNC is denied");

            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }
            pwdSvc->OnEndEdit(&stalledProbeCtx, TF_INVALID_COOKIE, &selChangeRec);
            bool stillPwdInvalidCookie = false;
            eaten = TRUE;
            pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &stillPwdInvalidCookie) &&
                   stillPwdInvalidCookie && eaten == FALSE,
                   "Section 13r: Intra-password OnEndEdit(TF_INVALID_COOKIE) preserves confirmed IS_PASSWORD before async drain");
            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }

            // 13r-1b: Transient GetValue failure (E_FAIL) during intra-password OnEndEdit must return
            //         unknown (false) rather than non-password (true), preserving confirmed IS_PASSWORD.
            stalledProbeCtx.inputScopeProp.failGetValue = true;
            pwdSvc->OnEndEdit(&stalledProbeCtx, 1, &selChangeRec);
            bool stillPwdOnGetValueFail = false;
            eaten = TRUE;
            pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &stillPwdOnGetValueFail) &&
                   stillPwdOnGetValueFail && eaten == FALSE,
                   "Section 13r: Intra-password OnEndEdit preserves confirmed IS_PASSWORD when GetValue returns E_FAIL");
            stalledProbeCtx.inputScopeProp.failGetValue = false;
            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }

            // 13r-2: Leaving <input type="password"> to <textarea> (IS_DEFAULT) updates immediately
            //        via OnEndEdit ecReadOnly even while TF_ES_SYNC remains blocked.
            stalledProbeCtx.inputScopeProp.scope = IS_DEFAULT;
            pwdSvc->OnEndEdit(&stalledProbeCtx, 1, &selChangeRec);
            bool afterEndEditPwd = true;
            Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &afterEndEditPwd) &&
                   !afterEndEditPwd && stalledProbeCtx.backend.queuedAsyncSessions.empty(),
                   "Section 13r: OnEndEdit(ecReadOnly=1) updates IS_PASSWORD -> IS_DEFAULT zero-lock while TF_ES_SYNC is denied");
            eaten = FALSE;
            pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            Expect(eaten == TRUE,
                   "Section 13r: Chinese typing resumes immediately on same ITfContext* without OnSetFocus");

            // 13r-3: Moving from <textarea> (with active composition) into <input type="password">
            //        updates immediately via OnEndEdit ecReadOnly while TF_ES_SYNC is blocked,
            //        cleans up active composition, and blocks password keystroke 1 fail-closed.
            eaten = FALSE;
            pwdSvc->OnKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }
            Expect(pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing(),
                   "Section 13r: Active composition established prior to IS_DEFAULT -> IS_PASSWORD transition");
            stalledProbeCtx.inputScopeProp.scope = IS_PASSWORD;
            pwdSvc->OnEndEdit(&stalledProbeCtx, 1, &selChangeRec);
            bool enteredPwd = false;
            Expect(pwdSvc->hasCachedInputScopeForTest(&stalledProbeCtx, &enteredPwd) && enteredPwd &&
                   pwdSvc->engineSessionForTest() && !pwdSvc->engineSessionForTest()->isComposing(),
                   "Section 13r: OnEndEdit(ecReadOnly=1) IS_DEFAULT -> IS_PASSWORD caches password and clears active composition");
            eaten = TRUE;
            pwdSvc->OnTestKeyDown(&stalledProbeCtx, 'A', 0, &eaten);
            Expect(eaten == FALSE,
                   "Section 13r: First keystroke after OnEndEdit IS_DEFAULT -> IS_PASSWORD passes through fail-closed");
            while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
                stalledProbeCtx.backend.drainOldestAsyncSession();
            }

            // 13r-4: Background/stale context OnEndEdit must NOT clear active context's composition
            //        or overwrite active context's IS_DEFAULT cache when pic != m_activeContext.
            asyncScopeCtx.backend.blockSyncAndQueueAsync = false;
            eaten = FALSE;
            pwdSvc->OnTestKeyDown(&asyncScopeCtx, 'A', 0, &eaten);
            eaten = FALSE;
            pwdSvc->OnKeyDown(&asyncScopeCtx, 'A', 0, &eaten);
            Expect(pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing(),
                   "Section 13r: Active composition established on asyncScopeCtx before stale OnEndEdit");
            pwdSvc->OnEndEdit(&stalledProbeCtx, 1, &selChangeRec);
            bool activeStillDefault = true;
            Expect(pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing() &&
                   pwdSvc->hasCachedInputScopeForTest(&asyncScopeCtx, &activeStillDefault) && !activeStillDefault,
                   "Section 13r: Stale background IS_PASSWORD context OnEndEdit never clears active context composition or cache");
            eaten = FALSE;
            pwdSvc->OnTestKeyDown(&asyncScopeCtx, VK_ESCAPE, 0, &eaten);
            pwdSvc->OnKeyDown(&asyncScopeCtx, VK_ESCAPE, 0, &eaten);
            asyncScopeCtx.backend.blockSyncAndQueueAsync = true;
            while (!asyncScopeCtx.backend.queuedAsyncSessions.empty()) {
                asyncScopeCtx.backend.drainOldestAsyncSession();
            }
        }

        // 13n. v1.0.36: Non-readonly async InputScope RequestEditSession E_FAIL must not wedge typing.
        MockEditableTfContext failAsyncScopeCtx;
        failAsyncScopeCtx.exposeInputScope = true;
        failAsyncScopeCtx.inputScopeProp.scope = IS_DEFAULT;
        failAsyncScopeCtx.backend.blockSyncAndQueueAsync = true;
        failAsyncScopeCtx.failAsyncReadNonFatal = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&failAsyncScopeCtx, 'A', 0, &eaten);
        Expect(eaten == TRUE,
               "Section 13n: Non-readonly E_FAIL on async InputScope probe fails open instead of permanently wedging English");

        // 13o. v1.0.36: Transient TF_E_SYNCHRONOUS on OnTestKeyUp must not destroy active composition.
        MockEditableTfContext keyUpResilienceCtx;
        keyUpResilienceCtx.exposeInputScope = true;
        keyUpResilienceCtx.inputScopeProp.scope = IS_DEFAULT;
        keyUpResilienceCtx.backend.rejectStartCompositionNullOk = true; // forces floating input buffer
        eaten = FALSE;
        pwdSvc->OnTestKeyDown(&keyUpResilienceCtx, 'N', 0, &eaten);
        pwdSvc->OnKeyDown(&keyUpResilienceCtx, 'N', 0, &eaten);
        Expect(pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing(),
               "Section 13o: Floating-buffer composition active before OnTestKeyUp");
        keyUpResilienceCtx.backend.blockSyncAndQueueAsync = true;
        eaten = FALSE;
        pwdSvc->OnTestKeyUp(&keyUpResilienceCtx, 'N', 0, &eaten);
        Expect(pwdSvc->engineSessionForTest() && pwdSvc->engineSessionForTest()->isComposing(),
               "Section 13o: Transient TF_E_SYNCHRONOUS on OnTestKeyUp preserves active floating-buffer composition");
        pwdSvc->OnTestKeyDown(&keyUpResilienceCtx, VK_ESCAPE, 0, &eaten);
        pwdSvc->OnKeyDown(&keyUpResilienceCtx, VK_ESCAPE, 0, &eaten);
        while (!keyUpResilienceCtx.backend.queuedAsyncSessions.empty()) {
            keyUpResilienceCtx.backend.drainOldestAsyncSession();
        }

        // 13p. (Verified against real Windows 11 msctf.dll ITfCompartmentMgr in Section 10 above.)

        // 13q. v1.0.36: Non-editing step (!needsEdit) must NOT cancel an in-flight TF_S_ASYNC
        //      composition/candidate edit session, and NeedsPopupOwnerOrBandRebind detects iconic owner.
        MockEditableTfContext asyncGuardCtx;
        asyncGuardCtx.backend.provideActiveView = true;
        asyncGuardCtx.backend.layoutRect = RECT{220, 220, 222, 244};
        {
            MockSingleContextDocMgr asyncGuardDoc(&asyncGuardCtx);
            pwdSvc->OnSetFocus(&asyncGuardDoc, nullptr);
        }
        asyncGuardCtx.backend.blockSyncAndQueueAsync = true;
        KeyKeyStepResult asyncCandStep;
        asyncCandStep.handled = true;
        asyncCandStep.composingText = L"\u4F60";
        asyncCandStep.candidateVisible = true;
        asyncCandStep.candidates = {L"\u4F60", L"\u64EC"};
        asyncCandStep.allCandidates = asyncCandStep.candidates;
        HRESULT hr13q = pwdSvc->applyStepResultForTest(&asyncGuardCtx, asyncCandStep);
        Expect(hr13q == TF_S_ASYNC && pwdSvc->pendingAsyncEditCountForTest() == 1,
               "Section 13q: Queued TF_S_ASYNC composition increments pendingAsyncEditCount");
        KeyKeyStepResult nonEditStep;
        nonEditStep.handled = false;
        pwdSvc->applyStepResultForTest(&asyncGuardCtx, nonEditStep);
        Expect(pwdSvc->pendingAsyncEditCountForTest() == 1 && asyncGuardCtx.backend.queuedAsyncSessions.size() == 1,
               "Section 13q: Intervening !needsEdit step preserves pending TF_S_ASYNC session");
        while (!asyncGuardCtx.backend.queuedAsyncSessions.empty()) {
            asyncGuardCtx.backend.drainOldestAsyncSession();
        }
        Expect(pwdSvc->pendingAsyncEditCountForTest() == 0 && pwdSvc->candidateWindowForTest().isVisible(),
               "Section 13q: Drained TF_S_ASYNC edit session still presents CandidateWindow cleanly");
        KeyKeyStepResult clearStep13q;
        clearStep13q.handled = true;
        asyncGuardCtx.backend.blockSyncAndQueueAsync = false;
        pwdSvc->applyStepResultForTest(&asyncGuardCtx, clearStep13q);
        {
            HWND minOwner = CreateWindowExW(
                0, L"STATIC", L"MinOwner13q", WS_OVERLAPPED | WS_MINIMIZE,
                0, 0, 100, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            HWND ownedPop = minOwner ? CreateWindowExW(
                WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"OwnedPop13q", WS_POPUP,
                0, 0, 50, 50, minOwner, nullptr, GetModuleHandleW(nullptr), nullptr) : nullptr;
            Expect(minOwner != nullptr && ownedPop != nullptr &&
                       IsPopupOwnerDegraded(minOwner) &&
                       NeedsPopupOwnerOrBandRebind(ownedPop, nullptr),
                   "Section 13q: NeedsPopupOwnerOrBandRebind detects minimized GW_OWNER even when desiredOwner==nullptr");
            if (ownedPop) DestroyWindow(ownedPop);
            if (minOwner) DestroyWindow(minOwner);
        }

        SetKeyboardState(savedKeys);
        pwdSvc->Deactivate();
        while (!asyncScopeCtx.backend.queuedAsyncSessions.empty()) {
            asyncScopeCtx.backend.drainOldestAsyncSession();
        }
        while (!asyncPwdCtx.backend.queuedAsyncSessions.empty()) {
            asyncPwdCtx.backend.drainOldestAsyncSession();
        }
        while (!asyncEmptySelCtx.backend.queuedAsyncSessions.empty()) {
            asyncEmptySelCtx.backend.drainOldestAsyncSession();
        }
        while (!asyncPwdThenEmptyCtx.backend.queuedAsyncSessions.empty()) {
            asyncPwdThenEmptyCtx.backend.drainOldestAsyncSession();
        }
        while (!staleCtx.backend.queuedAsyncSessions.empty()) {
            staleCtx.backend.drainOldestAsyncSession();
        }
        while (!droppedProbeCtx.backend.queuedAsyncSessions.empty()) {
            droppedProbeCtx.backend.drainOldestAsyncSession();
        }
        while (!staleFocusCtx.backend.queuedAsyncSessions.empty()) {
            staleFocusCtx.backend.drainOldestAsyncSession();
        }
        while (!stalledProbeCtx.backend.queuedAsyncSessions.empty()) {
            stalledProbeCtx.backend.drainOldestAsyncSession();
        }
        while (!focusPreProbeCtx.backend.queuedAsyncSessions.empty()) {
            focusPreProbeCtx.backend.drainOldestAsyncSession();
        }
        while (!keyUpResilienceCtx.backend.queuedAsyncSessions.empty()) {
            keyUpResilienceCtx.backend.drainOldestAsyncSession();
        }
        while (!asyncGuardCtx.backend.queuedAsyncSessions.empty()) {
            asyncGuardCtx.backend.drainOldestAsyncSession();
        }
        pwdSvc->Release();
        Expect(asyncScopeCtx.refCount() == 1 && asyncPwdCtx.refCount() == 1 &&
               asyncEmptySelCtx.refCount() == 1 && asyncPwdThenEmptyCtx.refCount() == 1 &&
               emptySelCtx.refCount() == 1 && staleCtx.refCount() == 1 &&
               droppedProbeCtx.refCount() == 1 && staleFocusCtx.refCount() == 1 &&
               getPropOnlyCtx.refCount() == 1 && focusPreProbeCtx.refCount() == 1 &&
               stalledProbeCtx.refCount() == 1 && failAsyncScopeCtx.refCount() == 1 &&
               keyUpResilienceCtx.refCount() == 1 && asyncGuardCtx.refCount() == 1,
               "Section 13: All InputScope mock contexts release cleanly with zero COM ref leaks");
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
    }

    // 14. Quiet single-popup lifecycle, keyboard SymbolWindow & toggle, disabled SimpToggle, and CJK .cin tray glyph
    {
        std::filesystem::path uxUser = tempUser / "UxQuietUser";
        std::filesystem::create_directories(uxUser / "DataTables" / "Generic", ec);
        {
            std::ofstream cinF(uxUser / "DataTables" / "Generic" / "dayi_test.cin", std::ios::binary);
            cinF << "%gen_inp\n%ename DayiTest\n%cname \xE5\xA4\xA7\xE6\x98\x93\n%selkey 123456789\n"
                 << "%keyname begin\na \xE4\xBA\xBA\n%keyname end\n%chardef begin\na \xE4\xBA\xBA\n%chardef end\n";
        }
        {
            std::ofstream cinF(uxUser / "DataTables" / "Generic" / "HK.cin", std::ios::binary);
            cinF << "%gen_inp\n%ename HK\n%cname HK\n%selkey 123456789\n"
                 << "%keyname begin\na \xE4\xBA\xBA\n%keyname end\n%chardef begin\na \xE4\xBA\xBA\n%chardef end\n";
        }
        {
            std::ofstream plist(uxUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>"
                  << "<key>PrimaryInputMethod</key><string>Generic-dayi_test-cin</string>"
                  << "<key>ChineseConverterToggleKey</key><string></string>"
                  << "<key>UiLanguage</key><string>zh-HK</string>"
                  << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", uxUser.wstring().c_str());

        MockThreadMgr uxTm;
        auto* uxSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(uxSvc->ActivateEx(&uxTm, 44, 0)), "Section 14: ActivateEx succeeds for quiet UX test");

        // 14a. Disabled ChineseConverterToggleKey unpreserves SimpToggle and omits shortcut suffix from tray menu
        Expect(!uxTm.hasPreservedKey(GUID_KeyKeyPreservedKey_SimpToggle) &&
               uxTm.preservedKeyVk(GUID_KeyKeyPreservedKey_SimpToggle) == 0,
               "Section 14a: Empty ChineseConverterToggleKey unpreserves SimpToggle shortcut");
        if (uxTm.activeLangBarItem) {
            ITfLangBarItemButton* lbBtn = nullptr;
            if (SUCCEEDED(uxTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                auto* concreteBtn = static_cast<KeyKeyLangBarButton*>(lbBtn);
                HMENU hPopup = concreteBtn->buildWin32PopupMenu();
                if (hPopup) {
                    wchar_t labelBuf[128] = {};
                    GetMenuStringW(hPopup, 1003, labelBuf, 128, MF_BYCOMMAND);
                    std::wstring simpLabel(labelBuf);
                    Expect(!simpLabel.empty() && simpLabel.find(L"Ctrl+Alt+") == std::wstring::npos,
                           "Section 14a: Tray menu omits Ctrl+Alt+ shortcut label when SimpToggle is disabled");
                    DestroyMenu(hPopup);
                }
                lbBtn->Release();
            }
        }

        // 14b. Smart CJK custom-.cin tray glyph (大易 -> 大, ASCII HK -> 中)
        Expect(uxSvc->currentModeBadgeGlyph() == L"\u5927",
               "Section 14b: CJK custom .cin (%cname 大易) displays first CJK character 大 on taskbar tray badge");
        uxSvc->selectInputMethodFromLangBar("Generic-HK-cin");
        Expect(uxSvc->currentModeBadgeGlyph() == L"\u4E2D",
               "Section 14b: ASCII custom .cin (%cname HK) keeps clean 中 on taskbar tray badge");

        // 14c. Separate m_toolTipWindow (cursor-anchored reverse-lookup, hidden while CandidateWindow open)
        //      vs m_notifyWindow (opt-in status toast surviving subsequent typing without premature <50ms kill)
        MockEditableTfContext uxCtx;
        KeyKeyStepResult tipStep;
        tipStep.handled = true;
        tipStep.stateChanged = true;
        tipStep.toolTipText = L"\u53CD\u67E5\u6E2C\u8A66";
        uxSvc->applyStepResultForTest(&uxCtx, tipStep);
        Expect(uxSvc->toolTipWindowForTest().isVisible() && !uxSvc->notifyWindowForTest().isVisible(),
               "Section 14c: Standalone tooltip displays on dedicated m_toolTipWindow when CandidateWindow is hidden");

        KeyKeyStepResult toastStep;
        toastStep.handled = true;
        toastStep.stateChanged = true;
        toastStep.statusToastTitle = L"KeyKey";
        toastStep.statusToastBody = L"\u667A\u6167\u7CB5\u8A9E";
        uxSvc->applyStepResultForTest(&uxCtx, toastStep);
        Expect(uxSvc->notifyWindowForTest().isVisible(),
               "Section 14c: Opt-in status toast displays on m_notifyWindow");

        KeyKeyStepResult candAndTipStep;
        candAndTipStep.handled = true;
        candAndTipStep.stateChanged = true;
        candAndTipStep.composingText = L"go";
        candAndTipStep.candidateVisible = true;
        candAndTipStep.candidates = {L"\u500B", L"\u5462"};
        candAndTipStep.allCandidates = candAndTipStep.candidates;
        candAndTipStep.candidatesPerPage = 10;
        candAndTipStep.pageCount = 1;
        candAndTipStep.toolTipText = L"\u4E0D\u61C9\u540C\u6642\u986F\u793A";
        uxSvc->applyStepResultForTest(&uxCtx, candAndTipStep);
        Expect(uxSvc->candidateWindowForTest().isVisible() &&
               !uxSvc->toolTipWindowForTest().isVisible() &&
               uxSvc->notifyWindowForTest().isVisible(),
               "Section 14c: CandidateWindow suppresses m_toolTipWindow while m_notifyWindow toast survives typing");

        KeyKeyStepResult hideCandStep;
        hideCandStep.handled = true;
        hideCandStep.stateChanged = true;
        uxSvc->applyStepResultForTest(&uxCtx, hideCandStep);
        uxSvc->applyStepResultForTest(&uxCtx, tipStep);
        Expect(uxSvc->toolTipWindowForTest().isVisible(),
               "Section 14c: Reverse-lookup tooltip re-arms when idle and survives non-composing step");
        uxSvc->applyStepResultForTest(&uxCtx, hideCandStep);
        Expect(uxSvc->toolTipWindowForTest().isVisible(),
               "Section 14c: Post-commit reverse-lookup tooltip is NOT prematurely killed by idle step");
        Expect(uxSvc->toolTipWindowForTest().lastHoldDurationMsForTest() == NotifyWindow::kToolTipHoldMs &&
               uxSvc->toolTipWindowForTest().phaseForTest() == 0 &&
               uxSvc->toolTipWindowForTest().alphaForTest() == 242,
               "Section 14c: Reverse-lookup tooltip uses dedicated 10,000 ms hold at full opacity");
        Expect(uxSvc->notifyWindowForTest().lastHoldDurationMsForTest() == NotifyWindow::kDefaultToastHoldMs,
               "Section 14c: Mode-switch status toast retains 750 ms default hold duration");
        {
            BYTE tipSavedKeys[256] = {};
            GetKeyboardState(tipSavedKeys);
            BYTE tipCleanKeys[256] = {};
            SetKeyboardState(tipCleanKeys);

            BOOL tipEaten = FALSE;
            uxSvc->OnTestKeyUp(&uxCtx, VK_SPACE, 0, &tipEaten);
            uxSvc->OnKeyUp(&uxCtx, VK_SPACE, 0, &tipEaten);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip survives commit VK_SPACE key-up");

            tipEaten = FALSE;
            uxSvc->OnTestKeyDown(&uxCtx, VK_CONTROL, 0, &tipEaten);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip survives bare modifier press (VK_CONTROL)");

            tipEaten = TRUE;
            uxSvc->OnTestKeyDown(&uxCtx, VK_LEFT, 0, &tipEaten);
            Expect(tipEaten == FALSE && !uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip dismisses immediately on uneaten pass-through VK_LEFT");

            uxSvc->selectInputMethodFromLangBar("SmartCantonese");
            uxSvc->applyStepResultForTest(&uxCtx, tipStep);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip re-shown before eaten-key dismissal check");
            tipEaten = FALSE;
            uxSvc->OnTestKeyDown(&uxCtx, 'N', 0, &tipEaten);
            Expect(tipEaten == TRUE, "Section 14c: OnTestKeyDown claims 'N' in SmartCantonese");
            tipEaten = FALSE;
            uxSvc->OnKeyDown(&uxCtx, 'N', 0, &tipEaten);
            Expect(tipEaten == TRUE && !uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip dismisses immediately on next eaten key");
            tipEaten = FALSE;
            uxSvc->OnKeyDown(&uxCtx, VK_ESCAPE, 0, &tipEaten);

            uxSvc->applyStepResultForTest(&uxCtx, tipStep);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip re-shown before click-to-dismiss check");
            SendMessageW(uxSvc->toolTipWindowForTest().hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8, 8));
            Expect(!uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip dismisses immediately on mouse click");

            uxSvc->applyStepResultForTest(&uxCtx, tipStep);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip re-shown before Floating Bar toggleSymbolWindow check");
            uxSvc->toggleSymbolWindowForTest(nullptr, false);
            Expect(!uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: toggleSymbolWindow (Floating Bar [符] path) dismisses active reverse-lookup tooltip");
            if (uxSvc->symbolWindowForTest().isVisible()) {
                uxSvc->toggleSymbolWindowForTest(nullptr, false);
            }
            Expect(!uxSvc->symbolWindowForTest().isVisible(),
                   "Section 14c: SymbolWindow closed cleanly after tooltip dismissal check");

            uxSvc->applyStepResultForTest(&uxCtx, tipStep);
            Expect(uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: Reverse-lookup tooltip re-shown before togglePunctuationKeyboard check");
            RECT pkAnchor = {200, 200, 202, 224};
            uxSvc->togglePunctuationKeyboardForTest(pkAnchor);
            Expect(!uxSvc->toolTipWindowForTest().isVisible(),
                   "Section 14c: togglePunctuationKeyboard dismisses active reverse-lookup tooltip");
            if (uxSvc->punctuationKeyboardWindowForTest().isVisible()) {
                uxSvc->togglePunctuationKeyboardForTest(pkAnchor);
            }
            Expect(!uxSvc->punctuationKeyboardWindowForTest().isVisible(),
                   "Section 14c: PunctuationKeyboardWindow closed cleanly after tooltip dismissal check");

            SetKeyboardState(tipSavedKeys);
        }

        // 14d. Persistent SymbolWindow (Ctrl+Alt+., stays open across multi-symbol Enter commits, Esc closes)
        //      and PunctuationKeyboardWindow (Ctrl+Alt+,, mapped key commits punctuation & closes)
        BYTE savedKeys[256] = {};
        GetKeyboardState(savedKeys);
        BYTE cleanKeys[256] = {};
        SetKeyboardState(cleanKeys);

        BOOL eaten = FALSE;
        uxSvc->OnPreservedKey(&uxCtx, GUID_KeyKeyPreservedKey_Symbol, &eaten);
        Expect(uxSvc->punctuationKeyboardWindowForTest().isVisible(),
               "Section 14d: Ctrl+Alt+, opens PunctuationKeyboardWindow");
        size_t punctHistBefore = uxCtx.backend.committedHistory.size();
        eaten = FALSE;
        uxSvc->OnTestKeyDown(&uxCtx, VK_OEM_COMMA, 0, &eaten);
        Expect(eaten == TRUE, "Section 14d: PunctuationKeyboardWindow claims mapped VK_OEM_COMMA");
        eaten = FALSE;
        uxSvc->OnKeyDown(&uxCtx, VK_OEM_COMMA, 0, &eaten);
        Expect(eaten == TRUE && !uxSvc->punctuationKeyboardWindowForTest().isVisible() &&
               uxCtx.backend.committedHistory.size() > punctHistBefore &&
               uxCtx.backend.committedHistory.back() == L"\uFF0C",
               "Section 14d: PunctuationKeyboardWindow commits full-width '，' and closes cleanly");

        uxSvc->OnPreservedKey(&uxCtx, GUID_KeyKeyPreservedKey_SymbolTable, &eaten);
        Expect(uxSvc->symbolWindowForTest().isVisible() && uxSvc->symbolWindowForTest().selectedSlot() == 0,
               "Section 14d: First Ctrl+Alt+. opens SymbolWindow with slot 0 selected");
        uxSvc->OnPreservedKey(&uxCtx, GUID_KeyKeyPreservedKey_SymbolTable, &eaten);
        Expect(!uxSvc->symbolWindowForTest().isVisible(),
               "Section 14d: Second Ctrl+Alt+. toggles SymbolWindow closed");

        uxSvc->OnPreservedKey(&uxCtx, GUID_KeyKeyPreservedKey_SymbolTable, &eaten);
        Expect(uxSvc->symbolWindowForTest().isVisible(), "Section 14d: Re-open SymbolWindow for keyboard nav");
        eaten = FALSE;
        uxSvc->OnTestKeyDown(&uxCtx, VK_RIGHT, 0, &eaten);
        Expect(eaten == TRUE, "Section 14d: OnTestKeyDown claims VK_RIGHT while SymbolWindow is visible");
        eaten = FALSE;
        uxSvc->OnKeyDown(&uxCtx, VK_RIGHT, 0, &eaten);
        Expect(eaten == TRUE && uxSvc->symbolWindowForTest().selectedSlot() == 1,
               "Section 14d: VK_RIGHT advances active SymbolWindow slot to 1");
        size_t histBefore = uxCtx.backend.committedHistory.size();
        eaten = FALSE;
        uxSvc->OnKeyDown(&uxCtx, VK_RETURN, 0, &eaten);
        Expect(eaten == TRUE && uxSvc->symbolWindowForTest().isVisible() &&
               uxCtx.backend.committedHistory.size() > histBefore &&
               !uxCtx.backend.committedHistory.back().empty(),
               "Section 14d: VK_RETURN commits selected symbol AND keeps persistent SymbolWindow open for multi-insert");
        eaten = FALSE;
        uxSvc->OnKeyDown(&uxCtx, VK_ESCAPE, 0, &eaten);
        Expect(eaten == TRUE && !uxSvc->symbolWindowForTest().isVisible(),
               "Section 14d: VK_ESCAPE closes persistent SymbolWindow cleanly");

        // 14e. Calibrated typing UI sizing (true pt->DIP CandidateWindow, 28pt multi-page footer, native SM_CXSMICON tray icon)
        {
            CandidateWindow sizingCw;
            Expect(sizingCw.ensureCreated(GetModuleHandleW(nullptr)),
                   "Section 14e: CandidateWindow created for pt->DIP sizing verification");
            RECT caret = {200, 200, 202, 224};

            CandidateWindowData d14;
            d14.candidates = {L"\u9999", L"\u97FF", L"\u5411"};
            d14.selectionKeys = {L'1', L'2', L'3'};
            d14.highlightedIndex = 0;
            d14.currentPage = 0;
            d14.pageCount = 1;
            d14.horizontal = false;
            d14.fontSizePt = 14;
            d14.themeMode = "Light";
            sizingCw.updateAndShow(d14, caret);

            UINT sizingDpi = GetWindowDpiSafe(sizingCw.hwnd(), POINT{caret.left, caret.bottom});
            RECT rc14 = {};
            GetWindowRect(sizingCw.hwnd(), &rc14);
            int w14 = rc14.right - rc14.left;
            int rowH14 = sizingCw.itemRects().empty()
                ? 0
                : static_cast<int>(sizingCw.itemRects()[0].bottom - sizingCw.itemRects()[0].top);
            Expect(w14 >= ScaleByDpi(108, sizingDpi) && w14 <= ScaleByDpi(142, sizingDpi),
                   "Section 14e: 14pt single-char vertical CandidateWindow uses sleek compact width (< 156px slab)");
            Expect(rowH14 >= ScaleByDpi(26, sizingDpi),
                   "Section 14e: 14pt CandidateWindow renders true 14pt (18.67px DIP) row height >= 26px@96dpi");

            CandidateWindowData phrase14 = d14;
            phrase14.candidates = {L"\u9999\u6E2F", L"\u7CB5\u8A9E"};
            phrase14.selectionKeys = {L'1', L'2'};
            sizingCw.updateAndShow(phrase14, caret);
            RECT rcP14 = {};
            GetWindowRect(sizingCw.hwnd(), &rcP14);
            int wp14 = rcP14.right - rcP14.left;

            CandidateWindowData phrase28 = phrase14;
            phrase28.fontSizePt = 28;
            sizingCw.updateAndShow(phrase28, caret);
            RECT rcP28 = {};
            GetWindowRect(sizingCw.hwnd(), &rcP28);
            int wp28 = rcP28.right - rcP28.left;
            int rowH28 = sizingCw.itemRects().empty()
                ? 0
                : static_cast<int>(sizingCw.itemRects()[0].bottom - sizingCw.itemRects()[0].top);
            Expect(wp28 > wp14 && rowH28 >= ScaleByDpi(44, sizingDpi) && rowH28 > rowH14,
                   "Section 14e: 28pt CandidateWindow scales both width and row height proportionally without clipping");

            // 28pt single-char multi-page vertical CandidateWindow (e.g. 10/12) widens footer cleanly without wrapping/clipping
            CandidateWindowData singlePaged28 = d14;
            singlePaged28.fontSizePt = 28;
            singlePaged28.currentPage = 9;
            singlePaged28.pageCount = 12;
            sizingCw.updateAndShow(singlePaged28, caret);
            RECT rcPaged28 = {};
            GetWindowRect(sizingCw.hwnd(), &rcPaged28);
            int wPaged28 = rcPaged28.right - rcPaged28.left;
            int pageIndAvailW = (sizingCw.prevPageRect().left - ScaleByDpi(4, sizingDpi)) - ScaleByDpi(10, sizingDpi);
            int footerBoxH = sizingCw.prevPageRect().bottom - sizingCw.prevPageRect().top;
            Expect(wPaged28 >= ScaleByDpi(144, sizingDpi) &&
                   pageIndAvailW >= ScaleByDpi(60, sizingDpi) &&
                   footerBoxH >= ScaleByDpi(30, sizingDpi),
                   "Section 14e: 28pt multi-page single-char vertical CandidateWindow preserves clip-free page indicator width & height");
            sizingCw.destroy();

            // Native-DPI taskbar icon dimension check (matches GetSystemMetricsForDpi(SM_CXSMICON, sysDpi))
            using GetDpiForSystemFn = UINT(WINAPI*)();
            using GetSystemMetricsForDpiFn = int(WINAPI*)(int, UINT);
            HMODULE user32Mod = GetModuleHandleW(L"user32.dll");
            auto fnGetDpiForSystem = user32Mod
                ? reinterpret_cast<GetDpiForSystemFn>(GetProcAddress(user32Mod, "GetDpiForSystem"))
                : nullptr;
            auto fnGetSystemMetricsForDpi = user32Mod
                ? reinterpret_cast<GetSystemMetricsForDpiFn>(GetProcAddress(user32Mod, "GetSystemMetricsForDpi"))
                : nullptr;
            UINT sysDpi = fnGetDpiForSystem ? fnGetDpiForSystem() : 0;
            if (sysDpi < 72) {
                HDC sdc = GetDC(nullptr);
                if (sdc) {
                    sysDpi = static_cast<UINT>(GetDeviceCaps(sdc, LOGPIXELSX));
                    ReleaseDC(nullptr, sdc);
                }
            }
            if (sysDpi < 72) {
                sysDpi = 96;
            }
            int rawSmIcon = fnGetSystemMetricsForDpi
                ? fnGetSystemMetricsForDpi(SM_CXSMICON, sysDpi)
                : GetSystemMetrics(SM_CXSMICON);
            int expectedSmIcon = (std::clamp)(rawSmIcon > 0 ? rawSmIcon : 16, 16, 64);

            if (uxTm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(uxTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    HICON hIcon = nullptr;
                    HRESULT hrIcon = lbBtn->GetIcon(&hIcon);
                    bool iconOk = false;
                    if (SUCCEEDED(hrIcon) && hIcon) {
                        ICONINFO ii = {};
                        if (GetIconInfo(hIcon, &ii)) {
                            BITMAP bm = {};
                            if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(BITMAP), &bm) == sizeof(BITMAP)) {
                                iconOk = (bm.bmWidth >= 16 && bm.bmWidth <= 64 &&
                                          bm.bmWidth == bm.bmHeight &&
                                          bm.bmWidth == expectedSmIcon);
                            }
                            if (ii.hbmColor) DeleteObject(ii.hbmColor);
                            if (ii.hbmMask) DeleteObject(ii.hbmMask);
                        }
                        DestroyIcon(hIcon);
                    }
                    Expect(iconOk, "Section 14e: LangBarButton::GetIcon renders crisp square HICON at native SM_CXSMICON size");
                    lbBtn->Release();
                }
            }
        }

        SetKeyboardState(savedKeys);
        uxSvc->Deactivate();
        uxSvc->Release();
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
    }

    // 15. VFR-1, VFR-2 & CB-8: {0,0} origin DPI, Shift+1..9 wide badges, non-activating popup drag,
    //     and ITfTextEditSink::OnEndEdit / OnSetFocus pending Shift-tap cancellation.
    {
        // 15a. GetWindowDpiSafe with {0,0} origin anchor and explicit hasFallbackPt=true
        UINT originDpi = GetWindowDpiSafe(nullptr, POINT{0, 0}, true);
        Expect(originDpi >= 96 && originDpi <= 480,
               "Section 15a: GetWindowDpiSafe(nullptr, {0,0}, true) resolves valid primary monitor DPI");

        // 15b. CandidateWindow Shift+1..9 wide badge widening & non-activating drag
        CandidateWindow cw;
        Expect(cw.ensureCreated(GetModuleHandleW(nullptr)), "Section 15b: CandidateWindow created");
        RECT caret = {220, 220, 222, 244};

        CandidateWindowData normalData;
        normalData.candidates = {L"\u9999\u6E2F\u7279\u5225\u884C\u653F\u5340", L"\u5EE3\u6771\u8A71"};
        normalData.selectionKeys = {L'1', L'2'};
        normalData.pageCount = 1;
        normalData.fontSizePt = 14;
        cw.updateAndShow(normalData, caret);
        RECT rcNormal = {};
        GetWindowRect(cw.hwnd(), &rcNormal);

        CandidateWindowData shiftBadgeData = normalData;
        shiftBadgeData.selectionKeys = {L'!', L'@'}; // Associated Phrases -> ⇧1, ⇧2
        size_t draggedClickIdx = 999;
        cw.setCallbacks([&](size_t idx) { draggedClickIdx = idx; }, nullptr);
        cw.updateAndShow(shiftBadgeData, caret);
        RECT rcShift = {};
        GetWindowRect(cw.hwnd(), &rcShift);
        Expect((rcShift.right - rcShift.left) > (rcNormal.right - rcNormal.left),
               "Section 15b: Associated Phrases '!@' (⇧1/⇧2) widens CandidateWindow key box cleanly");

        // Drag CandidateWindow by (+24, +18) and confirm window moved without firing selection callback
        RECT beforeDrag = {};
        GetWindowRect(cw.hwnd(), &beforeDrag);
        SendMessageW(cw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
        SendMessageW(cw.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(34, 28));
        SendMessageW(cw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(34, 28));
        RECT afterDrag = {};
        GetWindowRect(cw.hwnd(), &afterDrag);
        Expect(afterDrag.left == beforeDrag.left + 24 && afterDrag.top == beforeDrag.top + 18 &&
               draggedClickIdx == 999,
               "Section 15b: CandidateWindow non-activating mouse drag moves popup without accidental selection");
        cw.destroy();

        // 15c. SymbolWindow non-activating mouse drag moves popup without accidental symbol click
        SymbolWindow sw;
        Expect(sw.ensureCreated(GetModuleHandleW(nullptr)), "Section 15c: SymbolWindow created");
        std::vector<KeyKeySymbolCategory> symCats(1);
        symCats[0].name = L"\u5E38\u7528\u6A19\u9EDE";
        symCats[0].isButtonList = true;
        symCats[0].items = {L"\uFF0C", L"\u3002"};
        std::wstring pickedSym;
        sw.setOnSymbolSelected([&](const std::wstring& s) { pickedSym = s; });
        sw.show(symCats, caret, "Light");
        RECT swBefore = {};
        GetWindowRect(sw.hwnd(), &swBefore);
        SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16, 12));
        SendMessageW(sw.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(46, 32));
        SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(46, 32));
        RECT swAfter = {};
        GetWindowRect(sw.hwnd(), &swAfter);
        Expect(swAfter.left == swBefore.left + 30 && swAfter.top == swBefore.top + 20 &&
               pickedSym.empty(),
               "Section 15c: SymbolWindow non-activating mouse drag moves popup without accidental symbol pick");
        sw.destroy();

        // 15d. CB-8 TSF ITfTextEditSink QI + OnEndEdit / OnSetFocus pending Shift-tap cancel
        class MockExternalEditRecord final : public ITfEditRecord {
        public:
            STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                if (!ppv) return E_INVALIDARG;
                if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditRecord)) {
                    *ppv = static_cast<ITfEditRecord*>(this);
                    AddRef();
                    return S_OK;
                }
                *ppv = nullptr;
                return E_NOINTERFACE;
            }
            STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
            STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }
            STDMETHODIMP GetSelectionStatus(BOOL* pfChanged) override {
                if (pfChanged) *pfChanged = TRUE;
                return S_OK;
            }
            STDMETHODIMP GetTextAndPropertyUpdates(DWORD, const GUID**, ULONG, IEnumTfRanges** ppEnum) override {
                if (ppEnum) *ppEnum = nullptr;
                return E_NOTIMPL;
            }
        private:
            volatile LONG m_ref = 1;
        };

        // Opt into Shift-toggle mode before ActivateEx for Shift-tap / InWriteSession checks,
        // and verify PopupMenuBuilder + UiHostProtocol omit "(Shift)" when ignoreShiftToggle=true.
        {
            KeyKeyPopupMenuSnapshot defSnap;
            defSnap.uiLanguage = "en";
            defSnap.ignoreShiftToggle = true;
            auto defSpecs = BuildKeyKeyMenuSpecs(defSnap, false, false);
            bool foundNoShiftLabel = false;
            for (const auto& sp : defSpecs) {
                if (sp.id == kKeyKeyMenuIdToggleAlpha &&
                    sp.text == L"Switch to English Mode" &&
                    sp.text.find(L"(Shift)") == std::wstring::npos) {
                    foundNoShiftLabel = true;
                }
            }
            Expect(foundNoShiftLabel,
                   "Section 15d: PopupMenuBuilder omits (Shift) suffix when Shift toggle is disabled");

            KeyKeyPopupMenuSnapshot optSnap = defSnap;
            optSnap.ignoreShiftToggle = false;
            auto optSpecs = BuildKeyKeyMenuSpecs(optSnap, false, false);
            bool foundWithShiftLabel = false;
            for (const auto& sp : optSpecs) {
                if (sp.id == kKeyKeyMenuIdToggleAlpha &&
                    sp.text == L"Switch to English Mode (Shift)") {
                    foundWithShiftLabel = true;
                }
            }
            Expect(foundWithShiftLabel,
                   "Section 15d: PopupMenuBuilder includes (Shift) suffix when Shift toggle is opted in");

            UiHostWireWriter menuWriter(UiHostCommand::ShowFloatingBar);
            menuWriter.writeMenuSnapshot(defSnap);
            UiHostWireReader menuReader(menuWriter.bytes().data(), menuWriter.bytes().size());
            UiHostCommand menuCmd = UiHostCommand::HideAll;
            KeyKeyPopupMenuSnapshot decodedSnap;
            decodedSnap.ignoreShiftToggle = false;
            Expect(menuReader.readHeader(menuCmd) && menuReader.readMenuSnapshot(decodedSnap) &&
                   decodedSnap.ignoreShiftToggle,
                   "Section 15d: UiHostProtocol round-trips ignoreShiftToggle=true on protocol v2");
            // Pre-reboot v2 packet without trailing ignoreShiftToggle byte stays backward-compatible.
            std::vector<uint8_t> legacyV2Bytes = menuWriter.bytes();
            legacyV2Bytes.pop_back();
            UiHostWireReader legacyReader(legacyV2Bytes.data(), legacyV2Bytes.size());
            KeyKeyPopupMenuSnapshot legacyDecoded;
            legacyDecoded.ignoreShiftToggle = true;
            Expect(legacyReader.readHeader(menuCmd) && legacyReader.readMenuSnapshot(legacyDecoded) &&
                   !legacyDecoded.ignoreShiftToggle,
                   "Section 15d: UiHostProtocol remains backward-compatible with pre-reboot v2 menu snapshots");

            std::ofstream shiftPlist(tempUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            shiftPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       << "<plist version=\"1.0\"><dict>\n"
                       << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                       << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                       << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>false</string>\n"
                       << "</dict></plist>\n";
        }
        MockThreadMgr editTm;
        auto* editSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(editSvc->ActivateEx(&editTm, 55, 0)), "Section 15d: ActivateEx succeeds for ITfTextEditSink test");
        MockEditableTfContext editCtx;
        MockSingleContextDocMgr editDocMgr(&editCtx);
        // OnSetFocus(docMgr) must advise IID_ITfTextEditSink directly onto editCtx's ITfSource!
        editSvc->OnSetFocus(&editDocMgr, nullptr);
        Expect(editCtx.textEditSink != nullptr,
               "Section 15d: KeyKeyTextService advises IID_ITfTextEditSink on focused context via ITfSource");

        BYTE savedKeys15[256] = {};
        GetKeyboardState(savedKeys15);
        BYTE shiftDownKeys[256] = {};
        shiftDownKeys[VK_SHIFT] = 0x80;
        SetKeyboardState(shiftDownKeys);
        BOOL eaten = FALSE;
        editSvc->OnKeyDown(&editCtx, VK_SHIFT, 0, &eaten);

        // Simulate external host selection change (Shift+Click in Notepad/Word) before Shift release
        MockExternalEditRecord extRec;
        if (editCtx.textEditSink) {
            // Own write session (InWriteSession == TRUE) must NOT cancel pending Shift tap
            editCtx.activeWriteClientId = 55;
            editCtx.textEditSink->OnEndEdit(&editCtx, 1, &extRec);
            editCtx.activeWriteClientId = TF_CLIENTID_NULL;
        }
        BYTE shiftUpKeys[256] = {};
        SetKeyboardState(shiftUpKeys);
        editSvc->OnKeyUp(&editCtx, VK_SHIFT, 0, &eaten);
        Expect(editSvc->isAlphanumericMode(),
               "Section 15d: Own ITfContext::InWriteSession OnEndEdit preserves pending Shift tap");
        // Return to Chinese mode for external edit check
        SetKeyboardState(shiftDownKeys);
        editSvc->OnKeyDown(&editCtx, VK_SHIFT, 0, &eaten);
        SetKeyboardState(shiftUpKeys);
        editSvc->OnKeyUp(&editCtx, VK_SHIFT, 0, &eaten);
        Expect(!editSvc->isAlphanumericMode(), "Section 15d: Back in Chinese mode before external OnEndEdit check");

        SetKeyboardState(shiftDownKeys);
        editSvc->OnKeyDown(&editCtx, VK_SHIFT, 0, &eaten);
        if (editCtx.textEditSink) {
            editCtx.textEditSink->OnEndEdit(&editCtx, 1, &extRec);
        }
        SetKeyboardState(shiftUpKeys);
        editSvc->OnKeyUp(&editCtx, VK_SHIFT, 0, &eaten);
        Expect(!editSvc->isAlphanumericMode(),
               "Section 15d: External ITfTextEditSink::OnEndEdit cancels pending Shift tap (Shift+Click guard)");

        // Also verify OnSetFocus cancels pending Shift tap
        SetKeyboardState(shiftDownKeys);
        editSvc->OnKeyDown(&editCtx, VK_SHIFT, 0, &eaten);
        editSvc->OnSetFocus(FALSE);
        SetKeyboardState(shiftUpKeys);
        editSvc->OnKeyUp(&editCtx, VK_SHIFT, 0, &eaten);
        Expect(!editSvc->isAlphanumericMode(),
               "Section 15d: OnSetFocus cancels pending Shift tap before Shift release");

        SetKeyboardState(savedKeys15);
        editSvc->Deactivate();
        Expect(editCtx.textEditSink == nullptr,
               "Section 15d: Deactivate cleanly unadvises IID_ITfTextEditSink from focused context");
        editSvc->Release();

        // Verify OnTestKeyDown(VK_CAPITAL) commits active SmartCantonese composition residue even when host skips OnKeyDown
        {
            std::ofstream capPlist(tempUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            capPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                     << "<plist version=\"1.0\"><dict>\n"
                     << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                     << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>true</string>\n"
                     << "</dict></plist>\n";
        }
        MockThreadMgr capTm;
        auto* capSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(capSvc->ActivateEx(&capTm, 56, 0)), "Section 15d: ActivateEx succeeds for CapsLock OnTestKeyDown test");
        MockEditableTfContext capCtx;
        BYTE plainKeys[256] = {};
        SetKeyboardState(plainKeys);
        capSvc->OnKeyDown(&capCtx, 'H', 0, &eaten);
        capSvc->OnKeyDown(&capCtx, 'O', 0, &eaten);
        capSvc->OnKeyDown(&capCtx, 'U', 0, &eaten);
        size_t commitsBeforeCap = capCtx.backend.committedHistory.size();
        BYTE capsKeys[256] = {};
        capsKeys[VK_CAPITAL] = 0x81;
        SetKeyboardState(capsKeys);
        eaten = TRUE;
        capSvc->OnTestKeyDown(&capCtx, VK_CAPITAL, 0, &eaten);
        Expect(eaten == FALSE && capCtx.backend.committedHistory.size() > commitsBeforeCap &&
               !capCtx.backend.committedHistory.back().empty() &&
               capCtx.backend.currentComposingText.empty(),
               "Section 15d: OnTestKeyDown(VK_CAPITAL) commits active residue and returns *pfEaten=FALSE for OS Caps Lock toggle");
        SetKeyboardState(savedKeys15);
        capSvc->Deactivate();
        capSvc->Release();

        // 15e. Compact Persistent SymbolWindow with full-width 18-category dropdown (`✓`),
        //      10x4 symbol grid, Emoji/User Defined scrollable list + [Send]/[Edit], and Tab cycling
        for (const std::string& loc : std::vector<std::string>{"zh-HK", "zh-CN", "en"}) {
            std::filesystem::path symUser = tempUser / ("sym_tabs_" + loc);
            std::filesystem::create_directories(symUser, ec);
            {
                std::ofstream pl(symUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict><key>UiLanguage</key><string>" << loc << "</string></dict></plist>\n";
            }
            KeyKeyEngineRuntime rt(dataDir, symUser.wstring(), loc);
            Expect(rt.isInitialized(), "Section 15e: Runtime initialized for SymbolWindow dropdown test (" + loc + ")");
            auto cats = rt.symbolCategories();
            Expect(cats.size() == 18, "Section 15e: Exactly 18 deduplicated symbol categories loaded (" + loc + ")");

            SymbolWindow sw;
            Expect(sw.ensureCreated(GetModuleHandleW(nullptr)), "Section 15e: SymbolWindow created (" + loc + ")");
            RECT anchor = {120, 420, 380, 452};
            sw.show(cats, anchor, "Light", loc, 0);

            RECT ddRect = sw.categoryDropdownRect();
            Expect(ddRect.right - ddRect.left >= 180 && ddRect.bottom > ddRect.top,
                   "Section 15e: Full-width category dropdown button sized cleanly (" + loc + ")");
            HMENU hCatMenu = sw.buildCategoryPopupMenu();
            Expect(hCatMenu != nullptr && GetMenuItemCount(hCatMenu) == static_cast<int>(cats.size()),
                   "Section 15e: Category dropdown popup menu contains all 18 categories (" + loc + ")");
            if (hCatMenu) {
                MENUITEMINFOW mi = {};
                mi.cbSize = sizeof(mi);
                mi.fMask = MIIM_STATE;
                bool firstChecked = (GetMenuItemInfoW(hCatMenu, 0, TRUE, &mi) != FALSE) && ((mi.fState & MFS_CHECKED) != 0);
                Expect(firstChecked, "Section 15e: Active category displays checkmark in dropdown menu (" + loc + ")");
                DestroyMenu(hCatMenu);
            }

            // Cycle Tab through every category 0 -> 17 -> 0 and check list-mode [Send]/[Edit] on Emoji/User Defined
            std::set<size_t> visited;
            visited.insert(sw.selectedCategory());
            bool sawListModeControls = false;
            for (size_t step = 0; step < cats.size(); ++step) {
                std::wstring outSym;
                sw.handleNavigationKey(VK_TAB, false, outSym);
                size_t cur = sw.selectedCategory();
                visited.insert(cur);
                if (!cats[cur].isButtonList) {
                    RECT sendR = sw.sendButtonRect();
                    RECT editR = sw.editButtonRect();
                    if (sendR.right > sendR.left && editR.right > editR.left) {
                        sawListModeControls = true;
                    }
                }
            }
            Expect(visited.size() == cats.size(), "Section 15e: Tab cycling reaches all 18 categories (" + loc + ")");
            Expect(sawListModeControls, "Section 15e: Emoji / User Defined list mode exposes [Send] and [Edit...] controls (" + loc + ")");

            // Verify multi-click persistence (clicking an item commits via callback AND keeps window open)
            std::vector<std::wstring> clickedSyms;
            sw.setOnSymbolSelected([&](const std::wstring& s) { clickedSyms.push_back(s); });
            sw.selectCategory(0, false);
            if (sw.itemRects().size() >= 2) {
                RECT r0 = sw.itemRects()[0];
                RECT r1 = sw.itemRects()[1];
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r0.left + r0.right) / 2, (r0.top + r0.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((r0.left + r0.right) / 2, (r0.top + r0.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r1.left + r1.right) / 2, (r1.top + r1.bottom) / 2));
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM((r1.left + r1.right) / 2, (r1.top + r1.bottom) / 2));
            }
            Expect(clickedSyms.size() == 2 && sw.isVisible(),
                   "Section 15e: Clicking multiple symbols commits each AND keeps persistent SymbolWindow open (" + loc + ")");
            sw.destroy();
        }

        // 15f. Pre-install gap closure TSF regressions:
        //      - Dynamic GUID_KeyKeyPreservedKey_CycleIM (Ctrl+\) UnpreserveKey / PreserveKey sync
        //      - en-HK tray menu & English mode tooltip parity
        //      - WM_MOUSELEAVE clears hover state cleanly on CandidateWindow and SymbolWindow
        {
            std::filesystem::path preUser = tempUser / "pre_install_tsf";
            std::filesystem::create_directories(preUser, ec);
            {
                std::ofstream pl(preUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict>"
                   << "<key>PrimaryInputMethod</key><string>SmartCantonese</string>"
                   << "<key>UiLanguage</key><string>en-HK</string>"
                   << "<key>ToggleInputMethodWithControlBackslash</key><string>true</string>"
                   << "</dict></plist>\n";
            }
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", preUser.wstring().c_str());

            MockThreadMgr preTm;
            auto* preSvc = new KeyKeyTextService();
            Expect(SUCCEEDED(preSvc->ActivateEx(&preTm, 71, 0)), "Section 15f: ActivateEx succeeds for en-HK & Ctrl+\\ test");
            Expect(preTm.hasPreservedKey(GUID_KeyKeyPreservedKey_CycleIM),
                   "Section 15f: Ctrl+\\ CycleIM preserved when ToggleInputMethodWithControlBackslash=true");
            {
                BSTR dispBstr = nullptr;
                Expect(SUCCEEDED(preSvc->GetDisplayName(&dispBstr)) && dispBstr != nullptr &&
                       std::wstring(dispBstr) == L"KeyKey Preferences",
                       "Section 15f: GetDisplayName localizes en-HK to English");
                if (dispBstr) SysFreeString(dispBstr);
            }

            // Check en-HK tray menu & English mode tooltip parity
            preSvc->toggleAlphanumericFromLangBar();
            Expect(preSvc->currentModeTooltip() == L"KeyKey - English Mode",
                   "Section 15f: en-HK alphanumeric mode tooltip renders English");
            if (preTm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(preTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    auto* concreteBtn = static_cast<KeyKeyLangBarButton*>(lbBtn);
                    HMENU hPopup = concreteBtn->buildWin32PopupMenu();
                    bool foundEnPref = false;
                    if (hPopup) {
                        int count = GetMenuItemCount(hPopup);
                        for (int mi = 0; mi < count; ++mi) {
                            wchar_t labelBuf[128] = {};
                            if (GetMenuStringW(hPopup, static_cast<UINT>(mi), labelBuf, ARRAYSIZE(labelBuf), MF_BYPOSITION) > 0 &&
                                std::wstring(labelBuf) == L"Preferences...") {
                                foundEnPref = true;
                                break;
                            }
                        }
                        DestroyMenu(hPopup);
                    }
                    Expect(foundEnPref, "Section 15f: en-HK tray menu localizes items in English");
                    lbBtn->Release();
                }
            }
            preSvc->toggleAlphanumericFromLangBar();

            // Disable Ctrl+\ in plist and switch UiLanguage to zh-SG; verify OnSetFocus dynamically unpreserves CycleIM and localizes GetDisplayName
            {
                std::ofstream pl(preUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict>"
                   << "<key>PrimaryInputMethod</key><string>SmartCantonese</string>"
                   << "<key>UiLanguage</key><string>zh-SG</string>"
                   << "<key>ToggleInputMethodWithControlBackslash</key><string>false</string>"
                   << "</dict></plist>\n";
            }
            KeyKeyEngineRuntime::SignalConfigReloadEvent();
            MockEditableTfContext focusCtx15f;
            MockSingleContextDocMgr focusDoc15f(&focusCtx15f);
            preSvc->OnSetFocus(&focusDoc15f, nullptr);
            Expect(!preTm.hasPreservedKey(GUID_KeyKeyPreservedKey_CycleIM),
                   "Section 15f: Disabling ToggleInputMethodWithControlBackslash dynamically unpreserves Ctrl+\\");
            {
                BSTR dispBstr = nullptr;
                Expect(SUCCEEDED(preSvc->GetDisplayName(&dispBstr)) && dispBstr != nullptr &&
                       std::wstring(dispBstr) == L"KeyKey \u504F\u597D\u8BBE\u7F6E",
                       "Section 15f: GetDisplayName localizes zh-SG to Simplified Chinese");
                if (dispBstr) SysFreeString(dispBstr);
            }
            if (preTm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(preTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    auto* concreteBtn = static_cast<KeyKeyLangBarButton*>(lbBtn);
                    HMENU hPopup = concreteBtn->buildWin32PopupMenu();
                    bool foundCnUpdate = false;
                    if (hPopup) {
                        wchar_t labelBuf[128] = {};
                        if (GetMenuStringW(hPopup, 1011, labelBuf, ARRAYSIZE(labelBuf), MF_BYCOMMAND) > 0 &&
                            std::wstring(labelBuf) == L"\u68C0\u67E5\u66F4\u65B0...") {
                            foundCnUpdate = true;
                        }
                        DestroyMenu(hPopup);
                    }
                    Expect(foundCnUpdate, "Section 15f: zh-SG tray menu localizes Check for Updates (id=1011) to Simplified Chinese");
                    lbBtn->Release();
                }
            }

            // Re-enable Ctrl+\ and verify OnSetFocus dynamically re-preserves GUID_KeyKeyPreservedKey_CycleIM
            {
                std::ofstream pl(preUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict>"
                   << "<key>PrimaryInputMethod</key><string>SmartCantonese</string>"
                   << "<key>UiLanguage</key><string>en-HK</string>"
                   << "<key>ToggleInputMethodWithControlBackslash</key><string>true</string>"
                   << "</dict></plist>\n";
            }
            KeyKeyEngineRuntime::SignalConfigReloadEvent();
            preSvc->OnSetFocus(&focusDoc15f, nullptr);
            Expect(preTm.hasPreservedKey(GUID_KeyKeyPreservedKey_CycleIM),
                   "Section 15f: Re-enabling ToggleInputMethodWithControlBackslash dynamically re-preserves Ctrl+\\");

            // Verify WM_MOUSELEAVE clears hover safely on CandidateWindow and SymbolWindow
            CandidateWindow cw;
            Expect(cw.ensureCreated(GetModuleHandleW(nullptr)), "Section 15f: CandidateWindow created for WM_MOUSELEAVE test");
            CandidateWindowData cd;
            cd.candidates = {L"\u9999\u6E2F", L"\u5EE3\u6771\u8A71"};
            cd.selectionKeys = {L'1', L'2'};
            cd.themeMode = "Light";
            RECT caretRc = {140, 140, 142, 160};
            cw.updateAndShow(cd, caretRc);
            Expect(!cw.itemRects().empty(), "Section 15f: CandidateWindow populates itemRects for hover test");
            const RECT& item0 = cw.itemRects()[0];
            int cx0 = (item0.left + item0.right) / 2;
            int cy0 = (item0.top + item0.bottom) / 2;
            SendMessageW(cw.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(cx0, cy0));
            Expect(cw.hoverIndex() == 0, "Section 15f: CandidateWindow WM_MOUSEMOVE over item 0 sets hoverIndex == 0");
            SendMessageW(cw.hwnd(), WM_MOUSELEAVE, 0, 0);
            Expect(cw.hoverIndex() == -1 && cw.isVisible(),
                   "Section 15f: CandidateWindow WM_MOUSELEAVE clears hoverIndex back to -1 while staying visible");
            cw.destroy();

            preSvc->OnSetFocus(nullptr, &focusDoc15f);
            preSvc->Deactivate();
            preSvc->Release();
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
        }

        // 15g. Floating Language Bar (FloatingBarWindow) multi-DPI, 4-theme, 3-locale, Normal/Mini Mode,
        //      non-activating MA_NOACTIVATE, hit-testing, click callbacks, sibling dismissal, and plist persistence.
        {
            std::filesystem::path fbUser = tempUser / "floating_bar_tsf";
            std::filesystem::create_directories(fbUser, ec);
            {
                std::ofstream pl(fbUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   << "<plist version=\"1.0\"><dict>"
                   << "<key>PrimaryInputMethod</key><string>SmartCantonese</string>"
                   << "<key>UiLanguage</key><string>zh-HK</string>"
                   << "<key>ShouldShowFloatingBar</key><string>true</string>"
                   << "</dict></plist>\n";
            }
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", fbUser.wstring().c_str());

            // Standalone FloatingBarWindow multi-DPI, theme, locale, Normal/Mini layout & non-overlap audit
            FloatingBarWindow fb;
            Expect(fb.ensureCreated(GetModuleHandleW(nullptr)), "Section 15g: FloatingBarWindow created cleanly");
            Expect(SendMessageW(fb.hwnd(), WM_MOUSEACTIVATE, 0, 0) == MA_NOACTIVATE,
                   "Section 15g: FloatingBarWindow WM_MOUSEACTIVATE returns MA_NOACTIVATE (zero focus theft)");

            const UINT dpis[] = {96, 120, 144, 168, 192, 240};
            const char* themes[] = {"Auto", "Dark", "Light", "Classic"};
            const char* locales[] = {"zh_HK", "zh_CN", "en"};

            bool allLayoutsClean = true;
            for (const char* loc : locales) {
                for (const char* theme : themes) {
                    for (bool mini : {false, true}) {
                        FloatingBarState st;
                        st.imDisplayName = (std::string(loc) == "en") ? L"Smart Cantonese" : L"\u667A\u6167\u7CB5\u8A9E";
                        st.badgeGlyph = L"\u7CB5";
                        st.isAlphanumeric = false;
                        st.isFullWidth = false;
                        st.isSimplified = false;
                        st.symbolAvailable = true;
                        st.miniMode = mini;
                        st.themeMode = theme;
                        st.uiLanguage = loc;
                        fb.show(st, 100, 100);
                        fb.forcePaintForTest();

                        for (UINT dpi : dpis) {
                            int w = 0, h = 0;
                            fb.computeLayoutForDpi(dpi, w, h);
                            if (w <= 0 || h <= 0) {
                                allLayoutsClean = false;
                            }
                            std::vector<FloatingBarPart> expectedParts = mini
                                ? std::vector<FloatingBarPart>{
                                    FloatingBarPart::Grip, FloatingBarPart::ChiEng,
                                    FloatingBarPart::Width, FloatingBarPart::Settings}
                                : std::vector<FloatingBarPart>{
                                    FloatingBarPart::Grip, FloatingBarPart::InputMethod, FloatingBarPart::ChiEng,
                                    FloatingBarPart::Width, FloatingBarPart::TradSimp, FloatingBarPart::Symbols,
                                    FloatingBarPart::PunctKeyboard, FloatingBarPart::Settings};
                            int prevRight = -1;
                            for (FloatingBarPart part : expectedParts) {
                                RECT pr = fb.partRect(part);
                                if (pr.right <= pr.left || pr.bottom <= pr.top ||
                                    pr.left < prevRight || pr.right > w || pr.bottom > h) {
                                    allLayoutsClean = false;
                                }
                                int mx = (pr.left + pr.right) / 2;
                                int my = (pr.top + pr.bottom) / 2;
                                if (fb.hitTest(mx, my) != part) {
                                    allLayoutsClean = false;
                                }
                                prevRight = pr.right;
                            }
                        }
                    }
                }
            }
            Expect(allLayoutsClean,
                   "Section 15g: FloatingBarWindow passes 6 DPI x 4 themes x 3 locales x Normal/Mini non-overlapping layout & Direct2D paint");

            // Verify sibling floating bar dismissal (`kMsgHideSiblingBar`)
            FloatingBarWindow fbSibling;
            Expect(fbSibling.ensureCreated(GetModuleHandleW(nullptr)), "Section 15g: Sibling FloatingBarWindow created");
            FloatingBarState sibSt;
            sibSt.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
            sibSt.badgeGlyph = L"\u7CB5";
            fbSibling.show(sibSt, 120, 120);
            Expect(fbSibling.isVisible(), "Section 15g: Sibling FloatingBarWindow visible before primary show");
            fb.show(sibSt, 100, 100);
            MSG msg = {};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Expect(!fbSibling.isVisible() && fb.isVisible(),
                   "Section 15g: Showing FloatingBarWindow dismisses sibling floating bars via kMsgHideSiblingBar");
            fbSibling.destroy();
            fb.destroy();

            // End-to-end TextService + FloatingBarWindow callback & tray toggle integration
            MockThreadMgr fbTm;
            auto* fbSvc = new KeyKeyTextService();
            Expect(SUCCEEDED(fbSvc->ActivateEx(&fbTm, 72, 0)), "Section 15g: ActivateEx creates FloatingBarWindow");
            Expect(fbSvc->isFloatingBarEnabled() && fbSvc->floatingBarWindowForTest().hwnd() != nullptr,
                   "Section 15g: Desktop ActivateEx enables and creates FloatingBarWindow");

            // Click ChiEng, Width, TradSimp, Symbols on FloatingBarWindow and verify state flips cleanly
            bool beforeAlpha = fbSvc->isAlphanumericMode();
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::ChiEng);
            Expect(fbSvc->isAlphanumericMode() != beforeAlpha,
                   "Section 15g: FloatingBar ChiEng click toggles Chinese/English mode");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::ChiEng);

            bool beforeWidth = fbSvc->isFullWidthMode();
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Width);
            Expect(fbSvc->isFullWidthMode() != beforeWidth,
                   "Section 15g: FloatingBar Width click toggles Half/Full width mode");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Width);

            bool beforeSimp = fbSvc->isSimplifiedChineseEnabled();
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::TradSimp);
            Expect(fbSvc->isSimplifiedChineseEnabled() != beforeSimp,
                   "Section 15g: FloatingBar TradSimp click toggles Traditional/Simplified output");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::TradSimp);

            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Symbols);
            Expect(fbSvc->symbolWindowForTest().isVisible(),
                   "Section 15g: FloatingBar Symbols click opens SymbolWindow");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Symbols);
            Expect(!fbSvc->symbolWindowForTest().isVisible(),
                   "Section 15g: Second FloatingBar Symbols click toggles SymbolWindow closed");

            // v1.0.33 KeyKeyMac parity: FloatingBar PunctKeyboard pill toggles PunctuationKeyboardWindow
            // and live-syncs punctKeyboardOpen active highlight on open, second click, and close button.
            fbSvc->floatingBarWindowMutableForTest().show(fbSvc->floatingBarWindowForTest().state(), -1, -1);
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::PunctKeyboard);
            Expect(fbSvc->punctuationKeyboardWindowForTest().isVisible() &&
                       fbSvc->floatingBarWindowForTest().state().punctKeyboardOpen,
                   "Section 15g: FloatingBar PunctKeyboard click opens PunctuationKeyboardWindow and sets punctKeyboardOpen");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::PunctKeyboard);
            Expect(!fbSvc->punctuationKeyboardWindowForTest().isVisible() &&
                       !fbSvc->floatingBarWindowForTest().state().punctKeyboardOpen,
                   "Section 15g: Second FloatingBar PunctKeyboard click closes PunctuationKeyboardWindow and clears punctKeyboardOpen");
            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::PunctKeyboard);
            Expect(fbSvc->punctuationKeyboardWindowForTest().isVisible() &&
                       fbSvc->floatingBarWindowForTest().state().punctKeyboardOpen,
                   "Section 15g: Re-opened PunctuationKeyboardWindow before close-button highlight check");
            {
                const RECT closeRc = fbSvc->punctuationKeyboardWindowForTest().closeRect();
                const int cx = (closeRc.left + closeRc.right) / 2;
                const int cy = (closeRc.top + closeRc.bottom) / 2;
                SendMessageW(fbSvc->punctuationKeyboardWindowForTest().hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
                SendMessageW(fbSvc->punctuationKeyboardWindowForTest().hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
            }
            Expect(!fbSvc->punctuationKeyboardWindowForTest().isVisible() &&
                       !fbSvc->floatingBarWindowForTest().state().punctKeyboardOpen,
                   "Section 15g: Closing PunctuationKeyboardWindow via X button clears FloatingBar punctKeyboardOpen highlight");

            // UiHostProtocol ShowFloatingBar backward-compatible 2-byte punct tail round-trip & pre-reboot fallback
            {
                FloatingBarState txSt;
                txSt.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
                txSt.badgeGlyph = L"\u7CB5";
                txSt.punctKeyboardAvailable = true;
                txSt.punctKeyboardOpen = true;
                KeyKeyPopupMenuSnapshot txSnap;
                txSnap.punctuationKeyboardAvailable = false;

                UiHostWireWriter wNew(UiHostCommand::ShowFloatingBar);
                wNew.writeFloatingBarState(txSt);
                wNew.writeI32(100);
                wNew.writeI32(200);
                wNew.writeBool(false);
                wNew.writeMenuSnapshot(txSnap);
                wNew.writeBool(txSt.punctKeyboardAvailable);
                wNew.writeBool(txSt.punctKeyboardOpen);

                UiHostWireReader rNew(wNew.bytes().data(), wNew.bytes().size());
                UiHostCommand cmdNew = UiHostCommand::HideAll;
                FloatingBarState rxNew;
                int32_t rxX = 0, rxY = 0;
                bool rxUpd = true;
                KeyKeyPopupMenuSnapshot rxSnapNew;
                bool okNew = rNew.readHeader(cmdNew) &&
                             cmdNew == UiHostCommand::ShowFloatingBar &&
                             rNew.readFloatingBarState(rxNew) &&
                             rNew.readI32(rxX) && rNew.readI32(rxY) &&
                             rNew.readBool(rxUpd) &&
                             rNew.readMenuSnapshot(rxSnapNew) &&
                             rNew.readFloatingBarPunctTail(rxNew, false, false);
                Expect(okNew && rxNew.punctKeyboardAvailable && rxNew.punctKeyboardOpen,
                       "Section 15g: UiHostProtocol ShowFloatingBar round-trips punctKeyboardAvailable/Open tail");

                UiHostWireWriter wLegacy(UiHostCommand::ShowFloatingBar);
                wLegacy.writeFloatingBarState(txSt);
                wLegacy.writeI32(100);
                wLegacy.writeI32(200);
                wLegacy.writeBool(false);
                wLegacy.writeMenuSnapshot(txSnap);
                UiHostWireReader rLegacy(wLegacy.bytes().data(), wLegacy.bytes().size());
                UiHostCommand cmdLeg = UiHostCommand::HideAll;
                FloatingBarState rxLeg;
                KeyKeyPopupMenuSnapshot rxSnapLeg;
                bool okLeg = rLegacy.readHeader(cmdLeg) &&
                             cmdLeg == UiHostCommand::ShowFloatingBar &&
                             rLegacy.readFloatingBarState(rxLeg) &&
                             rLegacy.readI32(rxX) && rLegacy.readI32(rxY) &&
                             rLegacy.readBool(rxUpd) &&
                             rLegacy.readMenuSnapshot(rxSnapLeg) &&
                             rLegacy.readFloatingBarPunctTail(rxLeg, rxSnapLeg.punctuationKeyboardAvailable, true);
                Expect(okLeg && !rxLeg.punctKeyboardAvailable && rxLeg.punctKeyboardOpen,
                       "Section 15g: UiHostProtocol pre-reboot ShowFloatingBar packet falls back cleanly without tail");
            }

            fbSvc->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Symbols);
            Expect(fbSvc->symbolWindowForTest().isVisible(),
                   "Section 15g: Third FloatingBar Symbols click re-opens SymbolWindow before focus loss");
            fbSvc->OnSetFocus(FALSE);
            Expect(!fbSvc->floatingBarWindowForTest().isVisible() && !fbSvc->symbolWindowForTest().isVisible(),
                   "Section 15g: OnSetFocus(FALSE) hides FloatingBarWindow and SymbolWindow");

            // Verify Mini Mode toggle persists to plist, docks flush to right screen edge, AND preserves active Cantonese composition
            Expect(!fbSvc->isFloatingBarMiniMode(), "Section 15g: Mini Mode defaults to false");
            fbSvc->floatingBarWindowMutableForTest().show(fbSvc->floatingBarWindowForTest().state(), -1, -1);
            fbSvc->engineSessionForTest()->handleOVKey('s', 0);
            fbSvc->engineSessionForTest()->handleOVKey('i', 0);
            fbSvc->engineSessionForTest()->handleOVKey('k', 0);
            Expect(fbSvc->engineSessionForTest()->isComposing(), "Section 15g: Active Cantonese composition before Mini Mode toggle");
            fbSvc->toggleFloatingBarMiniModeFromUi();
            {
                KeyKeyPlistWriter verifyMini(KeyKeyEngineRuntime::WideToUtf8((fbUser / "com.keykeywin.KeyKey.plist").wstring()), true);
                RECT miniRc = {};
                bool gotMiniRc = fbSvc->floatingBarWindowForTest().hwnd() &&
                                 GetWindowRect(fbSvc->floatingBarWindowForTest().hwnd(), &miniRc);
                RECT workArea = {};
                MONITORINFO mi = {};
                mi.cbSize = sizeof(mi);
                HMONITOR mon = MonitorFromPoint(POINT{miniRc.left, miniRc.top}, MONITOR_DEFAULTTONEAREST);
                if (mon && GetMonitorInfoW(mon, &mi)) {
                    workArea = mi.rcWork;
                } else {
                    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
                }
                Expect(gotMiniRc && std::abs(miniRc.right - workArea.right) <= 2,
                       "Section 15g: Toggling Full->Mini docks FloatingBarWindow flush to right screen edge");
                Expect(fbSvc->isFloatingBarMiniMode() &&
                       verifyMini.getString("FloatingBarMiniMode") == "true" &&
                       fbSvc->engineSessionForTest()->isComposing(),
                       "Section 15g: toggleFloatingBarMiniModeFromUi persists FloatingBarMiniMode=true and preserves active composition");
            }
            fbSvc->engineSessionForTest()->clearComposition();
            fbSvc->toggleFloatingBarMiniModeFromUi();
            Expect(!fbSvc->isFloatingBarMiniMode(), "Section 15g: toggleFloatingBarMiniModeFromUi restores Normal Mode");

            // Verify every custom Candidate color name exposed in Preferences (including DarkGray & LightGray)
            // parses cleanly in ThemeHelper and luminance-flips default text when Background crosses dark/light.
            {
                const char* allPrefColors[] = {
                    "Purple", "Blue", "Green", "Red", "Orange", "Yellow",
                    "Black", "DarkGray", "LightGray", "White"
                };
                bool allParsed = true;
                for (const char* name : allPrefColors) {
                    D2D1_COLOR_F parsed = {};
                    if (!TryParseCustomColor(name, parsed)) {
                        allParsed = false;
                    }
                }
                Expect(allParsed, "Section 15g: ThemeHelper TryParseCustomColor parses all 10 Preferences color names including DarkGray & LightGray");
                UiPalette darkOnLight = ResolveUiPaletteWithCustomColors("Light", "", "DarkGray", "");
                UiPalette lightOnDark = ResolveUiPaletteWithCustomColors("Dark", "", "LightGray", "");
                Expect(darkOnLight.isDark && darkOnLight.textPrimary.r > 0.8f &&
                       !lightOnDark.isDark && lightOnDark.textPrimary.r < 0.3f,
                       "Section 15g: Custom DarkGray/LightGray backgrounds flip default text luminance for legibility");
            }

            Expect(fbTm.activeLangBarItem != nullptr,
                   "Section 15g: MockThreadMgr registered activeLangBarItem for tray menu checks");
            if (fbTm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                HRESULT qiHr = fbTm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn));
                Expect(SUCCEEDED(qiHr) && lbBtn != nullptr,
                       "Section 15g: activeLangBarItem implements ITfLangBarItemButton");
                if (SUCCEEDED(qiHr) && lbBtn) {
                    auto* concreteBtn = static_cast<KeyKeyLangBarButton*>(lbBtn);
                    HMENU hTray = concreteBtn->buildWin32PopupMenu(false);
                    HMENU hImMenu = concreteBtn->buildInputMethodPopupMenu();
                    MENUITEMINFOW fbMenuInfo = {};
                    fbMenuInfo.cbSize = sizeof(fbMenuInfo);
                    fbMenuInfo.fMask = MIIM_ID | MIIM_STATE;
                    bool hasShowToggle = hTray && (GetMenuItemInfoW(hTray, 1008, FALSE, &fbMenuInfo) != FALSE) &&
                                         ((fbMenuInfo.fState & MFS_CHECKED) != 0);
                    Expect(hasShowToggle,
                           "Section 15g: Tray popup menu includes checked 'Show Floating Language Bar' (ID 1008)");
                    Expect(hImMenu != nullptr && GetMenuItemCount(hImMenu) >= 3,
                           "Section 15g: FloatingBar InputMethod dropdown menu builds enabled IM list + Import .cin");
                    if (hTray) DestroyMenu(hTray);
                    if (hImMenu) DestroyMenu(hImMenu);
                    // Toggle via tray command ID 1008 -> hides bar & persists ShouldShowFloatingBar=false to plist
                    concreteBtn->executeMenuCommand(1008);
                    {
                        KeyKeyPlistWriter verifyHide(KeyKeyEngineRuntime::WideToUtf8((fbUser / "com.keykeywin.KeyKey.plist").wstring()), true);
                        Expect(!fbSvc->isFloatingBarEnabled() &&
                               !fbSvc->floatingBarWindowForTest().isVisible() &&
                               verifyHide.getString("ShouldShowFloatingBar") == "false",
                               "Section 15g: Tray menu ID 1008 hides FloatingBarWindow and persists ShouldShowFloatingBar=false");
                    }
                    concreteBtn->executeMenuCommand(1008);
                    Expect(fbSvc->isFloatingBarEnabled(),
                           "Section 15g: Tray menu ID 1008 re-enables FloatingBarWindow");
                    lbBtn->Release();
                }
            }

            // Secure mode & UILess mode must never expose FloatingBarWindow
            fbSvc->Deactivate();
            fbSvc->Release();
            auto* secFbSvc = new KeyKeyTextService();
            Expect(SUCCEEDED(secFbSvc->ActivateEx(&fbTm, 73, TF_TMF_SECUREMODE)) &&
                   !secFbSvc->isFloatingBarEnabled() &&
                   secFbSvc->floatingBarWindowForTest().hwnd() == nullptr,
                   "Section 15g: Secure mode suppresses FloatingBarWindow creation");
            secFbSvc->Deactivate();
            secFbSvc->Release();

            // Section 15i: Extended Win+Space (>2.5s) foreground-return wait + same-thread
            // KeyKey -> English (foreign OPENCLOSE=0) -> KeyKey profile switch via ITfActiveLanguageProfileNotifySink
            {
                BYTE savedKeys15i[256] = {};
                GetKeyboardState(savedKeys15i);
                BYTE plainKeys15i[256] = {};
                SetKeyboardState(plainKeys15i);

                MockThreadMgr profTm;
                auto* profSvc = new KeyKeyTextService();
                Expect(SUCCEEDED(profSvc->ActivateEx(&profTm, 74, 0)) &&
                       profTm.activeProfileSinkCount == 1 &&
                       profSvc->isProfileActiveForTest(),
                       "Section 15i: ActivateEx advises ITfActiveLanguageProfileNotifySink and starts profile-active");

                // 1. Extended Win+Space (>2.5s = 25 ticks > old 8-tick / 960ms failure cap) deferred FloatingBar reveal
                auto& bar = profSvc->floatingBarWindowMutableForTest();
                bar.hide();
                bar.setForegroundOverrideForTest(0); // Simulate ShellExperienceHost holding foreground during Win+Space
                bar.scheduleShowWhenForeground(bar.state(), 100, 100);
                Expect(!bar.isVisible() && bar.isDeferredShowPendingForTest(),
                       "Section 15i: scheduleShowWhenForeground stays deferred while Win+Space flyout owns foreground");
                for (int tick = 0; tick < 25; ++tick) {
                    SendMessageW(bar.hwnd(), WM_TIMER, FloatingBarWindow::deferredShowTimerIdForTest(), 0);
                }
                Expect(!bar.isVisible() && bar.isDeferredShowPendingForTest(),
                       "Section 15i: FloatingBarWindow still waits cleanly after 25 ticks (2.5s > legacy 960ms timeout)");
                bar.setForegroundOverrideForTest(1); // User releases Win -> host app regains foreground
                SendMessageW(bar.hwnd(), WM_TIMER, FloatingBarWindow::deferredShowTimerIdForTest(), 0);
                Expect(bar.isVisible() && !bar.isDeferredShowPendingForTest(),
                       "Section 15i: FloatingBarWindow reveals immediately once host app regains foreground after >2.5s");

                // 2. Same-thread KeyKey -> English -> KeyKey profile switch + foreign OPENCLOSE=0 isolation
                MockEditableTfContext profCtx;
                profSvc->engineSessionForTest()->handleOVKey('s', 0);
                profSvc->engineSessionForTest()->handleOVKey('i', 0);
                profSvc->engineSessionForTest()->handleOVKey('k', 0);
                Expect(!profSvc->isAlphanumericMode() && profSvc->engineSessionForTest()->isComposing(),
                       "Section 15i: KeyKey starts in Chinese mode with active Cantonese composition");

                // Switch away to English: OnActivated(KeyKey, FALSE)
                Expect(SUCCEEDED(profSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE)),
                       "Section 15i: OnActivated(KeyKey, FALSE) succeeds");
                Expect(!profSvc->isProfileActiveForTest() &&
                       !bar.isVisible() &&
                       !profSvc->engineSessionForTest()->isComposing(),
                       "Section 15i: Switching away to English hides FloatingBar, clears composition, and marks profile inactive");

                // While inactive, typing keys must pass straight through and foreign OPENCLOSE=0 must NOT strand KeyKey in English
                BOOL eatenWhileInactive = TRUE;
                Expect(SUCCEEDED(profSvc->OnTestKeyDown(&profCtx, 'A', 0, &eatenWhileInactive)) && !eatenWhileInactive,
                       "Section 15i: Inactive KeyKey profile does not eat keystrokes");
                Expect(SUCCEEDED(profSvc->OnChange(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE)) &&
                       !profSvc->isAlphanumericMode(),
                       "Section 15i: Foreign OPENCLOSE compartment event while inactive does not flip KeyKey into English mode");

                // Switch back to KeyKey: OnActivated(KeyKey, TRUE)
                Expect(SUCCEEDED(profSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, TRUE)),
                       "Section 15i: OnActivated(KeyKey, TRUE) succeeds");
                Expect(profSvc->isProfileActiveForTest() &&
                       !profSvc->isAlphanumericMode() &&
                       bar.isVisible(),
                       "Section 15i: Switching back to KeyKey restores Chinese mode and immediately re-shows FloatingBarWindow");

                // Windows 11 language-change notification (CLSID_NULL / GUID_NULL / TRUE) and co-active
                // non-keyboard TIP activations (e.g., Voice Typing Win+H, Handwriting/Pen) must NOT
                // deactivate KeyKey, hide the FloatingBar, or disable Chinese input.
                Expect(SUCCEEDED(profSvc->OnActivated(CLSID_NULL, GUID_NULL, TRUE)),
                       "Section 15i: OnActivated(CLSID_NULL, GUID_NULL, TRUE) language-change notice succeeds");
                Expect(profSvc->isProfileActiveForTest() && bar.isVisible(),
                       "Section 15i: CLSID_NULL language-change notification leaves KeyKey active and FloatingBar visible");
                static const CLSID kFakeSpeechTipClsid =
                    { 0x11111111, 0x2222, 0x3333, { 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb } };
                static const GUID kFakeSpeechProfileGuid =
                    { 0xaaaaaaaa, 0xbbbb, 0xcccc, { 0xdd, 0xee, 0xff, 0x01, 0x02, 0x03, 0x04, 0x05 } };
                Expect(SUCCEEDED(profSvc->OnActivated(kFakeSpeechTipClsid, kFakeSpeechProfileGuid, TRUE)) &&
                       SUCCEEDED(profSvc->OnActivated(kFakeSpeechTipClsid, kFakeSpeechProfileGuid, FALSE)),
                       "Section 15i: Co-active non-keyboard TIP OnActivated(TRUE/FALSE) succeeds");
                Expect(profSvc->isProfileActiveForTest() && bar.isVisible(),
                       "Section 15i: Co-active non-keyboard TIP activation/deactivation leaves KeyKey active and FloatingBar visible");

                // Typing Chinese after switch-back + foreign non-keyboard notices must produce live Cantonese candidates
                BOOL eatenAfterSwitch = FALSE;
                Expect(SUCCEEDED(profSvc->OnTestKeyDown(&profCtx, 'S', 0, &eatenAfterSwitch)) && eatenAfterSwitch,
                       "Section 15i: Active KeyKey profile still handles keystrokes after foreign/CLSID_NULL notices");
                KeyKeyStepResult cStep;
                for (char ch : std::string("sik")) {
                    cStep = profSvc->engineSessionForTest()->handleOVKey(static_cast<int>(ch), 0);
                }
                bool hasCantoCand = cStep.candidateVisible && !cStep.candidates.empty();
                Expect(hasCantoCand,
                       "Section 15i: Typing 'sik' after English -> KeyKey switch produces live Cantonese word-selection candidates");

                bar.setForegroundOverrideForTest(-1);
                profSvc->Deactivate();
                Expect(profTm.activeProfileSinkCount == 0,
                       "Section 15i: Deactivate cleanly unadvises ITfActiveLanguageProfileNotifySink");
                profSvc->Release();
                SetKeyboardState(savedKeys15i);
            }

            // Section 15j: Chromium Omnibox (IS_URL) & HTML <textarea> (IS_DEFAULT) VK_SPACE candidate paging:
            // verifies zero redundant compRange->SetText writes, zero per-keystroke input-scope read locks
            // during active composition, resilience to transient TF_E_SYNCHRONOUS refusal mid-composition,
            // and immediate m_runtime release/re-acquisition across Deactivate() -> ActivateEx().
            {
                std::filesystem::path chromeUser = tempUser / "chrome_space_paging_tsf";
                std::filesystem::create_directories(chromeUser, ec);
                {
                    std::ofstream ofs(chromeUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
                    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        << "<plist version=\"1.0\"><dict>\n"
                        << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                        << "</dict></plist>\n";
                }
                {
                    std::ofstream ofs(chromeUser / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
                    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        << "<plist version=\"1.0\"><dict>\n"
                        << "  <key>RomanizationScheme</key><string>Yale</string>\n"
                        << "  <key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string>\n"
                        << "</dict></plist>\n";
                }
                SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", chromeUser.wstring().c_str());

                MockThreadMgr chromeTm;
                auto* chromeSvc = new KeyKeyTextService();
                Expect(SUCCEEDED(chromeSvc->ActivateEx(&chromeTm, 75, 0)) && chromeSvc->hasRuntimeForTest(),
                       "Section 15j: ActivateEx initializes runtime for Chromium Omnibox/textarea Space paging test");

                BYTE savedKeys[256] = {};
                GetKeyboardState(savedKeys);
                BYTE plainKeys[256] = {};
                SetKeyboardState(plainKeys);

                auto dispatchFullKey = [&](MockEditableTfContext& ctx, WPARAM vk) -> bool {
                    BOOL eatenTestDown = FALSE;
                    BOOL eatenDown = FALSE;
                    BOOL eatenTestUp = FALSE;
                    BOOL eatenUp = FALSE;
                    chromeSvc->OnTestKeyDown(&ctx, vk, 0, &eatenTestDown);
                    if (eatenTestDown) {
                        chromeSvc->OnKeyDown(&ctx, vk, 0, &eatenDown);
                    }
                    chromeSvc->OnTestKeyUp(&ctx, vk, 0, &eatenTestUp);
                    if (eatenTestUp) {
                        chromeSvc->OnKeyUp(&ctx, vk, 0, &eatenUp);
                    }
                    return eatenTestDown != FALSE && eatenDown != FALSE;
                };

                // 15j-1. Chrome Omnibox (IS_URL) 4-phase typing & Space paging
                MockEditableTfContext omniboxCtx;
                omniboxCtx.exposeInputScope = true;
                omniboxCtx.inputScopeProp.scope = IS_URL;
                omniboxCtx.backend.provideActiveView = true;
                omniboxCtx.backend.layoutRect = RECT{120, 64, 122, 88};

                Expect(dispatchFullKey(omniboxCtx, 'S') &&
                       dispatchFullKey(omniboxCtx, 'I') &&
                       dispatchFullKey(omniboxCtx, 'K'),
                       "Section 15j: Typing 'sik' into Chrome Omnibox (IS_URL) eats all 3 keystrokes");
                Expect(chromeSvc->hasActiveCompositionForTest() &&
                       omniboxCtx.backend.currentComposingText == L"\u98DF" &&
                       chromeSvc->lastCandidateWindowDataForTest().currentPage == 0 &&
                       chromeSvc->lastCandidateWindowDataForTest().pageCount >= 3,
                       "Section 15j: 'sik' establishes inline composition '食' on candidate page 0 with >= 3 pages");

                const int setTextBeforeSpace = omniboxCtx.backend.setTextCount;
                const int readLocksBeforeSpace = omniboxCtx.backend.readOnlyEditSessionCount;

                Expect(dispatchFullKey(omniboxCtx, VK_SPACE),
                       "Section 15j: VK_SPACE in Chrome Omnibox is eaten on OnTestKeyDown and OnKeyDown");
                Expect(chromeSvc->hasActiveCompositionForTest() &&
                       omniboxCtx.backend.committedHistory.empty() &&
                       omniboxCtx.backend.currentComposingText == L"\u98DF" &&
                       chromeSvc->lastCandidateWindowDataForTest().currentPage == 1,
                       "Section 15j: VK_SPACE pages 0 -> 1 in Chrome Omnibox without committing candidate #1");
                Expect(omniboxCtx.backend.setTextCount == setTextBeforeSpace,
                       "Section 15j: Candidate-only VK_SPACE page flip performs ZERO redundant compRange->SetText calls");
                Expect(omniboxCtx.backend.readOnlyEditSessionCount == readLocksBeforeSpace,
                       "Section 15j: Active-composition VK_SPACE performs ZERO per-keystroke input-scope read locks");

                // 15j-2. Transient TF_E_SYNCHRONOUS lock refusal mid-composition (e.g. Chrome async Blink IPC)
                omniboxCtx.backend.blockSyncAndQueueAsync = true;
                Expect(dispatchFullKey(omniboxCtx, VK_SPACE),
                       "Section 15j: VK_SPACE still eaten when Chromium transiently refuses sync locks mid-composition");
                Expect(chromeSvc->hasActiveCompositionForTest() &&
                       omniboxCtx.backend.committedHistory.empty() &&
                       omniboxCtx.backend.currentComposingText == L"\u98DF" &&
                       chromeSvc->lastCandidateWindowDataForTest().currentPage == 2,
                       "Section 15j: Transient TF_E_SYNCHRONOUS mid-composition pages 1 -> 2 with zero premature commit");
                omniboxCtx.backend.blockSyncAndQueueAsync = false;

                // 15j-3. Deactivate() releases m_runtime immediately for Cicero hot-swap, and ActivateEx() re-acquires cleanly
                chromeSvc->Deactivate();
                Expect(!chromeSvc->hasRuntimeForTest(),
                       "Section 15j: Deactivate() resets m_runtime immediately so KeyKeyLexicon.klm unmaps on live upgrade");
                Expect(SUCCEEDED(chromeSvc->ActivateEx(&chromeTm, 76, 0)) && chromeSvc->hasRuntimeForTest(),
                       "Section 15j: Re-activating KeyKeyTextService after Deactivate() cleanly re-acquires m_runtime");

                // 15j-4. HTML <textarea> (IS_DEFAULT) 4-phase typing & Space paging after reactivation
                MockEditableTfContext textareaCtx;
                textareaCtx.exposeInputScope = true;
                textareaCtx.inputScopeProp.scope = IS_DEFAULT;
                textareaCtx.backend.provideActiveView = true;
                textareaCtx.backend.layoutRect = RECT{240, 260, 242, 284};
                Expect(dispatchFullKey(textareaCtx, 'S') &&
                       dispatchFullKey(textareaCtx, 'I') &&
                       dispatchFullKey(textareaCtx, 'K'),
                       "Section 15j: Typing 'sik' into HTML <textarea> (IS_DEFAULT) eats all 3 keystrokes");
                const int taSetTextBefore = textareaCtx.backend.setTextCount;
                const int taReadBefore = textareaCtx.backend.readOnlyEditSessionCount;
                Expect(dispatchFullKey(textareaCtx, VK_SPACE) &&
                       chromeSvc->hasActiveCompositionForTest() &&
                       textareaCtx.backend.committedHistory.empty() &&
                       chromeSvc->lastCandidateWindowDataForTest().currentPage == 1 &&
                       textareaCtx.backend.setTextCount == taSetTextBefore &&
                       textareaCtx.backend.readOnlyEditSessionCount == taReadBefore,
                       "Section 15j: HTML <textarea> VK_SPACE pages 0 -> 1 with zero commit, zero SetText, and zero extra read locks");

                SetKeyboardState(savedKeys);
                chromeSvc->Deactivate();
                chromeSvc->Release();
            }

            // Section 16: WinSpaceFastSwitchArchitecture — lazy 6 auxiliary popup HWNDs with preserved
            // Ctrl+Alt+, / Ctrl+Alt+. keys, <15ms warm Deactivate()->ActivateEx() round-trip, and
            // immediate KLM unmapping via Local\KeyKeyWin_EvictRuntimeEvent + DllCanUnloadNow().
            {
                std::filesystem::path fastData = tempUser / "fast_switch_data";
                std::filesystem::path fastUser = tempUser / "fast_switch_user";
                std::filesystem::create_directories(fastData / "Databases", ec);
                std::filesystem::create_directories(fastUser, ec);
                std::filesystem::path srcKlm = std::filesystem::path(dataDir) / "Databases" / "KeyKeyLexicon.klm";
                std::filesystem::path dstKlm = fastData / "Databases" / "KeyKeyLexicon.klm";
                std::filesystem::copy_file(srcKlm, dstKlm, std::filesystem::copy_options::overwrite_existing, ec);
                Expect(!ec && std::filesystem::exists(dstKlm),
                       "Section 16: Isolated KeyKeyLexicon.klm staged for Win+Space fast-switch and eviction test");

                SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", fastData.wstring().c_str());
                SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", fastUser.wstring().c_str());
                KeyKeyEngineRuntime::EvictSharedInstance();

                MockThreadMgr fastTm;
                auto* fastSvc = new KeyKeyTextService();
                Expect(SUCCEEDED(fastSvc->ActivateEx(&fastTm, 88, 0)),
                       "Section 16: ActivateEx succeeds for Win+Space fast-switch test");

                // 16a. All 6 auxiliary popup HWNDs stay null (lazy!) at ActivateEx while preserved keys remain active
                Expect(fastSvc->candidateWindowForTest().hwnd() == nullptr &&
                       fastSvc->inputBufferWindowForTest().hwnd() == nullptr &&
                       fastSvc->punctuationKeyboardWindowForTest().hwnd() == nullptr &&
                       fastSvc->notifyWindowForTest().hwnd() == nullptr &&
                       fastSvc->toolTipWindowForTest().hwnd() == nullptr &&
                       fastSvc->symbolWindowForTest().hwnd() == nullptr,
                       "Section 16a: All 6 auxiliary popup HWNDs are created lazily (nullptr right after ActivateEx)");
                Expect(fastSvc->floatingBarWindowForTest().hwnd() != nullptr &&
                       fastSvc->isSymbolPickerAvailable() &&
                       fastSvc->isPunctuationKeyboardAvailable() &&
                       fastTm.hasPreservedKey(GUID_KeyKeyPreservedKey_Symbol) &&
                       fastTm.hasPreservedKey(GUID_KeyKeyPreservedKey_SymbolTable),
                       "Section 16a: FloatingBar HWND, Symbol/Punctuation availability, and Ctrl+Alt+, / . preserved keys stay active with lazy popups");

                // 16b. 5 warm Deactivate() -> ActivateEx() Win+Space round-trips deterministically reuse
                //      the warm process runtime and FloatingBar HWND while keeping all 6 auxiliary popups lazy
                fastSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(0); // Simulate Win+Space flyout owning foreground
                const KeyKeyEngineRuntime* initialRuntimePtr = KeyKeyEngineRuntime::SharedInstance(g_hInstance).get();
                const HWND initialFloatingBarHwnd = fastSvc->floatingBarWindowForTest().hwnd();
                Expect(initialRuntimePtr != nullptr && initialFloatingBarHwnd != nullptr,
                       "Section 16b: Pre-loop warm runtime and FloatingBar HWND are active");

                bool sameRuntimeAllCycles = true;
                bool sameFloatingBarHwndAllCycles = true;
                bool lazyPopupsNullAllCycles = true;
                std::vector<double> switchSamplesMs;
                switchSamplesMs.reserve(5);
                for (int i = 0; i < 5; ++i) {
                    auto t0 = std::chrono::steady_clock::now();
                    fastSvc->Deactivate();
                    HRESULT hrRe = fastSvc->ActivateEx(&fastTm, 89 + static_cast<TfClientId>(i), 0);
                    auto t1 = std::chrono::steady_clock::now();
                    Expect(SUCCEEDED(hrRe), "Section 16b: Warm ActivateEx iteration succeeds");
                    switchSamplesMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());

                    if (KeyKeyEngineRuntime::SharedInstance(g_hInstance).get() != initialRuntimePtr) {
                        sameRuntimeAllCycles = false;
                    }
                    if (fastSvc->floatingBarWindowForTest().hwnd() != initialFloatingBarHwnd) {
                        sameFloatingBarHwndAllCycles = false;
                    }
                    if (fastSvc->candidateWindowForTest().hwnd() != nullptr ||
                        fastSvc->inputBufferWindowForTest().hwnd() != nullptr ||
                        fastSvc->punctuationKeyboardWindowForTest().hwnd() != nullptr ||
                        fastSvc->notifyWindowForTest().hwnd() != nullptr ||
                        fastSvc->toolTipWindowForTest().hwnd() != nullptr ||
                        fastSvc->symbolWindowForTest().hwnd() != nullptr) {
                        lazyPopupsNullAllCycles = false;
                    }
                }
                double totalSwitchMs = 0.0;
                for (double s : switchSamplesMs) totalSwitchMs += s;
                const double avgSwitchMs = totalSwitchMs / static_cast<double>(switchSamplesMs.size());
                std::sort(switchSamplesMs.begin(), switchSamplesMs.end());
                const double medianSwitchMs = switchSamplesMs[switchSamplesMs.size() / 2];
                std::cout << "  [Section 16b] Warm Deactivate+ActivateEx avg=" << avgSwitchMs
                          << " ms, median=" << medianSwitchMs << " ms" << std::endl;
                Expect(sameRuntimeAllCycles,
                       "Section 16b: Warm Deactivate()->ActivateEx() reuses the exact same cached runtime across all 5 cycles");
                Expect(sameFloatingBarHwndAllCycles,
                       "Section 16b: Warm Deactivate()->ActivateEx() reuses the FloatingBar HWND without destroy/recreate thrashing");
                Expect(lazyPopupsNullAllCycles,
                       "Section 16b: All 6 auxiliary popup HWNDs stay lazily uncreated across all 5 warm switch cycles");
                fastSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(-1);

                // 16c. Already-inactive host (Deactivate ran BEFORE eviction event, DllRefCount > 0):
                //      signaling Local\KeyKeyWin_EvictRuntimeEvent + DllCanUnloadNow() unmaps dstKlm immediately
                //      even while fastSvc still retains a COM reference.
                fastSvc->Deactivate();
                Expect(DllCanUnloadNow() == S_FALSE,
                       "Section 16c: DllCanUnloadNow returns S_FALSE while deactivated service is still referenced");

                std::wstring evictName16c = L"Local\\KeyKeyWin_EvictTest_" + std::to_wstring(GetCurrentProcessId()) + L"_16c";
                SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", evictName16c.c_str());
                HANDLE hEvict = CreateEventW(nullptr, TRUE, TRUE, evictName16c.c_str());
                if (hEvict) {
                    SetEvent(hEvict);
                }
                Expect(hEvict != nullptr, "Section 16c: Created isolated signaled eviction event");
                Expect(DllCanUnloadNow() == S_FALSE,
                       "Section 16c: DllCanUnloadNow returns S_FALSE when DllRefCount > 0 while evicting warm cache on signaled event");

                std::error_code delEc;
                bool removed = std::filesystem::remove(dstKlm, delEc);
                Expect(removed && !delEc && !std::filesystem::exists(dstKlm),
                       "Section 16c: Signaled eviction event + DllCanUnloadNow unmaps KeyKeyLexicon.klm immediately even for an already-inactive referenced host");

                fastSvc->Release();
                if (hEvict) {
                    ResetEvent(hEvict);
                    CloseHandle(hEvict);
                }
                SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", nullptr);

                // Also verify DllCanUnloadNow() returns S_OK once all COM refs are released
                Expect(DllCanUnloadNow() == S_OK,
                       "Section 16c: DllCanUnloadNow returns S_OK and evicts shared caches when COM refcount reaches 0");

                SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
            }

            // 17. Wave 1 TSF, Password-Safety, Async-Popup, Direct2D Device-Loss & Mixed-DPI Regressions
            {
                std::filesystem::path w1User = tempUser / "wave1_tsf_user";
                std::filesystem::create_directories(w1User, ec);
                {
                    std::ofstream loaderPlist(w1User / "com.keykeywin.KeyKey.plist", std::ios::binary);
                    loaderPlist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                << "<plist version=\"1.0\"><dict>\n"
                                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                                << "  <key>ShouldShowFloatingBar</key><string>true</string>\n"
                                << "  <key>ShouldUseTransparentStatusBar</key><string>true</string>\n"
                                << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                                << "</dict></plist>\n";
                }
                SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", w1User.wstring().c_str());
                KeyKeyEngineRuntime::EvictSharedInstance();

                MockThreadMgr w1Tm;
                auto* w1Svc = new KeyKeyTextService();
                Expect(SUCCEEDED(w1Svc->ActivateEx(&w1Tm, 120, 0)),
                       "Section 17: ActivateEx succeeds for Wave 1 TSF regression suite");

                BYTE savedKeys17[256] = {};
                GetKeyboardState(savedKeys17);
                BYTE plainKeys17[256] = {};
                SetKeyboardState(plainKeys17);

                // 17a. B-08: Single-context Chromium floating-buffer password flip (IS_DEFAULT -> IS_PASSWORD)
                //      must NOT keep eating keys when m_composition == nullptr and m_usingFloatingInputBuffer == true.
                {
                    MockEditableTfContext chromeCtx;
                    chromeCtx.exposeInputScope = true;
                    chromeCtx.inputScopeProp.scope = IS_DEFAULT;
                    chromeCtx.backend.rejectStartCompositionNullOk = true; // Force floating input buffer
                    chromeCtx.backend.provideActiveView = true;
                    chromeCtx.backend.layoutRect = RECT{320, 260, 322, 282};
                    MockSingleContextDocMgr chromeDoc(&chromeCtx);
                    w1Svc->OnSetFocus(&chromeDoc, nullptr);

                    BOOL eaten = FALSE;
                    w1Svc->OnTestKeyDown(&chromeCtx, 'G', 0, &eaten);
                    Expect(eaten == TRUE, "Section 17a: 'g' eaten in non-password floating-buffer context");
                    w1Svc->OnKeyDown(&chromeCtx, 'G', 0, &eaten);
                    w1Svc->OnTestKeyDown(&chromeCtx, 'O', 0, &eaten);
                    w1Svc->OnKeyDown(&chromeCtx, 'O', 0, &eaten);
                    Expect(w1Svc->isUsingFloatingInputBufferForTest() &&
                           !w1Svc->hasActiveCompositionForTest() &&
                           w1Svc->inputBufferWindowForTest().isVisible() &&
                           w1Svc->candidateWindowForTest().isVisible(),
                           "Section 17a: Floating input buffer + candidate window active with m_composition == nullptr");

                    // Same ITfContext* flips dynamically to IS_PASSWORD (Chromium SPA / HTML password field focus)
                    chromeCtx.inputScopeProp.scope = IS_PASSWORD;
                    eaten = TRUE;
                    w1Svc->OnTestKeyDown(&chromeCtx, 'A', 0, &eaten);
                    Expect(eaten == FALSE,
                           "Section 17a: Single-context IS_PASSWORD transition immediately passes key through (*pfEaten == FALSE)");
                    Expect(!w1Svc->isUsingFloatingInputBufferForTest() &&
                           !w1Svc->inputBufferWindowForTest().isVisible() &&
                           !w1Svc->candidateWindowForTest().isVisible(),
                           "Section 17a: Password transition hides floating input buffer & candidate window and clears session");
                }

                // 17b. B-07: Null-context OnPreservedKey & OnKeyUp fall back to m_activeContext
                {
                    MockEditableTfContext inlineCtx;
                    inlineCtx.backend.rejectStartCompositionNullOk = false;
                    MockSingleContextDocMgr inlineDoc(&inlineCtx);
                    w1Svc->OnSetFocus(&inlineDoc, nullptr);

                    BOOL eaten = FALSE;
                    w1Svc->OnTestKeyDown(&inlineCtx, 'G', 0, &eaten);
                    w1Svc->OnKeyDown(&inlineCtx, 'G', 0, &eaten);
                    w1Svc->OnTestKeyDown(&inlineCtx, 'O', 0, &eaten);
                    w1Svc->OnKeyDown(&inlineCtx, 'O', 0, &eaten);
                    Expect(w1Svc->hasActiveCompositionForTest(),
                           "Section 17b: Inline composition established before null-context preserved key");

                    eaten = FALSE;
                    w1Svc->OnPreservedKey(nullptr, GUID_KeyKeyPreservedKey_CycleIM, &eaten);
                    Expect(eaten == TRUE && !w1Svc->hasActiveCompositionForTest(),
                           "Section 17b: OnPreservedKey(nullptr, CycleIM) resolves m_activeContext and ends inline composition cleanly");

                    // Switch back to SmartCantonese, compose inline, and verify null-context OnKeyUp(nullptr, VK_SHIFT)
                    // resolves m_activeContext to flush composition, eat VK_SHIFT, and toggle English mode (opt-in Shift)
                    w1Svc->selectInputMethodFromLangBar("SmartCantonese");
                    eaten = FALSE;
                    w1Svc->OnTestKeyDown(&inlineCtx, 'G', 0, &eaten);
                    w1Svc->OnKeyDown(&inlineCtx, 'G', 0, &eaten);
                    Expect(w1Svc->hasActiveCompositionForTest(),
                           "Section 17b: Inline composition established before null-context VK_SHIFT");
                    eaten = FALSE;
                    w1Svc->OnKeyDown(&inlineCtx, VK_SHIFT, 0, &eaten);
                    eaten = FALSE;
                    w1Svc->OnKeyUp(nullptr, VK_SHIFT, 0, &eaten);
                    Expect(eaten == TRUE && !w1Svc->hasActiveCompositionForTest() && w1Svc->isAlphanumericMode(),
                           "Section 17b: OnKeyUp(nullptr, VK_SHIFT) eats key, flushes inline composition via m_activeContext, and toggles English mode");
                    if (w1Svc->engineSessionForTest()) {
                        w1Svc->engineSessionForTest()->setAlphanumericMode(false);
                    }
                }

                // 17c. B-10, B-11, B-12: Async deferred tooltip, OnCompositionTerminated clearing m_pendingCommitText,
                //      and failed floating-buffer commit hiding popups
                {
                    MockEditableTfContext asyncCtx;
                    asyncCtx.backend.blockSyncAndQueueAsync = true;
                    MockSingleContextDocMgr asyncDoc(&asyncCtx);
                    w1Svc->OnSetFocus(&asyncDoc, nullptr);

                    KeyKeyStepResult asyncStep;
                    asyncStep.handled = true;
                    asyncStep.committedText = L"\u597D"; // 好
                    asyncStep.toolTipText = L"AsyncDeferredTooltip";
                    HRESULT hrAsync = w1Svc->applyStepResultForTest(&asyncCtx, asyncStep);
                    Expect(hrAsync == TF_S_ASYNC &&
                           w1Svc->pendingCommitText() == L"\u597D" &&
                           !w1Svc->toolTipWindowForTest().isVisible(),
                           "Section 17c: TF_S_ASYNC defers auxiliary tooltip until async edit session executes");

                    Expect(!asyncCtx.backend.queuedAsyncSessions.empty() &&
                           SUCCEEDED(asyncCtx.backend.drainOldestAsyncSession()),
                           "Section 17c: Queued async edit session drained cleanly");
                    Expect(w1Svc->pendingCommitText().empty() &&
                           w1Svc->toolTipWindowForTest().isVisible() &&
                           !asyncCtx.backend.committedHistory.empty() &&
                           asyncCtx.backend.committedHistory.back() == L"\u597D",
                           "Section 17c: Async completion commits text, clears pendingCommitText, and reveals deferred tooltip");

                    // Queue a second async commit, then trigger OnCompositionTerminated -> clears pendingCommitText (B-11)
                    KeyKeyStepResult asyncStep2;
                    asyncStep2.handled = true;
                    asyncStep2.committedText = L"\u5F85"; // 待
                    HRESULT hrAsync2 = w1Svc->applyStepResultForTest(&asyncCtx, asyncStep2);
                    Expect(hrAsync2 == TF_S_ASYNC && w1Svc->pendingCommitText() == L"\u5F85",
                           "Section 17c: Second async commit queued before termination");
                    w1Svc->OnCompositionTerminated(1, nullptr);
                    Expect(w1Svc->pendingCommitText().empty(),
                           "Section 17c: OnCompositionTerminated clears stale m_pendingCommitText (B-11)");
                    while (!asyncCtx.backend.queuedAsyncSessions.empty()) {
                        asyncCtx.backend.drainOldestAsyncSession();
                    }

                    // Failed floating-buffer commit must clean up floating input buffer & candidate popups (B-10)
                    MockEditableTfContext failFloatCtx;
                    failFloatCtx.backend.rejectStartCompositionNullOk = true;
                    MockSingleContextDocMgr failFloatDoc(&failFloatCtx);
                    w1Svc->OnSetFocus(&failFloatDoc, nullptr);
                    BOOL eaten = FALSE;
                    w1Svc->OnTestKeyDown(&failFloatCtx, 'G', 0, &eaten);
                    w1Svc->OnKeyDown(&failFloatCtx, 'G', 0, &eaten);
                    Expect(w1Svc->isUsingFloatingInputBufferForTest() &&
                           w1Svc->inputBufferWindowForTest().isVisible(),
                           "Section 17c: Floating buffer visible prior to failed commit");
                    failFloatCtx.backend.failSetText = true;
                    KeyKeyStepResult commitFailStep;
                    commitFailStep.handled = true;
                    commitFailStep.committedText = L"\u9AD8"; // 高
                    HRESULT hrFail = w1Svc->applyStepResultForTest(&failFloatCtx, commitFailStep);
                    Expect(FAILED(hrFail) &&
                           !w1Svc->isUsingFloatingInputBufferForTest() &&
                           !w1Svc->inputBufferWindowForTest().isVisible() &&
                           !w1Svc->candidateWindowForTest().isVisible(),
                           "Section 17c: Failed floating-buffer commit hides InputBufferWindow & CandidateWindow cleanly (B-10)");
                }
                SetKeyboardState(savedKeys17);

                // 17d. B-03: SymbolWindow custom DropdownMenuRunner callback selects category cleanly
                {
                    auto cats = KeyKeyEngineRuntime::SharedInstance(g_hInstance)->symbolCategories();
                    auto& symWin = w1Svc->symbolWindowMutableForTest();
                    symWin.ensureCreated(g_hInstance);
                    bool runnerCalled = false;
                    symWin.setDropdownMenuRunner([&runnerCalled](HMENU hMenu, POINT) -> UINT {
                        runnerCalled = (hMenu != nullptr);
                        if (hMenu) {
                            DestroyMenu(hMenu);
                        }
                        return 102; // category index 2
                    });
                    symWin.show(cats, RECT{200, 200, 202, 224}, "Light", "zh_HK", 0);
                    symWin.triggerCategoryDropdownForTest();
                    Expect(runnerCalled && symWin.selectedCategory() == 2,
                           "Section 17d: SymbolWindow DropdownMenuRunner executes cleanly and selects category 2 (B-03)");
                }

                // 17e. B-13: FloatingBarWindow mouse-leave reset & SymbolWindow/PunctuationKeyboardWindow capture release on hide()
                {
                    auto& fb = w1Svc->floatingBarWindowMutableForTest();
                    fb.setForegroundOverrideForTest(1);
                    FloatingBarState fbState;
                    fbState.imDisplayName = L"\u5EE3\u6771\u8A71";
                    fbState.badgeGlyph = L"\u7CB5";
                    fbState.transparentStatusBar = true;
                    fb.show(fbState, 120, 120);
                    SendMessageW(fb.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(10, 10));
                    Expect(fb.isTrackingMouseLeaveForTest(),
                           "Section 17e: FloatingBar tracks mouse leave on WM_MOUSEMOVE");
                    fb.hide();
                    Expect(!fb.isTrackingMouseLeaveForTest(),
                           "Section 17e: FloatingBar::hide() resets m_trackingMouseLeave = false (B-13)");
                    fb.show(fbState, 120, 120);
                    BYTE alpha = 255;
                    DWORD flags = 0;
                    GetLayeredWindowAttributes(fb.hwnd(), nullptr, &alpha, &flags);
                    Expect(!fb.isTrackingMouseLeaveForTest() && alpha < 255,
                           "Section 17e: Re-shown transparent FloatingBar starts translucent without stuck mouse-leave state");
                    fb.setForegroundOverrideForTest(-1);

                    auto& symWin = w1Svc->symbolWindowMutableForTest();
                    SetCapture(symWin.hwnd());
                    symWin.hide();
                    Expect(GetCapture() != symWin.hwnd(),
                           "Section 17e: SymbolWindow::hide() releases Win32 mouse capture (B-13)");

                    auto& puncWin = w1Svc->punctuationKeyboardWindowMutableForTest();
                    puncWin.ensureCreated(g_hInstance);
                    puncWin.show(RECT{200, 200, 202, 224}, false, "Light", "zh_HK");
                    SetCapture(puncWin.hwnd());
                    puncWin.hide();
                    Expect(GetCapture() != puncWin.hwnd(),
                           "Section 17e: PunctuationKeyboardWindow::hide() releases Win32 mouse capture (B-13)");
                }

                // 17f. B-15: Direct2D D2DERR_RECREATE_TARGET bounded single retry across all 6 popup windows
                {
                    auto cats = KeyKeyEngineRuntime::SharedInstance(g_hInstance)->symbolCategories();
                    auto& fb = w1Svc->floatingBarWindowMutableForTest();
                    fb.setForegroundOverrideForTest(1);
                    FloatingBarState fbState;
                    fbState.imDisplayName = L"\u5EE3\u6771\u8A71";
                    fbState.badgeGlyph = L"\u7CB5";
                    fb.show(fbState, 140, 140);
                    fb.forceRecreateTargetOnceForTest();
                    fb.forcePaintForTest();
                    Expect(fb.hasRenderTargetForTest(),
                           "Section 17f: FloatingBarWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    auto& cand = w1Svc->candidateWindowMutableForTest();
                    cand.ensureCreated(g_hInstance);
                    CandidateWindowData cdata;
                    cdata.candidates = {L"\u9AD8", L"\u544A"};
                    cdata.selectionKeys = {L'1', L'2'};
                    cand.updateAndShow(cdata, RECT{200, 200, 202, 224});
                    cand.forceRecreateTargetOnceForTest();
                    InvalidateRect(cand.hwnd(), nullptr, FALSE);
                    UpdateWindow(cand.hwnd());
                    Expect(cand.hasRenderTargetForTest(),
                           "Section 17f: CandidateWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    auto& notify = w1Svc->notifyWindowMutableForTest();
                    notify.ensureCreated(g_hInstance);
                    notify.showToast(L"KeyKeyWin", L"Device-loss recovery check", RECT{200, 200, 202, 224}, true, "Light");
                    notify.forceRecreateTargetOnceForTest();
                    InvalidateRect(notify.hwnd(), nullptr, FALSE);
                    UpdateWindow(notify.hwnd());
                    Expect(notify.hasRenderTargetForTest(),
                           "Section 17f: NotifyWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    auto& ib = w1Svc->inputBufferWindowMutableForTest();
                    ib.ensureCreated(g_hInstance);
                    InputBufferWindowData ibData;
                    ibData.composingText = L"go";
                    ibData.cursorIndex = 2;
                    ib.updateAndShow(ibData, RECT{200, 200, 202, 224});
                    ib.forceRecreateTargetOnceForTest();
                    InvalidateRect(ib.hwnd(), nullptr, FALSE);
                    UpdateWindow(ib.hwnd());
                    Expect(ib.hasRenderTargetForTest(),
                           "Section 17f: InputBufferWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    auto& sym = w1Svc->symbolWindowMutableForTest();
                    sym.show(cats, RECT{200, 200, 202, 224}, "Light", "zh_HK", 0);
                    sym.forceRecreateTargetOnceForTest();
                    InvalidateRect(sym.hwnd(), nullptr, FALSE);
                    UpdateWindow(sym.hwnd());
                    Expect(sym.hasRenderTargetForTest(),
                           "Section 17f: SymbolWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    auto& punc = w1Svc->punctuationKeyboardWindowMutableForTest();
                    punc.show(RECT{200, 200, 202, 224}, false, "Light", "zh_HK");
                    punc.forceRecreateTargetOnceForTest();
                    InvalidateRect(punc.hwnd(), nullptr, FALSE);
                    UpdateWindow(punc.hwnd());
                    Expect(punc.hasRenderTargetForTest(),
                           "Section 17f: PunctuationKeyboardWindow recovers from D2DERR_RECREATE_TARGET in single render retry");

                    // 17g. B-16: WM_DPICHANGED same-DPI stale rect guard & genuine DPI transition
                    auto verifyDpiGuard = [&](HWND hwnd, UINT curDpi, const char* label, auto getDpiFn) {
                        RECT before = {};
                        GetWindowRect(hwnd, &before);
                        RECT bogus = {10, 10, 42, 42};
                        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(curDpi, curDpi), reinterpret_cast<LPARAM>(&bogus));
                        RECT afterSame = {};
                        GetWindowRect(hwnd, &afterSame);
                        Expect((afterSame.right - afterSame.left) == (before.right - before.left) &&
                               (afterSame.bottom - afterSame.top) == (before.bottom - before.top),
                               std::string("Section 17g: ") + label + " ignores same-DPI WM_DPICHANGED stale suggested rect (B-16)");

                        UINT targetDpi = (curDpi == 96) ? 144 : 96;
                        RECT suggested = {100, 100, 460, 320};
                        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(targetDpi, targetDpi), reinterpret_cast<LPARAM>(&suggested));
                        Expect(getDpiFn() == targetDpi,
                               std::string("Section 17g: ") + label + " transitions layoutDpi on genuine WM_DPICHANGED");
                    };
                    verifyDpiGuard(cand.hwnd(), cand.layoutDpiForTest(), "CandidateWindow", [&]() { return cand.layoutDpiForTest(); });
                    verifyDpiGuard(notify.hwnd(), notify.layoutDpiForTest(), "NotifyWindow", [&]() { return notify.layoutDpiForTest(); });
                    verifyDpiGuard(fb.hwnd(), fb.layoutDpiForTest(), "FloatingBarWindow", [&]() { return fb.layoutDpiForTest(); });
                    verifyDpiGuard(sym.hwnd(), sym.layoutDpiForTest(), "SymbolWindow", [&]() { return sym.layoutDpiForTest(); });
                    verifyDpiGuard(ib.hwnd(), ib.layoutDpiForTest(), "InputBufferWindow", [&]() { return ib.layoutDpiForTest(); });
                    verifyDpiGuard(punc.hwnd(), punc.layoutDpiForTest(), "PunctuationKeyboardWindow", [&]() { return punc.layoutDpiForTest(); });

                    fb.setForegroundOverrideForTest(-1);
                }

                w1Svc->Deactivate();
                w1Svc->Release();
                KeyKeyEngineRuntime::EvictSharedInstance();
            }

            // Section 18: Wave 3 B-14, B-19, B-21 regression checks
            {
                // 18a. B-14: Cross-process kMsgHideSiblingBar guard & popup drag clamping
                FloatingBarWindow fbW3;
                Expect(fbW3.ensureCreated(GetModuleHandleW(nullptr)), "Section 18a: FloatingBarWindow created");
                fbW3.setForegroundOverrideForTest(1);
                FloatingBarState stW3;
                stW3.imDisplayName = L"\u667A\u6167\u7CB5\u8A9E";
                stW3.badgeGlyph = L"\u7CB5";
                fbW3.show(stW3, 120, 120);
                Expect(fbW3.isVisible(), "Section 18a: FloatingBarWindow visible");
                SendMessageW(fbW3.hwnd(), FloatingBarWindow::kMsgHideSiblingBar,
                             static_cast<WPARAM>(GetCurrentProcessId() ^ 0x1234u), 0);
                Expect(fbW3.isVisible(),
                       "Section 18a: Stale cross-process kMsgHideSiblingBar ignored while process is foreground (B-14)");
                fbW3.setForegroundOverrideForTest(0);
                SendMessageW(fbW3.hwnd(), FloatingBarWindow::kMsgHideSiblingBar,
                             static_cast<WPARAM>(GetCurrentProcessId() ^ 0x1234u), 0);
                Expect(!fbW3.isVisible(),
                       "Section 18a: Cross-process kMsgHideSiblingBar hides bar once process is not foreground (B-14)");
                fbW3.destroy();

                CandidateWindow candW3;
                Expect(candW3.ensureCreated(GetModuleHandleW(nullptr)), "Section 18a: CandidateWindow created for drag clamp");
                CandidateWindowData cdW3;
                cdW3.candidates = {L"\u9999", L"\u6E2F"};
                cdW3.selectionKeys = {L'1', L'2'};
                cdW3.pageCount = 1;
                RECT anchorW3 = {120, 120, 122, 142};
                candW3.updateAndShow(cdW3, anchorW3);
                SendMessageW(candW3.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 4));
                SendMessageW(candW3.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(-20000, -20000));
                SendMessageW(candW3.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(-20000, -20000));
                RECT candAfterDrag = {};
                GetWindowRect(candW3.hwnd(), &candAfterDrag);
                HMONITOR monW3 = MonitorFromPoint(POINT{candAfterDrag.left, candAfterDrag.top}, MONITOR_DEFAULTTONEAREST);
                MONITORINFO miW3 = {};
                miW3.cbSize = sizeof(miW3);
                GetMonitorInfoW(monW3, &miW3);
                Expect(candAfterDrag.left >= miW3.rcWork.left && candAfterDrag.top >= miW3.rcWork.top,
                       "Section 18a: CandidateWindow mouse drag stays clamped inside monitor work area (B-14)");
                candW3.destroy();

                // 18b. B-19: KeyKeyCandidateUIElement empty clamp, GetPageIndex E_INVALIDARG, and ITfCandidateListUIElementBehavior
                auto* uiEl = new KeyKeyCandidateUIElement();
                uiEl->updateCandidates({}, 2, 10, 5);
                UINT uiCnt = 99, uiSel = 99, uiPage = 99;
                Expect(SUCCEEDED(uiEl->GetCount(&uiCnt)) && uiCnt == 0 &&
                           SUCCEEDED(uiEl->GetSelection(&uiSel)) && uiSel == 0 &&
                           SUCCEEDED(uiEl->GetCurrentPage(&uiPage)) && uiPage == 0,
                       "Section 18b: Empty candidate list resets selection and currentPage to 0 (B-19)");

                uiEl->updateCandidates({L"\u4E00", L"\u4E8C", L"\u4E09", L"\u56DB", L"\u4E94"}, 0, 2, 1);
                UINT pageCnt = 0;
                Expect(uiEl->GetPageIndex(nullptr, 0, &pageCnt) == S_OK && pageCnt == 3,
                       "Section 18b: GetPageIndex(nullptr) reports page count 3 with S_OK (B-19)");
                UINT smallPages[2] = {};
                Expect(uiEl->GetPageIndex(smallPages, 2, &pageCnt) == E_INVALIDARG && pageCnt == 3,
                       "Section 18b: GetPageIndex undersized buffer returns E_INVALIDARG (B-19)");
                UINT fullPages[3] = {};
                Expect(uiEl->GetPageIndex(fullPages, 3, &pageCnt) == S_OK &&
                           fullPages[0] == 0 && fullPages[1] == 2 && fullPages[2] == 4,
                       "Section 18b: GetPageIndex populates exact page start indices {0, 2, 4}");

                ITfCandidateListUIElementBehavior* beh = nullptr;
                Expect(SUCCEEDED(uiEl->QueryInterface(IID_ITfCandidateListUIElementBehavior, reinterpret_cast<void**>(&beh))) &&
                           beh != nullptr,
                       "Section 18b: QueryInterface exposes ITfCandidateListUIElementBehavior (B-19)");
                if (beh) {
                    UINT selectedOut = 999;
                    int finalizedCount = 0;
                    int abortedCount = 0;
                    uiEl->setBehaviorCallbacks(
                        [&](UINT idx) { selectedOut = idx; },
                        [&]() { ++finalizedCount; },
                        [&]() { ++abortedCount; });
                    Expect(beh->SetSelection(99) == E_INVALIDARG,
                           "Section 18b: ITfCandidateListUIElementBehavior::SetSelection rejects out-of-range index");
                    Expect(beh->SetSelection(3) == S_OK && selectedOut == 3 &&
                               SUCCEEDED(uiEl->GetSelection(&uiSel)) && uiSel == 3 &&
                               SUCCEEDED(uiEl->GetCurrentPage(&uiPage)) && uiPage == 1,
                           "Section 18b: ITfCandidateListUIElementBehavior::SetSelection updates selection/page & invokes callback");
                    Expect(beh->Finalize() == S_OK && finalizedCount == 1 &&
                               beh->Abort() == S_OK && abortedCount == 1,
                           "Section 18b: ITfCandidateListUIElementBehavior::Finalize & Abort invoke callbacks");
                    beh->Release();
                }
                uiEl->Release();

                // End-to-end KeyKeyTextService + KeyKeyEngineSession UILess behavior test (B-19):
                // Verifies Show(TRUE) keeps IsShown() == FALSE under TF_TMF_UIELEMENTENABLEDONLY,
                // SetSelection(1) highlights without committing, and Finalize() commits ONLY syllable 1 once
                // on multi-syllable SmartCantonese ("heunggong") instead of double-committing both syllables.
                {
                    MockThreadMgr uiLessTm;
                    MockEditableTfContext uiLessCtx;
                    MockSingleContextDocMgr uiLessDoc(&uiLessCtx);
                    uiLessTm.focusedDocMgr = &uiLessDoc;

                    auto* uiLessSvc = new KeyKeyTextService();
                    Expect(SUCCEEDED(uiLessSvc->ActivateEx(&uiLessTm, 1, TF_TMF_UIELEMENTENABLEDONLY)),
                           "Section 18b-e2e: ActivateEx succeeds in TF_TMF_UIELEMENTENABLEDONLY mode");
                    uiLessSvc->selectInputMethodFromLangBar("SmartCantonese");

                    KeyKeyStepResult lastStep;
                    const char* sikfaan = "sikfaan";
                    for (const char* p = sikfaan; *p; ++p) {
                        lastStep = uiLessSvc->engineSessionForTest()->handleOVKey(static_cast<unsigned int>(*p), 0);
                        uiLessSvc->applyStepResultForTest(&uiLessCtx, lastStep);
                    }
                    Expect(uiLessTm.activeUIElement != nullptr && lastStep.candidateVisible &&
                               lastStep.allCandidates.size() >= 2,
                           "Section 18b-e2e: Multi-syllable SmartCantonese opens active UIElement with >= 2 candidates");
                    // Pick unambiguous 1-syllable @C:sik candidate "識" (U+8B58) at global index >= 1
                    // (skipping 2-syllable compound phrases like "食飯" that span both syllables).
                    UINT pickIdx = 1;
                    bool foundTarget = false;
                    for (size_t ci = 1; ci < lastStep.allCandidates.size(); ++ci) {
                        if (lastStep.allCandidates[ci] == L"\u8B58") {
                            pickIdx = static_cast<UINT>(ci);
                            foundTarget = true;
                            break;
                        }
                    }
                    if (!foundTarget) {
                        for (size_t ci = 1; ci < lastStep.allCandidates.size(); ++ci) {
                            if (lastStep.allCandidates[ci].size() == 1) {
                                pickIdx = static_cast<UINT>(ci);
                                break;
                            }
                        }
                    }
                    std::wstring expectedFirstCand = lastStep.allCandidates[pickIdx];

                    BOOL shownUnderUiLess = TRUE;
                    Expect(SUCCEEDED(uiLessTm.activeUIElement->IsShown(&shownUnderUiLess)) && shownUnderUiLess == FALSE &&
                               !uiLessSvc->candidateWindowForTest().isVisible(),
                           "Section 18b-e2e: Initial IsShown() is FALSE and native popup stays hidden under UIElementOnly");
                    Expect(SUCCEEDED(uiLessTm.activeUIElement->Show(TRUE)) &&
                               SUCCEEDED(uiLessTm.activeUIElement->IsShown(&shownUnderUiLess)) &&
                               shownUnderUiLess == FALSE &&
                               !uiLessSvc->candidateWindowForTest().isVisible(),
                           "Section 18b-e2e: Show(TRUE) under UIElementOnly keeps IsShown() == FALSE and native popup hidden");

                    ITfCandidateListUIElementBehavior* liveBeh = nullptr;
                    Expect(SUCCEEDED(uiLessTm.activeUIElement->QueryInterface(
                               IID_ITfCandidateListUIElementBehavior, reinterpret_cast<void**>(&liveBeh))) &&
                               liveBeh != nullptr,
                           "Section 18b-e2e: Active UIElement exposes ITfCandidateListUIElementBehavior");
                    if (liveBeh) {
                        const int updatesBefore = uiLessTm.updateUIElementCount;
                        const size_t commitsBefore = uiLessCtx.backend.committedHistory.size();
                        Expect(liveBeh->SetSelection(pickIdx) == S_OK,
                               "Section 18b-e2e: SetSelection(pickIdx) returns S_OK");
                        UINT liveSel = 9999;
                        Expect(SUCCEEDED(uiLessSvc->candidateUIElementForTest()->GetSelection(&liveSel)) &&
                                   liveSel == pickIdx &&
                                   uiLessTm.updateUIElementCount > updatesBefore &&
                                   uiLessCtx.backend.committedHistory.size() == commitsBefore &&
                                   uiLessSvc->engineSessionForTest()->isCandidateVisible(),
                               "Section 18b-e2e: SetSelection(pickIdx) highlights target index & updates UIElement WITHOUT committing");

                        // Single Finalize() pins syllable 1 once and advances to syllable 2 (no double-commit).
                        Expect(liveBeh->Finalize() == S_OK, "Section 18b-e2e: First Finalize() returns S_OK");
                        KeyKeyStepResult afterFin1 = uiLessSvc->engineSessionForTest()->snapshotState();
                        const bool fin1Ok = (uiLessCtx.backend.committedHistory.size() == commitsBefore &&
                                             afterFin1.candidateVisible &&
                                             afterFin1.composingText.rfind(expectedFirstCand, 0) == 0);
                        if (!fin1Ok) {
                            std::cerr << "[DIAG 18b-e2e fin1] pickIdx=" << pickIdx
                                      << " foundTarget=" << foundTarget
                                      << " commitsDelta=" << (uiLessCtx.backend.committedHistory.size() - commitsBefore)
                                      << " candVis=" << afterFin1.candidateVisible
                                      << " compLen=" << afterFin1.composingText.size()
                                      << " comp0=0x" << std::hex << (afterFin1.composingText.empty() ? 0 : static_cast<unsigned>(afterFin1.composingText[0]))
                                      << " exp0=0x" << (expectedFirstCand.empty() ? 0 : static_cast<unsigned>(expectedFirstCand[0]))
                                      << std::dec << "\n";
                        }
                        Expect(fin1Ok,
                               "Section 18b-e2e: First Finalize() pins selected syllable 1 once and keeps syllable 2 candidates active");

                        // Second Finalize() commits the complete 2-syllable Cantonese phrase cleanly.
                        Expect(liveBeh->Finalize() == S_OK, "Section 18b-e2e: Second Finalize() returns S_OK");
                        const bool fin2Ok = (uiLessCtx.backend.committedHistory.size() == commitsBefore + 1 &&
                                             uiLessCtx.backend.committedHistory.back().rfind(expectedFirstCand, 0) == 0 &&
                                             !uiLessSvc->engineSessionForTest()->isCandidateVisible() &&
                                             uiLessTm.activeUIElement == nullptr &&
                                             uiLessTm.endUIElementCount >= 1);
                        if (!fin2Ok) {
                            std::cerr << "[DIAG 18b-e2e fin2] commitsDelta=" << (uiLessCtx.backend.committedHistory.size() - commitsBefore)
                                      << " candVis=" << uiLessSvc->engineSessionForTest()->isCandidateVisible()
                                      << " activeUI=" << (uiLessTm.activeUIElement != nullptr)
                                      << " endUI=" << uiLessTm.endUIElementCount << "\n";
                        }
                        Expect(fin2Ok,
                               "Section 18b-e2e: Second Finalize() commits full 2-syllable phrase and ends UIElement");
                        liveBeh->Release();
                    }

                    uiLessTm.focusedDocMgr = nullptr;
                    uiLessSvc->Deactivate();
                    uiLessSvc->Release();
                }

                // 18c. B-21: InputBufferWindow caps excessively long preedit to active monitor work area width
                InputBufferWindow ibW3;
                Expect(ibW3.ensureCreated(GetModuleHandleW(nullptr)), "Section 18c: InputBufferWindow created");
                InputBufferWindowData ibdW3;
                ibdW3.composingText.assign(300, L'\u9999');
                ibdW3.cursorIndex = 300;
                ibdW3.readingRangeUtf16 = {0, 300};
                ibdW3.solidHighlightRanges.push_back({0, 150});
                ibdW3.themeMode = "Classic";
                ibdW3.fontSizePt = 20;
                RECT ibAnchor = {80, 80, 82, 104};
                ibW3.updateAndShow(ibdW3, ibAnchor);
                RECT ibWr = {};
                GetWindowRect(ibW3.hwnd(), &ibWr);
                HMONITOR ibMon = MonitorFromPoint(POINT{80, 80}, MONITOR_DEFAULTTONEAREST);
                MONITORINFO ibMi = {};
                ibMi.cbSize = sizeof(ibMi);
                GetMonitorInfoW(ibMon, &ibMi);
                Expect((ibWr.right - ibWr.left) <= (ibMi.rcWork.right - ibMi.rcWork.left) &&
                           ibW3.cursorAnchorRect().left <= ibWr.right,
                       "Section 18c: InputBufferWindow caps 300-char preedit width within monitor work area & keeps cursor in-bounds (B-21)");
                ibW3.destroy();

                // 18d. v1.0.4 Universal 0x0404 Registration Constants + Immersive/UWP/Shell Popup Visibility,
                //      WS_CHILD GA_ROOT Owner Stability, Callback-Preserving Rebind, WM_POINTERACTIVATE,
                //      IME WinEvents, and ITfThreadFocusSink Light-Dismiss.
                {
                    Expect(kKeyKeyLangId == 0x0404 &&
                               (sizeof(kKeyKeyRegisteredLangIds) / sizeof(kKeyKeyRegisteredLangIds[0])) == 1 &&
                               kKeyKeyRegisteredLangIds[0] == 0x0404 &&
                               (sizeof(kKeyKeyRetiredLangIds) / sizeof(kKeyKeyRetiredLangIds[0])) == 1 &&
                               kKeyKeyRetiredLangIds[0] == 0x0C04,
                           "Section 18d: Registrar constants unify active LANGID on 0x0404 and retire 0x0C04");

                    HWND hostFrameA = CreateWindowExW(
                        0, L"STATIC", L"HostFrameA", WS_POPUP, 40, 40, 320, 240,
                        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                    HWND childEditA = CreateWindowExW(
                        0, L"STATIC", L"ChildEditA", WS_CHILD, 10, 10, 200, 30,
                        hostFrameA, nullptr, GetModuleHandleW(nullptr), nullptr);
                    HWND hostFrameB = CreateWindowExW(
                        0, L"STATIC", L"HostFrameB", WS_POPUP, 100, 100, 320, 240,
                        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                    Expect(hostFrameA != nullptr && childEditA != nullptr && hostFrameB != nullptr,
                           "Section 18d: Created mock host frames and WS_CHILD edit control");

                    // 18d-1: Immersive host (TF_TMF_IMMERSIVEMODE via ITfThreadMgrEx::GetActiveFlags +
                    //        TF_TMF_UIELEMENTENABLEDONLY in ActivateEx + BeginUIElement pbShow == TRUE).
                    static int s_imeShowEvents = 0;
                    static int s_imeHideEvents = 0;
                    static HWND s_expectedEventHwnd = nullptr;
                    s_imeShowEvents = 0;
                    s_imeHideEvents = 0;
                    s_expectedEventHwnd = nullptr;
                    HWINEVENTHOOK hImeHook = SetWinEventHook(
                        EVENT_OBJECT_IME_SHOW,
                        EVENT_OBJECT_IME_CHANGE,
                        nullptr,
                        [](HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG, LONG, DWORD, DWORD) {
                            if (s_expectedEventHwnd && hwnd == s_expectedEventHwnd) {
                                if (ev == EVENT_OBJECT_IME_SHOW) ++s_imeShowEvents;
                                if (ev == EVENT_OBJECT_IME_HIDE) ++s_imeHideEvents;
                            }
                        },
                        GetCurrentProcessId(),
                        GetCurrentThreadId(),
                        WINEVENT_OUTOFCONTEXT);

                    MockThreadMgr immTm;
                    immTm.activeFlags = 0x40000000 /* TF_TMF_IMMERSIVEMODE */;
                    immTm.initialBeginShow = TRUE;
                    MockEditableTfContext immCtx;
                    immCtx.backend.provideActiveView = true;
                    immCtx.backend.viewHwnd = childEditA;
                    immCtx.backend.layoutRect = RECT{120, 120, 122, 144};
                    MockSingleContextDocMgr immDoc(&immCtx);
                    immTm.focusedDocMgr = &immDoc;

                    auto* immSvc = new KeyKeyTextService();
                    Expect(SUCCEEDED(immSvc->ActivateEx(&immTm, 1, TF_TMF_UIELEMENTENABLEDONLY)),
                           "Section 18d: ActivateEx succeeds in Immersive + UIElementOnly mode");
                    Expect((immSvc->activateFlagsForTest() & 0x40000000) != 0 &&
                               immSvc->hasThreadFocusSinkForTest() &&
                               immTm.threadFocusSinkCount == 1 &&
                               immTm.threadFocusSink != nullptr,
                           "Section 18d: Merged TF_TMF_IMMERSIVEMODE via GetActiveFlags and advised ITfThreadFocusSink");
                    immSvc->selectInputMethodFromLangBar("SmartCantonese");
                    immSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(1);

                    // Type "n" then "e" then "i": CandidateWindow must appear, be owned by hostFrameA (GA_ROOT),
                    // and keep the EXACT same HWND across repeated keystrokes (zero owner-mismatch churn).
                    if (auto* immSession = immSvc->engineSessionForTest()) {
                        KeyKeyStepResult stepN = immSession->handleOVKey('n', 0);
                        immSvc->applyStepResultForTest(&immCtx, stepN);
                        HWND candHwnd1 = immSvc->candidateWindowForTest().hwnd();
                        s_expectedEventHwnd = candHwnd1;
                        Expect(candHwnd1 != nullptr &&
                                   immSvc->candidateWindowForTest().isVisible() &&
                                   GetWindow(candHwnd1, GW_OWNER) == hostFrameA,
                               "Section 18d: Immersive host with pbShow==TRUE displays CandidateWindow owned by GA_ROOT hostFrameA");

                        KeyKeyStepResult stepE = immSession->handleOVKey('e', 0);
                        immSvc->applyStepResultForTest(&immCtx, stepE);
                        KeyKeyStepResult stepI = immSession->handleOVKey('i', 0);
                        immSvc->applyStepResultForTest(&immCtx, stepI);
                        Expect(candHwnd1 != nullptr &&
                                   immSvc->candidateWindowForTest().hwnd() == candHwnd1 &&
                                   immSvc->candidateWindowForTest().isVisible() &&
                                   GetWindow(candHwnd1, GW_OWNER) == hostFrameA,
                               "Section 18d: WS_CHILD view normalizes to GA_ROOT so repeated keystrokes reuse same CandidateWindow HWND");

                        // Verify WM_POINTERACTIVATE == PA_NOACTIVATE across all 6 popup classes
                        Expect(candHwnd1 != nullptr && SendMessageW(candHwnd1, WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE,
                               "Section 18d: CandidateWindow returns PA_NOACTIVATE on WM_POINTERACTIVATE");
                        HWND fbHwnd = immSvc->floatingBarWindowForTest().hwnd();
                        Expect(fbHwnd != nullptr &&
                                   GetWindow(fbHwnd, GW_OWNER) == hostFrameA &&
                                   SendMessageW(fbHwnd, WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE,
                               "Section 18d: FloatingBarWindow owned by hostFrameA and returns PA_NOACTIVATE");
                        InputBufferWindow ibPtrTest;
                        NotifyWindow ntPtrTest;
                        PunctuationKeyboardWindow pkPtrTest;
                        SymbolWindow symPtrTest;
                        Expect(ibPtrTest.ensureCreated(GetModuleHandleW(nullptr), childEditA) &&
                                   GetWindow(ibPtrTest.hwnd(), GW_OWNER) == hostFrameA &&
                                   SendMessageW(ibPtrTest.hwnd(), WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE &&
                                   ntPtrTest.ensureCreated(GetModuleHandleW(nullptr), childEditA) &&
                                   GetWindow(ntPtrTest.hwnd(), GW_OWNER) == hostFrameA &&
                                   SendMessageW(ntPtrTest.hwnd(), WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE &&
                                   pkPtrTest.ensureCreated(GetModuleHandleW(nullptr), childEditA) &&
                                   GetWindow(pkPtrTest.hwnd(), GW_OWNER) == hostFrameA &&
                                   SendMessageW(pkPtrTest.hwnd(), WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE &&
                                   symPtrTest.ensureCreated(GetModuleHandleW(nullptr), childEditA) &&
                                   GetWindow(symPtrTest.hwnd(), GW_OWNER) == hostFrameA &&
                                   SendMessageW(symPtrTest.hwnd(), WM_POINTERACTIVATE, 0, 0) == PA_NOACTIVATE,
                               "Section 18d: InputBuffer, Notify, PunctuationKeyboard, and Symbol popups inherit GA_ROOT owner & PA_NOACTIVATE");
                        ibPtrTest.destroy();
                        ntPtrTest.destroy();
                        pkPtrTest.destroy();
                        symPtrTest.destroy();

                        // Rebind to hostFrameB and verify CandidateWindow recreates HWND owned by hostFrameB
                        // while PRESERVING click callbacks (clicking candidate 0 still commits!).
                        immCtx.backend.viewHwnd = hostFrameB;
                        KeyKeyStepResult stepSnap = immSession->snapshotState();
                        immSvc->applyStepResultForTest(&immCtx, stepSnap);
                        HWND candHwnd2 = immSvc->candidateWindowForTest().hwnd();
                        s_expectedEventHwnd = candHwnd2;
                        Expect(candHwnd2 != nullptr &&
                                   candHwnd2 != candHwnd1 &&
                                   immSvc->candidateWindowForTest().isVisible() &&
                                   GetWindow(candHwnd2, GW_OWNER) == hostFrameB &&
                                   !immSvc->candidateWindowForTest().itemRects().empty(),
                               "Section 18d: Owner change cleanly rebinds CandidateWindow to hostFrameB");

                        // Drain queued initial-show WinEvents before measuring fresh HIDE followed by fresh SHOW.
                        auto pumpWinEvents = []() {
                            MSG evMsg = {};
                            while (PeekMessageW(&evMsg, nullptr, 0, 0, PM_REMOVE)) {
                                TranslateMessage(&evMsg);
                                DispatchMessageW(&evMsg);
                            }
                        };
                        pumpWinEvents();
                        s_imeHideEvents = 0;
                        s_imeShowEvents = 0;
                        immSvc->candidateWindowMutableForTest().hide();
                        pumpWinEvents();
                        const int hidesAfterHide = s_imeHideEvents;
                        const int showsBeforeReShow = s_imeShowEvents;
                        immSvc->candidateWindowMutableForTest().updateAndShow(immSvc->lastCandidateWindowDataForTest(), immCtx.backend.layoutRect);
                        pumpWinEvents();
                        Expect(hidesAfterHide >= 1 && showsBeforeReShow == 0 && s_imeShowEvents >= 1,
                               "Section 18d: CandidateWindow emits fresh EVENT_OBJECT_IME_HIDE then fresh EVENT_OBJECT_IME_SHOW WinEvents");

                        // Click candidate item 0 on rebound candHwnd2 to prove m_onClick callback survived HWND recreation
                        if (candHwnd2 != nullptr && !immSvc->candidateWindowForTest().itemRects().empty()) {
                            const size_t commitsBeforeClick = immCtx.backend.committedHistory.size();
                            RECT item0 = immSvc->candidateWindowForTest().itemRects()[0];
                            LPARAM clickLp = MAKELPARAM((item0.left + item0.right) / 2, (item0.top + item0.bottom) / 2);
                            SendMessageW(candHwnd2, WM_LBUTTONDOWN, MK_LBUTTON, clickLp);
                            SendMessageW(candHwnd2, WM_LBUTTONUP, 0, clickLp);
                            Expect(immCtx.backend.committedHistory.size() > commitsBeforeClick,
                                   "Section 18d: CandidateWindow click callback survived owner-rebind HWND recreation");
                        } else {
                            Expect(false, "Section 18d: Missing candHwnd2 or itemRects before candidate click test");
                        }

                        // ITfThreadFocusSink::OnKillThreadFocus hides popups; OnSetThreadFocus restores FloatingBar and active candidates
                        KeyKeyStepResult stepReopen = immSession->handleOVKey('n', 0);
                        immSvc->applyStepResultForTest(&immCtx, stepReopen);
                        immSvc->floatingBarWindowMutableForTest().show(
                            immSvc->floatingBarWindowForTest().state(), -1, -1);
                        Expect(immSvc->candidateWindowForTest().isVisible() &&
                                   immSvc->floatingBarWindowForTest().isVisible(),
                               "Section 18d: CandidateWindow and FloatingBar visible prior to OnKillThreadFocus");
                        if (immTm.threadFocusSink != nullptr) {
                            Expect(SUCCEEDED(immTm.threadFocusSink->OnKillThreadFocus()) &&
                                       !immSvc->candidateWindowForTest().isVisible() &&
                                       !immSvc->floatingBarWindowForTest().isVisible() &&
                                       immTm.activeUIElement == nullptr,
                                   "Section 18d: ITfThreadFocusSink::OnKillThreadFocus hides all popups and ends UIElement");
                            Expect(SUCCEEDED(immTm.threadFocusSink->OnSetThreadFocus()) &&
                                       immSvc->floatingBarWindowForTest().isVisible() &&
                                       immSvc->candidateWindowForTest().isVisible() &&
                                       immTm.activeUIElement != nullptr,
                                   "Section 18d: ITfThreadFocusSink::OnSetThreadFocus restores FloatingBar and active CandidateWindow cleanly");
                        } else {
                            Expect(false, "Section 18d: Missing ITfThreadFocusSink before focus transition test");
                        }

                        // Owner-close D2D lifetime regression: when an owner window closes in a multi-window process,
                        // Win32 destroys owned popups via WM_NCDESTROY; all popups MUST discard m_renderTarget and
                        // recreate fresh D2D render targets cleanly when subsequently bound to a surviving window.
                        {
                            HWND hostFrameClose = CreateWindowExW(
                                0, L"STATIC", L"HostFrameClose", WS_POPUP, 140, 140, 300, 200,
                                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                            Expect(hostFrameClose != nullptr, "Section 18d: Created disposable owner window hostFrameClose");
                            if (hostFrameClose != nullptr) {
                                immCtx.backend.viewHwnd = hostFrameClose;
                                KeyKeyStepResult stepClose = immSession->snapshotState();
                                immSvc->applyStepResultForTest(&immCtx, stepClose);
                                immSvc->floatingBarWindowMutableForTest().ensureCreated(GetModuleHandleW(nullptr), hostFrameClose);
                                immSvc->floatingBarWindowMutableForTest().show(immSvc->floatingBarWindowForTest().state(), -1, -1);
                                immSvc->floatingBarWindowMutableForTest().forcePaintForTest();
                                if (immSvc->candidateWindowForTest().hwnd()) {
                                    UpdateWindow(immSvc->candidateWindowForTest().hwnd());
                                }
                                Expect(immSvc->candidateWindowForTest().hwnd() != nullptr &&
                                           GetWindow(immSvc->candidateWindowForTest().hwnd(), GW_OWNER) == hostFrameClose &&
                                           immSvc->candidateWindowForTest().hasRenderTargetForTest() &&
                                           immSvc->floatingBarWindowForTest().hwnd() != nullptr &&
                                           GetWindow(immSvc->floatingBarWindowForTest().hwnd(), GW_OWNER) == hostFrameClose &&
                                           immSvc->floatingBarWindowForTest().hasRenderTargetForTest(),
                                       "Section 18d: CandidateWindow and FloatingBar hold live D2D render targets owned by hostFrameClose");

                                DestroyWindow(hostFrameClose);
                                Expect(immSvc->candidateWindowForTest().hwnd() == nullptr &&
                                           !immSvc->candidateWindowForTest().hasRenderTargetForTest() &&
                                           immSvc->floatingBarWindowForTest().hwnd() == nullptr &&
                                           !immSvc->floatingBarWindowForTest().hasRenderTargetForTest(),
                                       "Section 18d: Destroying owner window discards D2D render targets in WM_NCDESTROY");

                                immCtx.backend.viewHwnd = hostFrameB;
                                if (immTm.threadFocusSink != nullptr) {
                                    (void)immTm.threadFocusSink->OnSetThreadFocus();
                                } else {
                                    KeyKeyStepResult stepRecover = immSession->snapshotState();
                                    immSvc->applyStepResultForTest(&immCtx, stepRecover);
                                }
                                immSvc->floatingBarWindowMutableForTest().forcePaintForTest();
                                if (immSvc->candidateWindowForTest().hwnd()) {
                                    UpdateWindow(immSvc->candidateWindowForTest().hwnd());
                                }
                                Expect(immSvc->candidateWindowForTest().hwnd() != nullptr &&
                                           GetWindow(immSvc->candidateWindowForTest().hwnd(), GW_OWNER) == hostFrameB &&
                                           immSvc->candidateWindowForTest().hasRenderTargetForTest() &&
                                           immSvc->floatingBarWindowForTest().hwnd() != nullptr &&
                                           GetWindow(immSvc->floatingBarWindowForTest().hwnd(), GW_OWNER) == hostFrameB &&
                                           immSvc->floatingBarWindowForTest().hasRenderTargetForTest(),
                                       "Section 18d: TextService recreates fresh D2D render targets cleanly on hostFrameB after owner destruction");
                            }
                        }
                    } else {
                        Expect(false, "Section 18d: Missing engine session after ActivateEx");
                    }

                    if (hImeHook) {
                        UnhookWinEvent(hImeHook);
                    }
                    immTm.focusedDocMgr = nullptr;
                    immSvc->Deactivate();
                    Expect(immTm.threadFocusSinkCount == 0 && immTm.threadFocusSink == nullptr,
                           "Section 18d: Deactivate cleanly unadvises ITfThreadFocusSink");
                    immSvc->Release();

                    // 18d-2: Immersive host with BeginUIElement pbShow == FALSE still suppresses KeyKey's own popup
                    MockThreadMgr immNoShowTm;
                    immNoShowTm.activeFlags = 0x40000000 /* TF_TMF_IMMERSIVEMODE */;
                    immNoShowTm.initialBeginShow = FALSE;
                    MockEditableTfContext immNoShowCtx;
                    immNoShowCtx.backend.provideActiveView = true;
                    immNoShowCtx.backend.viewHwnd = hostFrameA;
                    immNoShowCtx.backend.layoutRect = RECT{120, 120, 122, 144};
                    MockSingleContextDocMgr immNoShowDoc(&immNoShowCtx);
                    immNoShowTm.focusedDocMgr = &immNoShowDoc;

                    auto* immNoShowSvc = new KeyKeyTextService();
                    Expect(SUCCEEDED(immNoShowSvc->ActivateEx(&immNoShowTm, 1, TF_TMF_UIELEMENTENABLEDONLY)),
                           "Section 18d-2: ActivateEx succeeds in Immersive host with pbShow==FALSE");
                    immNoShowSvc->selectInputMethodFromLangBar("SmartCantonese");
                    if (auto* nsSession = immNoShowSvc->engineSessionForTest()) {
                        KeyKeyStepResult stepNs = nsSession->handleOVKey('n', 0);
                        immNoShowSvc->applyStepResultForTest(&immNoShowCtx, stepNs);
                        BOOL nsShown = TRUE;
                        Expect(immNoShowTm.activeUIElement != nullptr &&
                                   SUCCEEDED(immNoShowTm.activeUIElement->IsShown(&nsShown)) &&
                                   nsShown == FALSE &&
                                   !immNoShowSvc->candidateWindowForTest().isVisible(),
                               "Section 18d-2: Immersive host returning pbShow==FALSE suppresses own CandidateWindow while keeping UIElement active");
                    } else {
                        Expect(false, "Section 18d-2: Missing engine session after ActivateEx");
                    }
                    immNoShowTm.focusedDocMgr = nullptr;
                    immNoShowSvc->Deactivate();
                    immNoShowSvc->Release();

                    DestroyWindow(childEditA);
                    DestroyWindow(hostFrameA);
                    DestroyWindow(hostFrameB);
                }

                // 18e. Real Windows 11 TokenIsLPAC=1 Direct2D Opaque Rendering, KeyKeyUIHost.exe End-to-End IPC,
                //      and C++ DEFERRED.md Regressions (Press-Guard, Spoofed HideSiblingBar, ThreadFocusLoss).
                {
                    wchar_t selfPathBuf[MAX_PATH * 4] = {};
                    DWORD selfLen = GetModuleFileNameW(nullptr, selfPathBuf, ARRAYSIZE(selfPathBuf));
                    std::filesystem::path selfExePath(selfPathBuf, selfPathBuf + selfLen);
                    std::filesystem::path selfDir = selfExePath.parent_path();

                    // Prepare isolated %TEMP% directory with S-1-15-2-1 + S-1-15-2-2 RX ACLs so real TokenIsLPAC=1
                    // child processes can load and execute KeyKeyTsfTests.exe cleanly.
                    std::filesystem::path lpacTempDir = std::filesystem::temp_directory_path() /
                        ("kk_lpac_test_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
                    std::error_code lpacEc;
                    std::filesystem::remove_all(lpacTempDir, lpacEc);
                    std::filesystem::create_directories(lpacTempDir, lpacEc);
                    std::filesystem::path lpacExePath = lpacTempDir / selfExePath.filename();
                    bool lpacStaged = GrantLpacReadExecuteAcl(lpacTempDir.wstring()) &&
                                      std::filesystem::copy_file(selfExePath, lpacExePath,
                                                                 std::filesystem::copy_options::overwrite_existing, lpacEc) &&
                                      GrantLpacReadExecuteAcl(lpacExePath.wstring());
                    Expect(lpacStaged, "Section 18e: Staged LPAC-readable test binary with S-1-15-2-1 and S-1-15-2-2 RX ACLs");

                    // Create a solid blue RGB(0,103,192) background window at (160, 160) for live composited checks.
                    WNDCLASSEXW bgWc = {};
                    bgWc.cbSize = sizeof(bgWc);
                    bgWc.hInstance = GetModuleHandleW(nullptr);
                    bgWc.lpszClassName = L"KeyKeyWin.Test.SolidBlueBg";
                    HBRUSH hBlueBrush = CreateSolidBrush(RGB(0, 103, 192));
                    bgWc.hbrBackground = hBlueBrush;
                    bgWc.lpfnWndProc = DefWindowProcW;
                    RegisterClassExW(&bgWc);
                    HWND bgHwnd = CreateWindowExW(
                        WS_EX_TOOLWINDOW, bgWc.lpszClassName, L"BlueBg",
                        WS_POPUP | WS_VISIBLE,
                        140, 140, 420, 320, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                    if (bgHwnd) {
                        UpdateWindow(bgHwnd);
                    }

                    // 18e-1: Real TokenIsLPAC=1 child process (with Windows 11 LPAC UI baseline caps matching SearchHost)
                    // renders CandidateWindow opaquely via ID2D1DCRenderTarget + DIB + BitBlt
                    if (lpacStaged) {
                        LpacProcessGuard d2dGuard;
                        std::wstring profileA = L"KeyKeyWin.LpacD2DTest." + std::to_wstring(GetCurrentProcessId());
                        bool spawned = SpawnLpacChildProcess(lpacExePath.wstring(), L"--lpac-d2d-child 180 180", profileA, d2dGuard, true);
                        Expect(spawned, "Section 18e-1: Spawned real TokenIsLPAC=1 child process for Direct2D DC render verification");
                        if (spawned) {
                            DWORD waitRc = WaitForSingleObject(d2dGuard.pi.hProcess, 15000);
                            DWORD childCode = 999;
                            if (waitRc == WAIT_OBJECT_0) {
                                GetExitCodeProcess(d2dGuard.pi.hProcess, &childCode);
                            } else {
                                TerminateProcess(d2dGuard.pi.hProcess, 998);
                            }
                            Expect(waitRc == WAIT_OBJECT_0 && childCode == 0,
                                   "Section 18e-1: Real TokenIsLPAC=1 CandidateWindow created D2D DC render target and painted >90% opaque non-blank pixels (exit=" +
                                       std::to_string(childCode) + ")");
                        }
                    }

                    // 18e-2: Real TokenIsLPAC=1 client -> Medium-IL KeyKeyUIHost.exe end-to-end IPC, Band=1 uncloaked render, click callback, and <500ms eviction
                    std::filesystem::path uiHostExe = selfDir / L"KeyKeyUIHost.exe";
                    if (!std::filesystem::exists(uiHostExe)) {
                        std::filesystem::path altX64 = selfDir.parent_path() / L"build-x64" / L"KeyKeyUIHost.exe";
                        if (std::filesystem::exists(altX64)) {
                            uiHostExe = altX64;
                        }
                    }
                    Expect(std::filesystem::exists(uiHostExe), "Section 18e-2: Located compiled KeyKeyUIHost.exe binary");
                    if (lpacStaged && std::filesystem::exists(uiHostExe)) {
                        const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
                        const std::wstring testClass = L"KeyKeyWin.UIHost.Test_" + suffix;
                        const std::wstring testEvict = L"Local\\KeyKeyWin_TestEvict_" + suffix;

                        // Create unique manual-reset eviction event with AU+AC SDDL before spawning KeyKeyUIHost.exe
                        SECURITY_ATTRIBUTES evSa = {};
                        evSa.nLength = sizeof(evSa);
                        PSECURITY_DESCRIPTOR evSd = nullptr;
                        HANDLE hTestEvict = nullptr;
                        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                                L"D:(A;;GA;;;BA)(A;;GA;;;SY)(A;;0x00100002;;;AU)(A;;0x00100000;;;AC)",
                                SDDL_REVISION_1, &evSd, nullptr)) {
                            evSa.lpSecurityDescriptor = evSd;
                            hTestEvict = CreateEventW(&evSa, TRUE, FALSE, testEvict.c_str());
                            LocalFree(evSd);
                        } else {
                            hTestEvict = CreateEventW(nullptr, TRUE, FALSE, testEvict.c_str());
                        }
                        Expect(hTestEvict != nullptr, "Section 18e-2: Created isolated eviction event for KeyKeyUIHost test instance");

                        std::wstring hostCmd = L"\"" + uiHostExe.wstring() + L"\" --test-class " + testClass +
                                               L" --evict-event " + testEvict + L" --no-watchdog";
                        std::vector<wchar_t> hostCmdMut(hostCmd.begin(), hostCmd.end());
                        hostCmdMut.push_back(L'\0');
                        STARTUPINFOW hostSi = {};
                        hostSi.cb = sizeof(hostSi);
                        PROCESS_INFORMATION hostPi = {};
                        BOOL hostCreated = CreateProcessW(
                            uiHostExe.wstring().c_str(), hostCmdMut.data(),
                            nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                            nullptr, uiHostExe.parent_path().wstring().c_str(),
                            &hostSi, &hostPi);
                        Expect(hostCreated != FALSE, "Section 18e-2: Launched live Medium-IL KeyKeyUIHost.exe broker");

                        if (hostCreated) {
                            HWND hostIpcHwnd = nullptr;
                            const ULONGLONG ipcDeadline = GetTickCount64() + 5000ULL;
                            while (!hostIpcHwnd && GetTickCount64() < ipcDeadline) {
                                hostIpcHwnd = FindWindowExW(HWND_MESSAGE, nullptr, testClass.c_str(), nullptr);
                                if (!hostIpcHwnd) Sleep(15);
                            }
                            Expect(hostIpcHwnd != nullptr, "Section 18e-2: KeyKeyUIHost.exe created HWND_MESSAGE IPC listener");

                            LpacProcessGuard ipcGuard;
                            std::wstring profileB = L"KeyKeyWin.LpacUiHostTest." + std::to_wstring(GetCurrentProcessId());
                            std::wstring ipcArgs = L"--lpac-uihost-child " + testClass + L" 180 180";
                            bool ipcSpawned = hostIpcHwnd && SpawnLpacChildProcess(lpacExePath.wstring(), ipcArgs, profileB, ipcGuard, true);
                            Expect(ipcSpawned, "Section 18e-2: Spawned real TokenIsLPAC=1 IPC client child");

                            if (ipcSpawned) {
                                HWND hostCandHwnd = nullptr;
                                const ULONGLONG candDeadline = GetTickCount64() + 6000ULL;
                                while (!hostCandHwnd && GetTickCount64() < candDeadline) {
                                    hostCandHwnd = FindVisibleWindowByClassAndPid(L"KeyKeyWin.TSF.CandidateWindow", hostPi.dwProcessId);
                                    if (!hostCandHwnd) Sleep(20);
                                }
                                Expect(hostCandHwnd != nullptr,
                                       "Section 18e-2: Real LPAC WM_COPYDATA caused Medium-IL KeyKeyUIHost.exe to display CandidateWindow");

                                if (hostCandHwnd) {
                                    const DWORD hostBand = GetWindowBandSafe(hostCandHwnd);
                                    const DWORD hostCloak = GetWindowCloakedStateSafe(hostCandHwnd);
                                    double hostNonZero = 0.0;
                                    double hostNonBg = 0.0;
                                    int hostAttempts = 0;
                                    bool capOk = CaptureWindowOpaqueRatioSettled(hostCandHwnd, RGB(0, 103, 192), 0.90, 0.90, 2000,
                                                                                 hostNonZero, hostNonBg, hostAttempts);
                                    char hostDiag[128] = {};
                                    std::snprintf(hostDiag, sizeof(hostDiag),
                                                  " [band=%lu cloak=%lu nonZero=%.3f nonBg=%.3f attempts=%d]",
                                                  static_cast<unsigned long>(hostBand),
                                                  static_cast<unsigned long>(hostCloak),
                                                  hostNonZero, hostNonBg, hostAttempts);
                                    Expect((hostBand == 0 || hostBand == kZbidDesktop) &&
                                               hostCloak == 0 &&
                                               capOk && hostNonZero >= 0.90 && hostNonBg >= 0.90,
                                           std::string("Section 18e-2: KeyKeyUIHost CandidateWindow is Band=1 (ZBID_DESKTOP), uncloaked (DWMWA_CLOAKED=0), and renders >90% opaque non-blue pixels") +
                                               hostDiag);

                                    // Click center of row 1 ("李") on KeyKeyUIHost's CandidateWindow and verify callback reaches LPAC child
                                    RECT cRc = {};
                                    GetClientRect(hostCandHwnd, &cRc);
                                    LPARAM midRowLp = MAKELPARAM((cRc.right - cRc.left) / 2, (cRc.bottom - cRc.top) / 2);
                                    SendMessageW(hostCandHwnd, WM_LBUTTONDOWN, MK_LBUTTON, midRowLp);
                                    SendMessageW(hostCandHwnd, WM_LBUTTONUP, 0, midRowLp);
                                }

                                DWORD childWait = WaitForSingleObject(ipcGuard.pi.hProcess, 10000);
                                DWORD childRc = 999;
                                if (childWait == WAIT_OBJECT_0) {
                                    GetExitCodeProcess(ipcGuard.pi.hProcess, &childRc);
                                } else {
                                    TerminateProcess(ipcGuard.pi.hProcess, 998);
                                }
                                Expect(childWait == WAIT_OBJECT_0 && childRc == 0,
                                       "Section 18e-2: KeyKeyUIHost PostMessageW callback delivered clicked candidate index 1 back into real TokenIsLPAC=1 child (exit=" +
                                           std::to_string(childRc) + ")");
                            }

                            // Verify PunctClosed ([X] button) & HostHidPopups (client takeover) callbacks end-to-end
                            {
                                UiHostClient::SetHostWindowClassOverrideForTest(testClass.c_str());
                                int punctClosedCount = 0;
                                int hostHidCount = 0;
                                UiHostClient clientA;
                                UiHostClient clientB;
                                bool clientsReady =
                                    clientA.ensureCallbackWindow(GetModuleHandleW(nullptr),
                                                                 [&](UiHostCallbackType t, LPARAM) {
                                                                     if (t == UiHostCallbackType::PunctClosed) ++punctClosedCount;
                                                                     if (t == UiHostCallbackType::HostHidPopups) ++hostHidCount;
                                                                 }) &&
                                    clientB.ensureCallbackWindow(GetModuleHandleW(nullptr), nullptr);
                                Expect(clientsReady, "Section 18e-2: Created local UiHostClient pair for PunctClosed/HostHidPopups check");
                                if (clientsReady) {
                                    clientA.sendShowPunctKeyboard(RECT{180, 180, 182, 204}, false, "Light", "zh_HK");
                                    HWND hostPunctHwnd = nullptr;
                                    const ULONGLONG pDeadline = GetTickCount64() + 3000ULL;
                                    while (!hostPunctHwnd && GetTickCount64() < pDeadline) {
                                        hostPunctHwnd = FindVisibleWindowByClassAndPid(
                                            PunctuationKeyboardWindow::kWindowClassName, hostPi.dwProcessId);
                                        if (!hostPunctHwnd) Sleep(15);
                                    }
                                    Expect(hostPunctHwnd != nullptr,
                                           "Section 18e-2: KeyKeyUIHost displayed remote PunctuationKeyboardWindow");
                                    if (hostPunctHwnd) {
                                        // Temporarily enter PerMonitorV2 DPI context so GetDpiForWindow matches PerMonitorV2 KeyKeyUIHost.exe
                                        using SetThreadDpiCtxFn = HANDLE(WINAPI*)(HANDLE);
                                        HMODULE hU32Dpi = GetModuleHandleW(L"user32.dll");
                                        auto pSetDpiCtx = hU32Dpi
                                            ? reinterpret_cast<SetThreadDpiCtxFn>(GetProcAddress(hU32Dpi, "SetThreadDpiAwarenessContext"))
                                            : nullptr;
                                        HANDLE prevDpiCtx = pSetDpiCtx
                                            ? pSetDpiCtx(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))
                                            : nullptr;
                                        const UINT physDpi = GetWindowDpiSafe(hostPunctHwnd, POINT{182, 180}, true);
                                        PunctuationKeyboardWindow pkRef;
                                        int refW = 0, refH = 0;
                                        pkRef.configureForRenderAudit("Light", "zh_HK", physDpi, refW, refH);
                                        const RECT refClose = pkRef.closeRect();
                                        LPARAM closeLp = MAKELPARAM((refClose.left + refClose.right) / 2,
                                                                    (refClose.top + refClose.bottom) / 2);
                                        SendMessageW(hostPunctHwnd, WM_LBUTTONDOWN, MK_LBUTTON, closeLp);
                                        SendMessageW(hostPunctHwnd, WM_LBUTTONUP, 0, closeLp);
                                        if (pSetDpiCtx && prevDpiCtx) {
                                            pSetDpiCtx(prevDpiCtx);
                                        }
                                        const ULONGLONG cbDeadline = GetTickCount64() + 2000ULL;
                                        while (punctClosedCount == 0 && GetTickCount64() < cbDeadline) {
                                            MSG m = {};
                                            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                                                TranslateMessage(&m);
                                                DispatchMessageW(&m);
                                            }
                                            if (punctClosedCount == 0) Sleep(10);
                                        }
                                        Expect(punctClosedCount == 1,
                                               "Section 18e-2: Clicking [X] on remote PunctuationKeyboardWindow delivers UiHostCallbackType::PunctClosed");
                                    }

                                    // Client B taking over active host must notify Client A with HostHidPopups
                                    CandidateWindowData takeOverData;
                                    takeOverData.candidates = {L"\u4F60"};
                                    takeOverData.selectionKeys = {L'1'};
                                    takeOverData.pageCount = 1;
                                    clientB.sendUpdateCandidate(takeOverData, RECT{200, 200, 202, 224}, false);
                                    const ULONGLONG hidDeadline = GetTickCount64() + 2000ULL;
                                    while (hostHidCount == 0 && GetTickCount64() < hidDeadline) {
                                        MSG m = {};
                                        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                                            TranslateMessage(&m);
                                            DispatchMessageW(&m);
                                        }
                                        if (hostHidCount == 0) Sleep(10);
                                    }
                                    Expect(hostHidCount >= 1,
                                           "Section 18e-2: Client takeover on KeyKeyUIHost delivers UiHostCallbackType::HostHidPopups to prior client");
                                    // v1.0.36: Same-PID sibling thread sending ShowFloatingBar must NOT steal ownership
                                    // or hide Client B's active CandidateWindow on KeyKeyUIHost.
                                    {
                                        FloatingBarState sibBar;
                                        sibBar.badgeGlyph = L"\u7CB5";
                                        KeyKeyPopupMenuSnapshot sibSnap;
                                        clientA.sendShowFloatingBar(sibBar, 160, 160, false, sibSnap);
                                        Sleep(30);
                                        HWND liveCandStillVis = FindVisibleWindowByClassAndPid(
                                            L"KeyKeyWin.TSF.CandidateWindow", hostPi.dwProcessId);
                                        Expect(liveCandStillVis != nullptr,
                                               "Section 18e-2: Same-PID sibling ShowFloatingBar preserves active composing client's CandidateWindow on KeyKeyUIHost");
                                    }
                                    clientB.sendHideAll();
                                }
                                clientA.destroy();
                                clientB.destroy();
                                UiHostClient::SetHostWindowClassOverrideForTest(nullptr);
                            }

                            // Verify fast (<500 ms) eviction exit on named eviction event
                            const ULONGLONG evictStart = GetTickCount64();
                            if (hTestEvict) {
                                SetEvent(hTestEvict);
                            }
                            DWORD hostWait = WaitForSingleObject(hostPi.hProcess, 1500);
                            const ULONGLONG evictMs = GetTickCount64() - evictStart;
                            DWORD hostExit = 999;
                            if (hostWait == WAIT_OBJECT_0) {
                                GetExitCodeProcess(hostPi.hProcess, &hostExit);
                            } else {
                                TerminateProcess(hostPi.hProcess, 998);
                            }
                            Expect(hostWait == WAIT_OBJECT_0 && hostExit == 0 && evictMs < 500ULL,
                                   "Section 18e-2: KeyKeyUIHost.exe exited cleanly (exit=" + std::to_string(hostExit) +
                                       ") in " + std::to_string(evictMs) + " ms (<500 ms) when eviction event fired");
                            CloseHandle(hostPi.hThread);
                            CloseHandle(hostPi.hProcess);
                        }
                        if (hTestEvict) {
                            CloseHandle(hTestEvict);
                        }
                    }

                    if (bgHwnd) DestroyWindow(bgHwnd);
                    if (hBlueBrush) DeleteObject(hBlueBrush);
                    UnregisterClassW(bgWc.lpszClassName, GetModuleHandleW(nullptr));
                    std::filesystem::remove_all(lpacTempDir, lpacEc);

                    // 18e-3: C++ DEFERRED.md regressions (stray WM_LBUTTONUP, spoofed kMsgHideSiblingBar, thread focus loss)
                    {
                        CandidateWindow cwStray;
                        int strayClicks = 0;
                        cwStray.ensureCreated(GetModuleHandleW(nullptr), nullptr);
                        cwStray.setCallbacks([&](size_t) { ++strayClicks; }, nullptr);
                        CandidateWindowData strayData;
                        strayData.candidates = {L"\u4F60", L"\u674E"};
                        strayData.selectionKeys = {L'1', L'2'};
                        strayData.pageCount = 1;
                        cwStray.updateAndShow(strayData, RECT{200, 200, 202, 224});
                        if (!cwStray.itemRects().empty()) {
                            RECT r0 = cwStray.itemRects()[0];
                            LPARAM pt0 = MAKELPARAM((r0.left + r0.right) / 2, (r0.top + r0.bottom) / 2);
                            SendMessageW(cwStray.hwnd(), WM_LBUTTONUP, 0, pt0);
                            Expect(strayClicks == 0,
                                   "Section 18e-3: Stray WM_LBUTTONUP without prior WM_LBUTTONDOWN does not select a candidate");
                            SendMessageW(cwStray.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pt0);
                            SendMessageW(cwStray.hwnd(), WM_LBUTTONUP, 0, pt0);
                            Expect(strayClicks == 1,
                                   "Section 18e-3: Matched WM_LBUTTONDOWN + WM_LBUTTONUP selects candidate normally");
                        } else {
                            Expect(false, "Section 18e-3: Missing itemRects for stray click test");
                        }
                        cwStray.destroy();

                        FloatingBarWindow fbSpoof;
                        fbSpoof.ensureCreated(GetModuleHandleW(nullptr), nullptr);
                        fbSpoof.setForegroundOverrideForTest(1);
                        FloatingBarState fbSt;
                        fbSt.imDisplayName = L"\u7CB5\u62FC";
                        fbSt.badgeGlyph = L"\u7CB5";
                        fbSpoof.show(fbSt, 240, 240);
                        SendMessageW(fbSpoof.hwnd(), FloatingBarWindow::kMsgHideSiblingBar, 0, 0);
                        SendMessageW(fbSpoof.hwnd(), FloatingBarWindow::kMsgHideSiblingBar,
                                     static_cast<WPARAM>(GetCurrentProcessId()), 0);
                        SendMessageW(fbSpoof.hwnd(), FloatingBarWindow::kMsgHideSiblingBar,
                                     static_cast<WPARAM>(GetCurrentProcessId() + 99999u), 0);
                        Expect(fbSpoof.isVisible(),
                               "Section 18e-3: Spoofed kMsgHideSiblingBar broadcasts cannot hide foreground FloatingBarWindow");
                        fbSpoof.destroy();

                        MockThreadMgr focusTm;
                        MockEditableTfContext focusCtx;
                        focusCtx.backend.provideActiveView = true;
                        focusCtx.backend.layoutRect = RECT{220, 220, 222, 244};
                        focusCtx.backend.blockSyncAndQueueAsync = true;
                        MockSingleContextDocMgr focusDoc(&focusCtx);
                        focusTm.focusedDocMgr = &focusDoc;

                        auto* focusSvc = new KeyKeyTextService();
                        Expect(SUCCEEDED(focusSvc->ActivateEx(&focusTm, 1, 0)),
                               "Section 18e-3: ActivateEx succeeds for thread-focus async guard test");
                        focusSvc->selectInputMethodFromLangBar("SmartCantonese");
                        if (auto* fSess = focusSvc->engineSessionForTest()) {
                            KeyKeyStepResult st = fSess->handleOVKey('n', 0);
                            Expect(focusSvc->applyStepResultForTest(&focusCtx, st) == TF_S_ASYNC &&
                                       focusCtx.backend.queuedAsyncSessions.size() == 1,
                                   "Section 18e-3: Queued async candidate presentation step");
                            Expect(focusTm.threadFocusSink != nullptr &&
                                       SUCCEEDED(focusTm.threadFocusSink->OnKillThreadFocus()) &&
                                       focusSvc->hasThreadFocusLossForTest(),
                                   "Section 18e-3: OnKillThreadFocus marks m_hasThreadFocusLoss=true");
                            Expect(SUCCEEDED(focusCtx.backend.drainOldestAsyncSession()) &&
                                       !focusSvc->candidateWindowForTest().isVisible(),
                                   "Section 18e-3: Drained async edit session does not re-show CandidateWindow while thread focus is lost");
                            Expect(SUCCEEDED(focusTm.threadFocusSink->OnSetThreadFocus()) &&
                                       !focusSvc->hasThreadFocusLossForTest(),
                                   "Section 18e-3: OnSetThreadFocus clears m_hasThreadFocusLoss");
                        } else {
                            Expect(false, "Section 18e-3: Missing engine session for thread-focus guard test");
                        }
                        focusTm.focusedDocMgr = nullptr;
                        focusSvc->Deactivate();
                        focusSvc->Release();

                        // Integrity-level helper check & local PunctuationKeyboardWindow [X] close callback
                        Expect(GetCurrentProcessIntegrityRid() >= SECURITY_MANDATORY_MEDIUM_RID &&
                                   (IsCurrentProcessExactMediumIntegrity() != IsCurrentProcessHighOrAboveIntegrity()),
                               "Section 18e-3: Integrity helpers distinguish exact Medium-IL from High/System-IL cleanly");
                        PunctuationKeyboardWindow pkClose;
                        int pkClosed = 0;
                        pkClose.ensureCreated(GetModuleHandleW(nullptr), nullptr);
                        pkClose.setOnCloseRequested([&]() { ++pkClosed; });
                        pkClose.show(RECT{200, 200, 202, 224}, false, "Light", "zh_HK");
                        RECT cr = pkClose.closeRect();
                        LPARAM closePt = MAKELPARAM((cr.left + cr.right) / 2, (cr.top + cr.bottom) / 2);
                        SendMessageW(pkClose.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, closePt);
                        SendMessageW(pkClose.hwnd(), WM_LBUTTONUP, 0, closePt);
                        Expect(!pkClose.isVisible() && pkClosed == 1,
                               "Section 18e-3: PunctuationKeyboardWindow [X] click hides popup and invokes onCloseRequested");
                        pkClose.destroy();
                    }
                }

                // 18f. TSF Popup WH_CBT Re-Entrancy Protection, Stray HWND Self-Destruct & Eviction Teardown
                {
                    HINSTANCE hInst18f = GetModuleHandleW(nullptr);
                    HWND hostA = CreateWindowExW(
                        WS_EX_TOOLWINDOW, L"STATIC", L"HostA", WS_POPUP,
                        -32000, -32000, 100, 100, nullptr, nullptr, hInst18f, nullptr);
                    HWND hostB = CreateWindowExW(
                        WS_EX_TOOLWINDOW, L"STATIC", L"HostB", WS_POPUP,
                        -32000, -31800, 100, 100, nullptr, nullptr, hInst18f, nullptr);

                    // 18f-1: Synchronous WH_CBT re-entrancy during CreateWindowExW / DestroyWindow owner rebinds
                    //        must NEVER leak duplicate FloatingBar HWNDs or break click hit-testing.
                    struct CbtReentryCtx {
                        FloatingBarWindow* bar = nullptr;
                        HINSTANCE hInst = nullptr;
                        HWND reentryOwner = nullptr;
                        FloatingBarState state;
                        int reentryCalls = 0;
                        int depth = 0;
                    };
                    static CbtReentryCtx* g_cbtReentryCtx = nullptr;
                    auto cbtProc = [](int code, WPARAM wp, LPARAM lp) -> LRESULT {
                        if (g_cbtReentryCtx && g_cbtReentryCtx->depth == 0 &&
                            (code == HCBT_CREATEWND || code == HCBT_DESTROYWND)) {
                            HWND target = reinterpret_cast<HWND>(wp);
                            HINSTANCE targetInst = nullptr;
                            if (code == HCBT_CREATEWND) {
                                auto* cbtCreate = reinterpret_cast<LPCBT_CREATEWNDW>(lp);
                                targetInst = (cbtCreate && cbtCreate->lpcs)
                                    ? cbtCreate->lpcs->hInstance
                                    : reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(target, GWLP_HINSTANCE));
                            } else {
                                targetInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(target, GWLP_HINSTANCE));
                            }
                            wchar_t cls[64] = {};
                            if (target && targetInst == g_cbtReentryCtx->hInst &&
                                GetClassNameW(target, cls, ARRAYSIZE(cls)) > 0 &&
                                wcscmp(cls, FloatingBarWindow::kWindowClassName) == 0) {
                                g_cbtReentryCtx->depth++;
                                g_cbtReentryCtx->reentryCalls++;
                                g_cbtReentryCtx->bar->ensureCreated(g_cbtReentryCtx->hInst, g_cbtReentryCtx->reentryOwner);
                                g_cbtReentryCtx->bar->show(g_cbtReentryCtx->state, 180, 180);
                                g_cbtReentryCtx->depth--;
                            }
                        }
                        return CallNextHookEx(nullptr, code, wp, lp);
                    };

                    FloatingBarWindow bar;
                    bar.setForegroundOverrideForTest(1);
                    int chiEngToggled = 0;
                    FloatingBarCallbacks fbCb;
                    fbCb.onChiEngClick = [&]() { ++chiEngToggled; };
                    bar.setCallbacks(std::move(fbCb));

                    FloatingBarState barSt;
                    barSt.imDisplayName = L"\u7CB5\u62FC";
                    barSt.badgeGlyph = L"\u7CB5";
                    barSt.uiLanguage = "zh_HK";

                    CbtReentryCtx ctx;
                    ctx.bar = &bar;
                    ctx.hInst = hInst18f;
                    ctx.reentryOwner = hostB;
                    ctx.state = barSt;
                    g_cbtReentryCtx = &ctx;
                    HHOOK hCbt = SetWindowsHookExW(WH_CBT, cbtProc, nullptr, GetCurrentThreadId());

                    for (int cycle = 0; cycle < 5; ++cycle) {
                        HWND owner = (cycle % 2 == 0) ? hostA : hostB;
                        ctx.reentryOwner = (cycle % 2 == 0) ? hostB : hostA;
                        Expect(bar.ensureCreated(hInst18f, owner),
                               "Section 18f-1: ensureCreated succeeds under WH_CBT re-entrancy cycle " + std::to_string(cycle));
                        bar.show(barSt, 180, 180);
                    }
                    if (hCbt) {
                        UnhookWindowsHookEx(hCbt);
                    }
                    g_cbtReentryCtx = nullptr;

                    struct ThreadBarCount {
                        HINSTANCE expectedInst = nullptr;
                        int count = 0;
                        HWND soleHwnd = nullptr;
                    } tbCount;
                    tbCount.expectedInst = hInst18f;
                    EnumThreadWindows(
                        GetCurrentThreadId(),
                        [](HWND hwnd, LPARAM lp) -> BOOL {
                            auto* c = reinterpret_cast<ThreadBarCount*>(lp);
                            wchar_t cls[64] = {};
                            if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 &&
                                wcscmp(cls, FloatingBarWindow::kWindowClassName) == 0 &&
                                reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)) == c->expectedInst) {
                                c->count++;
                                c->soleHwnd = hwnd;
                            }
                            return TRUE;
                        },
                        reinterpret_cast<LPARAM>(&tbCount));
                    Expect(ctx.reentryCalls > 0 &&
                               bar.hwnd() != nullptr &&
                               tbCount.count == 1 &&
                               tbCount.soleHwnd == bar.hwnd(),
                           "Section 18f-1: WH_CBT re-entrancy stress leaves exact 1 FloatingBar HWND (reentries=" +
                               std::to_string(ctx.reentryCalls) + ", count=" + std::to_string(tbCount.count) + ")");

                    RECT chiRc = bar.partRect(FloatingBarPart::ChiEng);
                    LPARAM chiPt = MAKELPARAM((chiRc.left + chiRc.right) / 2, (chiRc.top + chiRc.bottom) / 2);
                    SendMessageW(bar.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, chiPt);
                    SendMessageW(bar.hwnd(), WM_LBUTTONUP, 0, chiPt);
                    Expect(chiEngToggled == 1,
                           "Section 18f-1: Synthetic WM_LBUTTONDOWN/WM_LBUTTONUP on ChiEng chip fires onChiEngClick cleanly after rebind stress");

                    // 18f-2: Stray FloatingBar HWND aliasing GWLP_USERDATA == &bar must self-destruct on WM_NULL
                    //        while leaving the real FloatingBarWindow HWND alive and visible.
                    HWND strayHwnd = CreateWindowExW(
                        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                        FloatingBarWindow::kWindowClassName,
                        L"Stray",
                        WS_POPUP,
                        -32000, -31700, 100, 34,
                        nullptr, nullptr, hInst18f, nullptr);
                    Expect(strayHwnd != nullptr, "Section 18f-2: Created stray FloatingBar HWND for alias self-destruct test");
                    if (strayHwnd) {
                        SetWindowLongPtrW(strayHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&bar));
                        SetWindowLongPtrW(strayHwnd, GWLP_WNDPROC, GetWindowLongPtrW(bar.hwnd(), GWLP_WNDPROC));
                        ShowWindow(strayHwnd, SW_SHOWNOACTIVATE);
                        SendMessageW(strayHwnd, WM_NULL, 0, 0);
                        Expect(!IsWindow(strayHwnd) && IsWindow(bar.hwnd()) && bar.isVisible(),
                               "Section 18f-2: Stray aliased FloatingBar HWND self-destructs on WM_NULL without disturbing real bar");
                    }
                    bar.destroy();
                    if (hostA) DestroyWindow(hostA);
                    if (hostB) DestroyWindow(hostB);

                    // 18f-3: Isolated eviction event destroys local popups on OnActivated(FALSE) and
                    //        Deactivate(), and detects .keykey_evicted / KeyKeyWin-PendingDelete- leaf dir.
                    std::wstring evictName18f = L"Local\\KeyKeyWin_EvictTest_" + std::to_wstring(GetCurrentProcessId()) + L"_18f";
                    SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", evictName18f.c_str());
                    HANDLE hEv18f = CreateEventW(nullptr, TRUE, FALSE, evictName18f.c_str());
                    Expect(hEv18f != nullptr, "Section 18f-3: Created isolated eviction event");

                    // Verify TextService::OnActivated(FALSE) and Deactivate() destroy popup HWNDs when evicted
                    ResetEvent(hEv18f);
                    MockThreadMgr evTm;
                    auto* evSvc = new KeyKeyTextService();
                    Expect(SUCCEEDED(evSvc->ActivateEx(&evTm, 201, 0)),
                           "Section 18f-3: ActivateEx succeeds for eviction teardown check");
                    evSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(1);
                    evSvc->floatingBarWindowMutableForTest().ensureCreated(hInst18f, nullptr);
                    evSvc->floatingBarWindowMutableForTest().show(barSt, 200, 200);
                    Expect(evSvc->floatingBarWindowForTest().hwnd() != nullptr,
                           "Section 18f-3: FloatingBar HWND exists prior to eviction OnActivated(FALSE)");
                    SetEvent(hEv18f);
                    evSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE);
                    Expect(evSvc->floatingBarWindowForTest().hwnd() == nullptr,
                           "Section 18f-3: OnActivated(FALSE) destroys local popup HWNDs when eviction is signaled");

                    ResetEvent(hEv18f);
                    evSvc->floatingBarWindowMutableForTest().ensureCreated(hInst18f, nullptr);
                    evSvc->floatingBarWindowMutableForTest().show(barSt, 200, 200);
                    Expect(evSvc->floatingBarWindowForTest().hwnd() != nullptr,
                           "Section 18f-3: FloatingBar HWND recreated before eviction Deactivate()");
                    SetEvent(hEv18f);
                    evSvc->Deactivate();
                    Expect(evSvc->floatingBarWindowForTest().hwnd() == nullptr,
                           "Section 18f-3: Deactivate() destroys local popup HWNDs when eviction is signaled");
                    evSvc->Release();

                    // Verify live quarantine-moved DLL self-detects eviction (GetModuleFileNameW caches original runtime-* path,
                    // which disappears when Remove-KeyKeyInstallTree moves the already-loaded DLL to KeyKeyWin-PendingDelete-*)
                    // AND verify non-leaf ancestor directory named KeyKeyWin-PendingDelete-backups does NOT trigger false eviction.
                    ResetEvent(hEv18f);
                    Expect(!KeyKeyEngineRuntime::IsEvictionSignaled(nullptr),
                           "Section 18f-3: Unsignaled isolated eviction event reports false for null module");
                    std::filesystem::path srcDll18f(dllPath);
                    if (std::filesystem::exists(srcDll18f)) {
                        std::filesystem::path liveRtDir = tempUser / L"runtime-live-18f";
                        std::filesystem::path quarDir = tempUser / L"KeyKeyWin-PendingDelete-18f";
                        std::filesystem::path falseAncestorDir = tempUser / L"KeyKeyWin-PendingDelete-backups" / L"KeyKeyWin";
                        std::filesystem::create_directories(liveRtDir, ec);
                        std::filesystem::create_directories(quarDir, ec);
                        std::filesystem::create_directories(falseAncestorDir, ec);

                        std::filesystem::path liveDll = liveRtDir / srcDll18f.filename();
                        std::filesystem::path movedDll = quarDir / srcDll18f.filename();
                        std::filesystem::path safeDll = falseAncestorDir / srcDll18f.filename();
                        std::filesystem::copy_file(srcDll18f, liveDll, std::filesystem::copy_options::overwrite_existing, ec);
                        std::filesystem::copy_file(srcDll18f, safeDll, std::filesystem::copy_options::overwrite_existing, ec);

                        // 1. Non-leaf ancestor substring must NOT falsely evict an active runtime
                        HMODULE hSafeMod = LoadLibraryExW(safeDll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
                        Expect(hSafeMod != nullptr && !KeyKeyEngineRuntime::IsEvictionSignaled(hSafeMod),
                               "Section 18f-3: Non-leaf KeyKeyWin-PendingDelete-backups ancestor does NOT falsely signal eviction");
                        if (hSafeMod) {
                            FreeLibrary(hSafeMod);
                        }

                        // 2. Live runtime-* module reports false until .keykey_evicted marker is written
                        HMODULE hLiveMod = LoadLibraryExW(liveDll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
                        Expect(hLiveMod != nullptr && !KeyKeyEngineRuntime::IsEvictionSignaled(hLiveMod),
                               "Section 18f-3: Live runtime-* module reports false before retirement marker");
                        {
                            std::ofstream evMarker18f(liveRtDir / L".keykey_evicted", std::ios::binary);
                            evMarker18f << "1";
                        }
                        Expect(hLiveMod != nullptr && KeyKeyEngineRuntime::IsEvictionSignaled(hLiveMod),
                               "Section 18f-3: Live runtime-* module with .keykey_evicted marker reports evicted");
                        if (hLiveMod) {
                            FreeLibrary(hLiveMod);
                        }

                        // 3. Module loaded directly from a KeyKeyWin-PendingDelete-* leaf directory also reports evicted
                        std::filesystem::copy_file(srcDll18f, movedDll, std::filesystem::copy_options::overwrite_existing, ec);
                        HMODULE hQuarMod = LoadLibraryExW(movedDll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
                        Expect(hQuarMod != nullptr && KeyKeyEngineRuntime::IsEvictionSignaled(hQuarMod),
                               "Section 18f-3: Module residing in KeyKeyWin-PendingDelete-* leaf dir self-detects eviction");
                        if (hQuarMod) {
                            FreeLibrary(hQuarMod);
                        }
                        std::filesystem::remove_all(liveRtDir, ec);
                        std::filesystem::remove_all(quarDir, ec);
                        std::filesystem::remove_all(tempUser / L"KeyKeyWin-PendingDelete-backups", ec);
                    } else {
                        Expect(false, "Section 18f-3: Runner dllPath argument missing on disk");
                    }

                    if (hEv18f) {
                        ResetEvent(hEv18f);
                        CloseHandle(hEv18f);
                    }
                    SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", nullptr);
                }

                // 18g: Floating Bar Settings Gear & IM menus without ITfLangBarItemMgr (m_langBarButton == nullptr),
                //      UIHost MenuCommand dispatch after transient OnKillThreadFocus, and evicted/quarantined DLL
                //      ActiveRuntimeDir recovery without infinite SharedInstance re-eviction.
                {
                    HINSTANCE hInst18g = GetModuleHandleW(nullptr);

                    // 18g-1: MockThreadMgr with disableLangBarItemMgr=true omits IID_ITfLangBarItemMgr -> m_langBarButton == nullptr.
                    //        Gear menu snapshot, executePopupMenuCommand, and Settings click hit-test must all work.
                    MockThreadMgr gearTm;
                    gearTm.disableLangBarItemMgr = true;
                    auto* gearSvc = new KeyKeyTextService();
                    Expect(SUCCEEDED(gearSvc->ActivateEx(&gearTm, 301, 0)),
                           "Section 18g-1: ActivateEx succeeds against MockThreadMgr without ITfLangBarItemMgr");
                    Expect(!gearSvc->hasLangBarButtonForTest(),
                           "Section 18g-1: Verified m_langBarButton == nullptr on MockThreadMgr");

                    KeyKeyPopupMenuSnapshot gearSnap = gearSvc->capturePopupMenuSnapshot();
                    HMENU gearMenu = BuildKeyKeyWin32PopupMenu(gearSnap, true, false);
                    HMENU imMenu = BuildKeyKeyInputMethodPopupMenu(gearSnap);
                    Expect(!gearSnap.inputMethods.empty() && gearMenu != nullptr && imMenu != nullptr,
                           "Section 18g-1: capturePopupMenuSnapshot and Win32 popup HMENU builders succeed without m_langBarButton");
                    if (gearMenu) DestroyMenu(gearMenu);
                    if (imMenu) DestroyMenu(imMenu);

                    const bool simpBefore = gearSvc->isSimplifiedChineseEnabled();
                    const bool fwBefore = gearSvc->isFullWidthMode();
                    const bool miniBefore = gearSvc->isFloatingBarMiniMode();
                    Expect(SUCCEEDED(gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleSimplified)) &&
                               gearSvc->isSimplifiedChineseEnabled() != simpBefore,
                           "Section 18g-1: executePopupMenuCommand(ToggleSimplified) works with m_langBarButton == nullptr");
                    Expect(SUCCEEDED(gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleFullWidth)) &&
                               gearSvc->isFullWidthMode() != fwBefore,
                           "Section 18g-1: executePopupMenuCommand(ToggleFullWidth) works with m_langBarButton == nullptr");
                    Expect(SUCCEEDED(gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleMiniMode)) &&
                               gearSvc->isFloatingBarMiniMode() != miniBefore,
                           "Section 18g-1: executePopupMenuCommand(ToggleMiniMode) works with m_langBarButton == nullptr");
                    // Restore toggles so subsequent assertions start cleanly
                    gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleSimplified);
                    gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleFullWidth);
                    gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleMiniMode);

                    // Verify synthetic click on FloatingBarPart::Settings invokes onSettingsClick cleanly
                    FloatingBarWindow gearBar;
                    gearBar.setForegroundOverrideForTest(1);
                    int settingsClicks = 0;
                    POINT lastAnchor = {-1, -1};
                    FloatingBarCallbacks gearCb;
                    gearCb.onSettingsClick = [&](POINT anchor, bool /*openAbove*/) {
                        ++settingsClicks;
                        lastAnchor = anchor;
                    };
                    gearBar.setCallbacks(std::move(gearCb));
                    gearBar.ensureCreated(hInst18g, nullptr);
                    FloatingBarState gearSt;
                    gearSt.imDisplayName = L"\u7CB5\u62FC";
                    gearSt.badgeGlyph = L"\u7CB5";
                    gearBar.show(gearSt, 240, 240);
                    RECT gearRc = gearBar.partRect(FloatingBarPart::Settings);
                    Expect(gearRc.right > gearRc.left && gearRc.bottom > gearRc.top,
                           "Section 18g-1: FloatingBarPart::Settings has non-empty hit rect");
                    LPARAM gearPt = MAKELPARAM((gearRc.left + gearRc.right) / 2, (gearRc.top + gearRc.bottom) / 2);
                    SendMessageW(gearBar.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, gearPt);
                    SendMessageW(gearBar.hwnd(), WM_LBUTTONUP, 0, gearPt);
                    Expect(settingsClicks == 1 && lastAnchor.x >= 0 && lastAnchor.y >= 0,
                           "Section 18g-1: Synthetic click on Settings Gear fires onSettingsClick with valid screen anchor");
                    gearBar.destroy();

                    // Verify RunKeyKeyModalPopupMenu inherits normalized host-root ownership (Band 6 LPAC contract)
                    // while keeping menuHwnd visible + WS_EX_LAYERED so win32k!xxxSetForegroundWindow succeeds.
                    {
                        HWND ownerRoot18g = CreateWindowExW(
                            WS_EX_TOOLWINDOW, L"STATIC", L"OwnerRoot18g", WS_POPUP,
                            -32000, -32000, 100, 100, nullptr, nullptr, hInst18g, nullptr);
                        HWND ownerChild18g = ownerRoot18g
                            ? CreateWindowExW(0, L"STATIC", L"OwnerChild18g", WS_CHILD,
                                              0, 0, 50, 50, ownerRoot18g, nullptr, hInst18g, nullptr)
                            : nullptr;
                        Expect(ownerRoot18g != nullptr && ownerChild18g != nullptr &&
                                   NormalizePopupOwnerHwnd(ownerChild18g) == ownerRoot18g,
                               "Section 18g-1: NormalizePopupOwnerHwnd normalizes WS_CHILD to same-PID GA_ROOT");

                        struct ModalMenuProbe18g {
                            HWND menuOwner = nullptr;
                            HWND gwOwner = nullptr;
                            bool visible = false;
                            LONG_PTR exStyle = 0;
                            int ticks = 0;
                        };
                        static ModalMenuProbe18g* g_menuProbe18g = nullptr;
                        ModalMenuProbe18g menuProbe;
                        g_menuProbe18g = &menuProbe;
                        auto menuTimerProc = [](HWND, UINT, UINT_PTR idEvent, DWORD) {
                            if (!g_menuProbe18g) {
                                KillTimer(nullptr, idEvent);
                                return;
                            }
                            g_menuProbe18g->ticks++;
                            GUITHREADINFO gti = {};
                            gti.cbSize = sizeof(gti);
                            if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) && gti.hwndMenuOwner != nullptr) {
                                g_menuProbe18g->menuOwner = gti.hwndMenuOwner;
                                g_menuProbe18g->gwOwner = GetWindow(gti.hwndMenuOwner, GW_OWNER);
                                g_menuProbe18g->visible = (IsWindowVisible(gti.hwndMenuOwner) != FALSE);
                                g_menuProbe18g->exStyle = GetWindowLongPtrW(gti.hwndMenuOwner, GWL_EXSTYLE);
                                PostMessageW(gti.hwndMenuOwner, WM_CANCELMODE, 0, 0);
                            }
                            EndMenu();
                            if (g_menuProbe18g->menuOwner != nullptr || g_menuProbe18g->ticks >= 20) {
                                KillTimer(nullptr, idEvent);
                            }
                        };
                        HMENU probeMenu18g = CreatePopupMenu();
                        if (probeMenu18g) {
                            AppendMenuW(probeMenu18g, MF_STRING, 101, L"ProbeItem");
                            UINT_PTR tid18g = SetTimer(nullptr, 0, 15, menuTimerProc);
                            RunKeyKeyModalPopupMenu(
                                hInst18g,
                                probeMenu18g,
                                TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                POINT{200, 200},
                                false,
                                nullptr,
                                ownerChild18g);
                            if (tid18g != 0) {
                                KillTimer(nullptr, tid18g);
                            }
                        }
                        g_menuProbe18g = nullptr;
                        Expect(menuProbe.menuOwner != nullptr &&
                                   menuProbe.visible &&
                                   (menuProbe.exStyle & WS_EX_LAYERED) != 0 &&
                                   menuProbe.gwOwner == ownerRoot18g,
                               "Section 18g-1: RunKeyKeyModalPopupMenu creates visible layered helper owned by normalized host root");
                        if (ownerChild18g) DestroyWindow(ownerChild18g);
                        if (ownerRoot18g) DestroyWindow(ownerRoot18g);
                    }

                    // 18g-2: Remote UIHost deferred-HideAll ack bitmask preserves m_remoteFloatingBarVisible across
                    //        mid-menu OnKillThreadFocus, keeps MiniMode/Symbol docking/ToggleFloatingBar synchronized,
                    //        and live KeyKeyUIHost.exe hides its FloatingBar on MenuCommand(ToggleFloatingBar).
                    Expect(gearSvc->ensureUiHostClientForTest() && gearSvc->uiHostCallbackHwndForTest() != nullptr,
                           "Section 18g-2: UiHostClient callback HWND created for MenuCommand dispatch test");
                    {
                        struct DeferMockState18g {
                            bool deferFbOnHideAll = true;
                            bool deferSymOnHideAll = false;
                            int showFbCount = 0;
                            bool lastUpdateOnly = false;
                            bool lastMiniMode = false;
                            int hideFbCount = 0;
                            int showSymCount = 0;
                            bool lastAnchorToBar = false;
                            int hideAllCount = 0;
                        };
                        DeferMockState18g mockSt;
                        const std::wstring mockCls18g = L"KeyKeyWin.UIHost.DeferMock_" + std::to_wstring(GetCurrentProcessId());
                        WNDCLASSEXW mwc = {};
                        mwc.cbSize = sizeof(mwc);
                        mwc.hInstance = hInst18g;
                        mwc.lpszClassName = mockCls18g.c_str();
                        mwc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
                            if (msg == WM_NCCREATE) {
                                auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
                                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                                return TRUE;
                            }
                            auto* st = reinterpret_cast<DeferMockState18g*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                            if (msg == WM_COPYDATA && st) {
                                auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
                                if (cds && cds->lpData && cds->dwData == static_cast<ULONG_PTR>(kUiHostProtocolMagic)) {
                                    UiHostWireReader r(static_cast<const uint8_t*>(cds->lpData), cds->cbData);
                                    UiHostCommand cmd = UiHostCommand::HideAll;
                                    if (r.readHeader(cmd)) {
                                        if (cmd == UiHostCommand::ShowFloatingBar) {
                                            FloatingBarState fbSt;
                                            int32_t sx = 0, sy = 0;
                                            bool upd = false;
                                            KeyKeyPopupMenuSnapshot snap;
                                            if (r.readFloatingBarState(fbSt) && r.readI32(sx) && r.readI32(sy) &&
                                                r.readBool(upd) && r.readMenuSnapshot(snap)) {
                                                st->showFbCount++;
                                                st->lastUpdateOnly = upd;
                                                st->lastMiniMode = fbSt.miniMode;
                                            }
                                            return static_cast<LRESULT>(kUiHostAckHandled);
                                        }
                                        if (cmd == UiHostCommand::HideFloatingBar) {
                                            st->hideFbCount++;
                                            return static_cast<LRESULT>(kUiHostAckHandled);
                                        }
                                        if (cmd == UiHostCommand::ShowSymbolWindow) {
                                            std::vector<KeyKeySymbolCategory> cats;
                                            RECT anc = {};
                                            bool anchorBar = false;
                                            std::string tm, ul;
                                            uint32_t ic = 0;
                                            if (r.readSymbolCategories(cats) && r.readRect(anc) && r.readBool(anchorBar) &&
                                                r.readString(tm) && r.readString(ul) && r.readU32(ic)) {
                                                st->showSymCount++;
                                                st->lastAnchorToBar = anchorBar;
                                            }
                                            return static_cast<LRESULT>(kUiHostAckHandled);
                                        }
                                        if (cmd == UiHostCommand::HideAll) {
                                            st->hideAllCount++;
                                            LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                                            if (st->deferFbOnHideAll) ack |= static_cast<LRESULT>(kUiHostAckFloatingBarDeferred);
                                            if (st->deferSymOnHideAll) ack |= static_cast<LRESULT>(kUiHostAckSymbolWindowDeferred);
                                            return ack;
                                        }
                                        return static_cast<LRESULT>(kUiHostAckHandled);
                                    }
                                }
                            }
                            return DefWindowProcW(hwnd, msg, wp, lp);
                        };
                        RegisterClassExW(&mwc);
                        HWND mockHost18g = CreateWindowExW(
                            0, mockCls18g.c_str(), L"", 0, 0, 0, 0, 0,
                            HWND_MESSAGE, nullptr, hInst18g, &mockSt);
                        Expect(mockHost18g != nullptr, "Section 18g-2: Created in-process deferred-HideAll mock UIHost");
                        if (mockHost18g) {
                            UiHostClient::SetHostWindowClassOverrideForTest(mockCls18g.c_str());
                            gearSvc->setForceRemoteUiHostForTest(true);
                            gearSvc->OnSetFocus(TRUE);
                            Expect(gearSvc->isRemoteFloatingBarVisibleForTest() && mockSt.showFbCount >= 1,
                                   "Section 18g-2: OnSetFocus(TRUE) shows remote FloatingBar via mock UIHost");

                            // Mid-menu OnKillThreadFocus sends HideAll -> mock returns FloatingBarDeferred bit.
                            gearSvc->OnKillThreadFocus();
                            Expect(gearSvc->hasThreadFocusLossForTest() &&
                                       mockSt.hideAllCount >= 1 &&
                                       gearSvc->isRemoteFloatingBarVisibleForTest(),
                                   "Section 18g-2: Deferred HideAll ack preserves m_remoteFloatingBarVisible across mid-menu OnKillThreadFocus");

                            // Foreground returns (OnSetThreadFocus) -> MenuCommand(ToggleMiniMode) syncs updateOnly=true,
                            // MenuCommand(OpenSymbols) docks to FloatingBar, and ToggleFloatingBar hides remote bar.
                            gearSvc->OnSetThreadFocus();
                            Expect(!gearSvc->hasThreadFocusLossForTest() && gearSvc->isRemoteFloatingBarVisibleForTest(),
                                   "Section 18g-2: OnSetThreadFocus clears focus loss while preserving remote FloatingBar visibility");
                            const int showBeforeMini = mockSt.showFbCount;
                            const bool miniBeforeCb = gearSvc->isFloatingBarMiniMode();
                            SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                         kMsgUiHostCallback,
                                         static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                         static_cast<LPARAM>(kKeyKeyMenuIdToggleMiniMode));
                            Expect(gearSvc->isFloatingBarMiniMode() != miniBeforeCb &&
                                       mockSt.showFbCount > showBeforeMini &&
                                       mockSt.lastUpdateOnly &&
                                       mockSt.lastMiniMode == gearSvc->isFloatingBarMiniMode(),
                                   "Section 18g-2: MenuCommand(ToggleMiniMode) after deferred HideAll syncs remote FloatingBar (updateOnly=true)");

                            const int showSymBefore = mockSt.showSymCount;
                            SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                         kMsgUiHostCallback,
                                         static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                         static_cast<LPARAM>(kKeyKeyMenuIdOpenSymbols));
                            Expect(mockSt.showSymCount > showSymBefore && mockSt.lastAnchorToBar,
                                   "Section 18g-2: MenuCommand(OpenSymbols) after deferred HideAll docks SymbolWindow to remote FloatingBar");
                            // Close symbol window cleanly
                            gearSvc->executePopupMenuCommand(kKeyKeyMenuIdOpenSymbols);

                            const int hideFbBefore1 = mockSt.hideFbCount;
                            SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                         kMsgUiHostCallback,
                                         static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                         static_cast<LPARAM>(kKeyKeyMenuIdToggleFloatingBar));
                            Expect(!gearSvc->isFloatingBarEnabled() &&
                                       !gearSvc->isRemoteFloatingBarVisibleForTest() &&
                                       mockSt.hideFbCount > hideFbBefore1,
                                   "Section 18g-2: MenuCommand(ToggleFloatingBar) sends HideFloatingBar and clears remote visibility");

                            // Re-enable FloatingBar, then verify ToggleFloatingBar STILL hides remote bar even if
                            // OnSetThreadFocus has not yet arrived after deferred HideAll.
                            gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleFloatingBar);
                            Expect(gearSvc->isFloatingBarEnabled() && gearSvc->isRemoteFloatingBarVisibleForTest(),
                                   "Section 18g-2: Re-enabling FloatingBar restores remote visibility");
                            gearSvc->OnKillThreadFocus();
                            const int hideFbBefore2 = mockSt.hideFbCount;
                            SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                         kMsgUiHostCallback,
                                         static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                         static_cast<LPARAM>(kKeyKeyMenuIdToggleFloatingBar));
                            Expect(!gearSvc->isFloatingBarEnabled() &&
                                       !gearSvc->isRemoteFloatingBarVisibleForTest() &&
                                       mockSt.hideFbCount > hideFbBefore2,
                                   "Section 18g-2: MenuCommand(ToggleFloatingBar) still sends HideFloatingBar even before OnSetThreadFocus");

                            // Restore MiniMode & FloatingBar enabled state
                            gearSvc->OnSetThreadFocus();
                            gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleMiniMode);
                            gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleFloatingBar);

                            UiHostClient::SetHostWindowClassOverrideForTest(nullptr);
                            gearSvc->setForceRemoteUiHostForTest(false);
                            DestroyWindow(mockHost18g);
                        }
                        UnregisterClassW(mockCls18g.c_str(), hInst18g);
                    }

                    // Live KeyKeyUIHost.exe end-to-end check: remote FloatingBar shows and hides cleanly on ToggleFloatingBar
                    {
                        wchar_t selfPath18g[MAX_PATH] = {};
                        GetModuleFileNameW(nullptr, selfPath18g, MAX_PATH);
                        std::filesystem::path selfDir18g = std::filesystem::path(selfPath18g).parent_path();
                        std::filesystem::path uiHost18g = selfDir18g / L"KeyKeyUIHost.exe";
                        if (!std::filesystem::exists(uiHost18g)) {
                            std::filesystem::path altX64 = selfDir18g.parent_path() / L"build-x64" / L"KeyKeyUIHost.exe";
                            if (std::filesystem::exists(altX64)) {
                                uiHost18g = altX64;
                            }
                        }
                        if (std::filesystem::exists(uiHost18g)) {
                            const std::wstring suf18g = std::to_wstring(GetCurrentProcessId()) + L"_18g_" + std::to_wstring(GetTickCount64());
                            const std::wstring cls18g = L"KeyKeyWin.UIHost.Test18g_" + suf18g;
                            const std::wstring ev18g = L"Local\\KeyKeyWin_TestEvict18g_" + suf18g;
                            HANDLE hEv18g = CreateEventW(nullptr, TRUE, FALSE, ev18g.c_str());
                            std::wstring cmd18g = L"\"" + uiHost18g.wstring() + L"\" --test-class " + cls18g +
                                                  L" --evict-event " + ev18g + L" --no-watchdog";
                            std::vector<wchar_t> cmdMut18g(cmd18g.begin(), cmd18g.end());
                            cmdMut18g.push_back(L'\0');
                            STARTUPINFOW si18g = {};
                            si18g.cb = sizeof(si18g);
                            PROCESS_INFORMATION pi18g = {};
                            BOOL started18g = CreateProcessW(
                                uiHost18g.wstring().c_str(), cmdMut18g.data(),
                                nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                nullptr, uiHost18g.parent_path().wstring().c_str(),
                                &si18g, &pi18g);
                            Expect(started18g != FALSE, "Section 18g-2: Launched live KeyKeyUIHost.exe for remote ToggleFloatingBar test");
                            if (started18g) {
                                HWND ipc18g = nullptr;
                                const ULONGLONG dl18g = GetTickCount64() + 5000ULL;
                                while (!ipc18g && GetTickCount64() < dl18g) {
                                    ipc18g = FindWindowExW(HWND_MESSAGE, nullptr, cls18g.c_str(), nullptr);
                                    if (!ipc18g) Sleep(15);
                                }
                                if (ipc18g) {
                                    UiHostClient::SetHostWindowClassOverrideForTest(cls18g.c_str());
                                    gearSvc->setForceRemoteUiHostForTest(true);
                                    gearSvc->OnSetFocus(TRUE);

                                    HWND liveFb = nullptr;
                                    const ULONGLONG fbDl = GetTickCount64() + 3000ULL;
                                    while (!liveFb && GetTickCount64() < fbDl) {
                                        liveFb = FindVisibleWindowByClassAndPid(FloatingBarWindow::kWindowClassName, pi18g.dwProcessId);
                                        if (!liveFb) Sleep(15);
                                    }
                                    Expect(liveFb != nullptr,
                                           "Section 18g-2: Live KeyKeyUIHost.exe displays visible FloatingBar window");

                                    SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                                 kMsgUiHostCallback,
                                                 static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                                 static_cast<LPARAM>(kKeyKeyMenuIdToggleFloatingBar));
                                    HWND afterHideFb = FindVisibleWindowByClassAndPid(FloatingBarWindow::kWindowClassName, pi18g.dwProcessId);
                                    Expect(afterHideFb == nullptr && !gearSvc->isRemoteFloatingBarVisibleForTest(),
                                           "Section 18g-2: MenuCommand(ToggleFloatingBar) hides live KeyKeyUIHost.exe FloatingBar window");

                                    // Restore FloatingBar enabled state cleanly
                                    gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleFloatingBar);
                                    UiHostClient::SetHostWindowClassOverrideForTest(nullptr);
                                    gearSvc->setForceRemoteUiHostForTest(false);
                                }
                                if (hEv18g) SetEvent(hEv18g);
                                if (WaitForSingleObject(pi18g.hProcess, 1500) != WAIT_OBJECT_0) {
                                    TerminateProcess(pi18g.hProcess, 998);
                                }
                                CloseHandle(pi18g.hThread);
                                CloseHandle(pi18g.hProcess);
                            }
                            if (hEv18g) CloseHandle(hEv18g);
                        }
                    }

                    // Verify Simplified toggle also works via MenuCommand callback after OnKillThreadFocus
                    gearSvc->OnKillThreadFocus();
                    const bool simpBeforeCb = gearSvc->isSimplifiedChineseEnabled();
                    SendMessageW(gearSvc->uiHostCallbackHwndForTest(),
                                 kMsgUiHostCallback,
                                 static_cast<WPARAM>(static_cast<uint32_t>(UiHostCallbackType::MenuCommand)),
                                 static_cast<LPARAM>(kKeyKeyMenuIdToggleSimplified));
                    Expect(gearSvc->isSimplifiedChineseEnabled() != simpBeforeCb,
                           "Section 18g-2: UiHostCallbackType::MenuCommand executes Simplified toggle without m_langBarButton");
                    gearSvc->executePopupMenuCommand(kKeyKeyMenuIdToggleSimplified);
                    gearSvc->Deactivate();
                    gearSvc->Release();

                    // 18g-3: Quarantined/evicted DLL recovers data dir & KeyKeyPreferences.exe via
                    //        KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE while staying unpinned for clean DLL unload (§29e)
                    //        and keeping FloatingBar visible via IsDataDirectoryHealthy.
                    std::filesystem::path srcDll18g(dllPath);
                    std::filesystem::path srcKlm18g = std::filesystem::path(dataDir) / L"Databases" / L"KeyKeyLexicon.klm";
                    if (std::filesystem::exists(srcDll18g) && std::filesystem::exists(srcKlm18g)) {
                        std::filesystem::path quarDir18g = tempUser / L"KeyKeyWin-PendingDelete-18g";
                        std::filesystem::path activeRt18g = tempUser / L"runtime-20991231-235959";
                        std::filesystem::create_directories(quarDir18g, ec);
                        std::filesystem::create_directories(activeRt18g / L"Databases", ec);

                        std::filesystem::path quarDll18g = quarDir18g / (L"locked-0-" + srcDll18g.filename().wstring() + L".pending");
                        std::filesystem::path activeKlm18g = activeRt18g / L"Databases" / L"KeyKeyLexicon.klm";
                        std::filesystem::path activePref18g = activeRt18g / L"KeyKeyPreferences.exe";
                        std::filesystem::copy_file(srcDll18g, quarDll18g, std::filesystem::copy_options::overwrite_existing, ec);
                        std::filesystem::copy_file(srcKlm18g, activeKlm18g, std::filesystem::copy_options::overwrite_existing, ec);
                        {
                            std::ofstream pf(activePref18g, std::ios::binary);
                            pf << "MZ";
                        }

                        KeyKeyEngineRuntime::EvictSharedInstance();
                        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
                        SetEnvironmentVariableW(L"KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE", activeRt18g.wstring().c_str());

                        HMODULE hQuar18g = LoadLibraryExW(quarDll18g.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
                        Expect(hQuar18g != nullptr,
                               "Section 18g-3: Loaded quarantined pending DLL for active-runtime fallback test");
                        if (hQuar18g) {
                            std::wstring resolvedData = KeyKeyEngineRuntime::ResolveDefaultDataDirectory(hQuar18g);
                            std::wstring resolvedPref = ResolveActiveRuntimeSubPath(hQuar18g, L"KeyKeyPreferences.exe");
                            Expect(_wcsicmp(resolvedData.c_str(), activeRt18g.wstring().c_str()) == 0,
                                   "Section 18g-3: Quarantined DLL ResolveDefaultDataDirectory falls back to active runtime dir");
                            Expect(_wcsicmp(resolvedPref.c_str(), activePref18g.wstring().c_str()) == 0,
                                   "Section 18g-3: Quarantined DLL ResolveActiveRuntimeSubPath finds active KeyKeyPreferences.exe");

                            auto rt1 = KeyKeyEngineRuntime::SharedInstance(hQuar18g);
                            auto rt2 = KeyKeyEngineRuntime::SharedInstance(hQuar18g);
                            Expect(rt1 != nullptr && rt1->isInitialized() &&
                                       rt2 != nullptr && rt2->isInitialized() &&
                                       _wcsicmp(rt1->dataDirectory().c_str(), activeRt18g.wstring().c_str()) == 0 &&
                                       _wcsicmp(rt2->dataDirectory().c_str(), activeRt18g.wstring().c_str()) == 0 &&
                                       rt1.use_count() == 1 && rt2.get() != rt1.get(),
                                   "Section 18g-3: Quarantined DLL SharedInstance initializes cleanly against active runtime while staying unpinned for DLL unload");

                            Expect(KeyKeyEngineRuntime::IsDataDirectoryHealthy(activeRt18g.wstring()),
                                   "Section 18g-3: Recovered active runtime reports IsDataDirectoryHealthy=true");

                            // 18g-4 (v1.0.23): Retired DLL on an active healthy runtime migrates once off an
                            //        evicted dataDir on OnActivated(FALSE/TRUE), then keeps FloatingBar HWND
                            //        warm across subsequent Win+Space switches until an active eviction fires.
                            {
                                std::filesystem::path oldRt18g = tempUser / L"runtime-20250101-000001";
                                std::filesystem::create_directories(oldRt18g / L"Databases", ec);
                                std::filesystem::copy_file(
                                    srcKlm18g,
                                    oldRt18g / L"Databases" / L"KeyKeyLexicon.klm",
                                    std::filesystem::copy_options::overwrite_existing,
                                    ec);

                                const std::wstring evWarmName =
                                    L"Local\\KeyKeyWin_WarmMig18g_" + std::to_wstring(GetCurrentProcessId());
                                HANDLE hWarmEv = CreateEventW(nullptr, TRUE, FALSE, evWarmName.c_str());
                                SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", evWarmName.c_str());
                                SetEnvironmentVariableW(L"KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE", oldRt18g.wstring().c_str());

                                HINSTANCE savedInst18g = g_hInstance;
                                g_hInstance = hQuar18g;

                                MockThreadMgr warmTm;
                                auto* warmSvc = new KeyKeyTextService();
                                Expect(SUCCEEDED(warmSvc->ActivateEx(&warmTm, 311, 0)),
                                       "Section 18g-4: ActivateEx succeeds on retired module against initial runtime");
                                warmSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(1);
                                warmSvc->floatingBarWindowMutableForTest().show(
                                    warmSvc->floatingBarWindowForTest().state(), 220, 220);
                                HWND preUpgradeHwnd = warmSvc->floatingBarWindowForTest().hwnd();
                                Expect(preUpgradeHwnd != nullptr,
                                       "Section 18g-4: FloatingBar HWND exists prior to simulated in-place upgrade");

                                // Simulate in-place upgrade retiring oldRt18g and activating activeRt18g.
                                // Toggle Full-Width & Alphanumeric modes prior to eviction teardown to
                                // prove both survive OnActivated(FALSE) -> OnActivated(TRUE) migration.
                                warmSvc->toggleFullWidthFromLangBar();
                                warmSvc->toggleAlphanumericFromLangBar();
                                Expect(warmSvc->isFullWidthMode() && warmSvc->isAlphanumericMode(),
                                       "Section 18g-4: Pre-migration Full-Width and Alphanumeric modes are enabled");
                                {
                                    std::ofstream evOld(oldRt18g / L".keykey_evicted", std::ios::binary);
                                    evOld << "1";
                                }
                                SetEnvironmentVariableW(L"KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE", activeRt18g.wstring().c_str());

                                // First Win+Space away tears down unhealthy oldRt18g once; switching back migrates to activeRt18g.
                                warmSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE);
                                Expect(warmSvc->floatingBarWindowForTest().hwnd() == nullptr,
                                       "Section 18g-4: First OnActivated(FALSE) after upgrade tears down unhealthy runtime once");
                                warmSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, TRUE);
                                Expect(warmSvc->isFullWidthMode() && warmSvc->isAlphanumericMode(),
                                       "Section 18g-4: OnActivated(TRUE) restores Full-Width and Alphanumeric modes preserved across eviction teardown");
                                warmSvc->floatingBarWindowMutableForTest().setForegroundOverrideForTest(1);
                                warmSvc->floatingBarWindowMutableForTest().show(
                                    warmSvc->floatingBarWindowForTest().state(), 220, 220);
                                HWND migratedHwnd = warmSvc->floatingBarWindowForTest().hwnd();
                                Expect(migratedHwnd != nullptr,
                                       "Section 18g-4: OnActivated(TRUE) migrates cleanly onto healthy activeRt18g and recreates FloatingBar");

                                // Persist Floating Bar position compares directly against on-disk plist (not stale cache).
                                {
                                    const std::filesystem::path loaderPlist18g =
                                        std::filesystem::path(KeyKeyEngineRuntime::ResolveDefaultUserDirectory(false)) /
                                        L"com.keykeywin.KeyKey.plist";
                                    const std::string loaderPlistUtf8 = KeyKeyEngineRuntime::WideToUtf8(loaderPlist18g.wstring());
                                    warmSvc->persistFloatingBarPositionForTest(120, 140);
                                    {
                                        // Simulate another process persisting (240, 260) while warmSvc cache stays at (120, 140).
                                        KeyKeyPlistWriter externalWriter(loaderPlistUtf8, true);
                                        externalWriter.setString("FloatingBarPosX", "240");
                                        externalWriter.setString("FloatingBarPosY", "260");
                                        Expect(externalWriter.write(),
                                               "Section 18g-4: External plist position update (240, 260) writes cleanly");
                                    }
                                    warmSvc->persistFloatingBarPositionForTest(120, 140);
                                    {
                                        KeyKeyPlistWriter verifyWriter(loaderPlistUtf8, true);
                                        Expect(verifyWriter.getString("FloatingBarPosX") == "120" &&
                                                   verifyWriter.getString("FloatingBarPosY") == "140",
                                               "Section 18g-4: persistFloatingBarPosition overwrites external (240, 260) with (120, 140) despite stale cached state");
                                    }
                                    std::error_code mtimeEc1;
                                    const auto savedWriteTime = std::filesystem::last_write_time(loaderPlist18g, mtimeEc1);
                                    Sleep(25);
                                    warmSvc->persistFloatingBarPositionForTest(120, 140);
                                    std::error_code mtimeEc2;
                                    const auto repeatWriteTime = std::filesystem::last_write_time(loaderPlist18g, mtimeEc2);
                                    Expect(!mtimeEc1 && !mtimeEc2 && savedWriteTime == repeatWriteTime,
                                           "Section 18g-4: Repeat persistFloatingBarPosition(120, 140) skips disk write when on-disk plist already matches");
                                }

                                // Second Win+Space away/back with retired g_hInstance + healthy activeRt18g keeps HWND warm!
                                warmSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE);
                                Expect(warmSvc->floatingBarWindowForTest().hwnd() == migratedHwnd,
                                       "Section 18g-4: Subsequent OnActivated(FALSE) on retired DLL with healthy dataDir preserves FloatingBar HWND warm");
                                warmSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, TRUE);
                                Expect(warmSvc->floatingBarWindowForTest().hwnd() == migratedHwnd,
                                       "Section 18g-4: Subsequent OnActivated(TRUE) reuses exact FloatingBar HWND with zero destroy/recreate");

                                // Signaling the active eviction event STILL tears down popups immediately.
                                if (hWarmEv) {
                                    SetEvent(hWarmEv);
                                }
                                warmSvc->OnActivated(CLSID_KeyKeyTextService, GUID_KeyKeyProfile, FALSE);
                                Expect(warmSvc->floatingBarWindowForTest().hwnd() == nullptr,
                                       "Section 18g-4: Active eviction event still destroys FloatingBar HWND immediately on OnActivated(FALSE)");

                                if (hWarmEv) {
                                    ResetEvent(hWarmEv);
                                }
                                warmSvc->Deactivate();
                                warmSvc->Release();
                                g_hInstance = savedInst18g;
                                if (hWarmEv) {
                                    CloseHandle(hWarmEv);
                                }
                                SetEnvironmentVariableW(L"KEYKEYWIN_EVICT_EVENT_NAME", nullptr);
                                std::filesystem::remove_all(oldRt18g, ec);
                            }

                            rt2.reset();
                            rt1.reset();
                            KeyKeyEngineRuntime::EvictSharedInstance();
                            FreeLibrary(hQuar18g);
                        }

                        SetEnvironmentVariableW(L"KEYKEYWIN_ACTIVE_RUNTIME_OVERRIDE", nullptr);
                        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
                        std::filesystem::remove_all(quarDir18g, ec);
                        std::filesystem::remove_all(activeRt18g, ec);
                    } else {
                        Expect(false, "Section 18g-3: Missing test DLL or KeyKeyLexicon.klm fixture");
                    }
                }
            }

            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", tempUser.wstring().c_str());
        }
    }

    // Section 19: Native Preferences arg->IPC mapping & direct WM_COPYDATA fast-forward (no child spawn)
    {
        Expect(MapPreferencesArgsToIpcCommand(L"") == "OPEN:GENERAL" &&
                   MapPreferencesArgsToIpcCommand(L"/phrases") == "OPEN:PHRASES" &&
                   MapPreferencesArgsToIpcCommand(L"/PHRASES") == "OPEN:PHRASES" &&
                   MapPreferencesArgsToIpcCommand(L"/generic") == "OPEN:GENERIC" &&
                   MapPreferencesArgsToIpcCommand(L"/snippets") == "OPEN:SNIPPETS" &&
                   MapPreferencesArgsToIpcCommand(L"/update") == "OPEN:UPDATE" &&
                   MapPreferencesArgsToIpcCommand(L"/install-cin-ui foo.cin").empty(),
               "Section 19: MapPreferencesArgsToIpcCommand maps whitelisted flags and ignores unknown flags");

        struct PrefIpcSinkState {
            std::vector<std::string> commands;
            int invalidCount = 0;
        };
        PrefIpcSinkState sinkState;
        const wchar_t* kSinkClass = L"KeyKeyTsfTests_PrefIpcSink";
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> LRESULT {
            if (msg == WM_NCCREATE) {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                return TRUE;
            }
            if (msg == WM_COPYDATA) {
                auto* st = reinterpret_cast<PrefIpcSinkState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
                if (st && cds && cds->dwData == kPreferencesIpcMagic && cds->lpData && cds->cbData > 0) {
                    st->commands.emplace_back(static_cast<const char*>(cds->lpData), cds->cbData);
                    return 1;
                }
                if (st) ++st->invalidCount;
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        };
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kSinkClass;
        ATOM clsAtom = RegisterClassExW(&wc);
        HWND sinkHwnd = nullptr;
        if (clsAtom != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            sinkHwnd = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                kSinkClass,
                L"",
                WS_POPUP,
                -32000, -32000, 1, 1,
                nullptr, nullptr, wc.hInstance, &sinkState);
        }
        Expect(sinkHwnd != nullptr, "Section 19: Created hidden top-level Preferences IPC sink HWND");
        if (sinkHwnd) {
            SetPropW(sinkHwnd, kPreferencesWindowPropTag, reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(1)));
            bool okGen = TryActivateExistingKeyKeyPreferences("OPEN:GENERAL");
            bool okPhr = TryActivateExistingKeyKeyPreferences("OPEN:PHRASES");
            bool okUpd = LaunchOrActivateKeyKeyPreferences(L"Z:\\nonexistent\\KeyKeyPreferences.exe", L"/update", L"Z:\\nonexistent");
            RemovePropW(sinkHwnd, kPreferencesWindowPropTag);
            DestroyWindow(sinkHwnd);
            Expect(okGen && okPhr && okUpd &&
                       sinkState.invalidCount == 0 &&
                       sinkState.commands.size() == 3 &&
                       sinkState.commands[0] == "OPEN:GENERAL" &&
                       sinkState.commands[1] == "OPEN:PHRASES" &&
                       sinkState.commands[2] == "OPEN:UPDATE",
                   "Section 19: Direct WM_COPYDATA fast-forward delivers exact UTF-8 payloads without spawning child process");
        }
        if (clsAtom != 0) {
            UnregisterClassW(kSinkClass, wc.hInstance);
        }

        // Verify 3500 ms same-argument pending-PID debounce & different-arg/expiry pass-through
        ResetPendingPreferencesLaunchForTest();
        FILETIME selfCreate = {}, selfExit = {}, selfKernel = {}, selfUser = {};
        Expect(GetProcessTimes(GetCurrentProcess(), &selfCreate, &selfExit, &selfKernel, &selfUser) != 0,
               "Section 19: Queried current process creation time for debounce test");
        const ULONGLONG baseTick = 100000;
        RecordPendingPreferencesLaunch(GetCurrentProcessId(), selfCreate, baseTick, L"/phrases");
        DWORD debouncedPid = 0;
        Expect(ShouldDebouncePendingPreferencesLaunch(L"/phrases", baseTick + 100, &debouncedPid) &&
                   debouncedPid == GetCurrentProcessId() &&
                   ShouldDebouncePendingPreferencesLaunch(L"/PHRASES", baseTick + 100, &debouncedPid) &&
                   debouncedPid == GetCurrentProcessId() &&
                   !ShouldDebouncePendingPreferencesLaunch(L"/update", baseTick + 100, &debouncedPid) &&
                   !ShouldDebouncePendingPreferencesLaunch(L"/phrases", baseTick + 4000, &debouncedPid),
               "Section 19: Pending-PID debounce suppresses same-arg within 3500 ms and passes through different-arg or expired launches");
        ResetPendingPreferencesLaunchForTest();
    }

    // Section 20: Strict TSF/Qt host (LINE Desktop) 4-phase OnTestKeyDown -> OnKeyDown CJ3 parity:
    // Native char synthesis runs ONLY when OnTestKeyDown returns eaten == FALSE; when OnTestKeyDown
    // returns TRUE, the host suppresses native characters and accepts only TSF edit-session commits.
    {
        KeyKeyEngineRuntime::EvictSharedInstance();
        std::filesystem::path lineUser = tempUser / "line_strict_tsf_cj3";
        std::filesystem::create_directories(lineUser, ec);
        {
            std::ofstream ofs(lineUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj-cin</string>\n"
                << "  <key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n"
                << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", lineUser.wstring().c_str());

        MockThreadMgr lineTm;
        auto* lineSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(lineSvc->ActivateEx(&lineTm, 91, 0)) && lineSvc->hasRuntimeForTest(),
               "Section 20: ActivateEx initializes runtime for strict LINE/Qt CJ3 TSF parity test");

        BYTE savedKeys[256] = {};
        GetKeyboardState(savedKeys);
        BYTE plainKeys[256] = {};
        SetKeyboardState(plainKeys);

        MockEditableTfContext lineCtx;
        lineCtx.backend.provideActiveView = true;
        lineCtx.backend.layoutRect = RECT{100, 100, 102, 124};

        std::wstring doc;
        bool anyMismatch = false;
        auto sendStrict = [&](WPARAM vk, bool shift = false, bool ctrl = false) -> BOOL {
            BYTE ks[256] = {};
            if (shift) ks[VK_SHIFT] = 0x80;
            if (ctrl) ks[VK_CONTROL] = 0x80;
            SetKeyboardState(ks);
            size_t before = lineCtx.backend.committedHistory.size();
            BOOL eatenTest = FALSE;
            BOOL eatenDown = FALSE;
            lineSvc->OnTestKeyDown(&lineCtx, vk, 0, &eatenTest);
            if (eatenTest) {
                lineSvc->OnKeyDown(&lineCtx, vk, 0, &eatenDown);
                if (!eatenDown) anyMismatch = true;
                for (size_t i = before; i < lineCtx.backend.committedHistory.size(); ++i) {
                    doc += lineCtx.backend.committedHistory[i];
                }
            } else if (!ctrl) {
                char ch = 0;
                if (KeyKeyEngineRuntime::PrintableAsciiFromVirtualKey(static_cast<UINT>(vk), shift, false, ch)) {
                    doc.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
                } else if (vk == VK_SPACE) {
                    doc.push_back(L' ');
                }
            }
            BOOL eatenTestUp = FALSE;
            lineSvc->OnTestKeyUp(&lineCtx, vk, 0, &eatenTestUp);
            if (eatenTestUp) {
                BOOL eatenUp = FALSE;
                lineSvc->OnKeyUp(&lineCtx, vk, 0, &eatenUp);
            }
            return eatenTest;
        };

        // 1. Half-Width CJ3 idle digits "2026" + Numpad "7" pass through with OnTestKeyDown eaten=FALSE
        BOOL e2 = sendStrict('2');
        BOOL e0 = sendStrict('0');
        BOOL e2b = sendStrict('2');
        BOOL e6 = sendStrict('6');
        BOOL eNp7 = sendStrict(VK_NUMPAD7);
        Expect(!e2 && !e0 && !e2b && !e6 && !eNp7 && doc == L"20267",
               "Section 20: Strict LINE host receives CJ3 idle digits '2026' and Numpad '7' via OnTestKeyDown=FALSE");

        // 2. CJ5 HK unhandled symbols "-=/@" pass through cleanly with OnTestKeyDown=FALSE
        doc.clear();
        lineSvc->selectInputMethodFromLangBar("Generic-cj5-hk-cin");
        BOOL em = sendStrict(VK_OEM_MINUS);
        BOOL eeq = sendStrict(VK_OEM_PLUS);
        BOOL esl = sendStrict(VK_OEM_2);
        BOOL eat = sendStrict('2', true);
        Expect(!em && !eeq && !esl && !eat && doc == L"-=/@",
               "Section 20: Strict LINE host receives idle unhandled '-=/@' via OnTestKeyDown=FALSE");

        // 3. Full-Width CJ3 commits "２０２６" via TSF edit session (OnTestKeyDown=TRUE, OnKeyDown=TRUE)
        doc.clear();
        lineSvc->selectInputMethodFromLangBar("Generic-cj-cin");
        lineSvc->engineSessionForTest()->setFullWidthMode(true);
        sendStrict('2');
        sendStrict('0');
        sendStrict('2');
        sendStrict('6');
        Expect(doc == L"\uFF12\uFF10\uFF12\uFF16",
               "Section 20: Strict LINE host receives Full-Width CJ3 '２０２６' via OnKeyDown commit");
        lineSvc->engineSessionForTest()->setFullWidthMode(false);

        // 4. Buffered 'a' (日, 2 entries: 日/曰) + top-row '3' preserves 日; Space opens modal [日, 曰],
        //    '1' commits 日 and opens AssociatedPhrase; unshifted '3' dismisses AssociatedPhrase inside
        //    OnTestKeyDown and returns eaten=FALSE so '3' lands in doc.
        doc.clear();
        sendStrict('A');
        BOOL eBuf3 = sendStrict('3');
        Expect(eBuf3 == TRUE && doc.empty() && lineCtx.backend.currentComposingText == L"\u65E5",
               "Section 20: CJ3 buffered 'a' + top-row '3' keeps 日 in strict LINE host");
        sendStrict(VK_SPACE);
        Expect(lineSvc->engineSessionForTest()->isCandidateVisible() && doc.empty(),
               "Section 20: CJ3 Space after 'a' opens modal [日, 曰] candidate popup");
        sendStrict('1');
        const bool assocOpened = lineSvc->engineSessionForTest()->isCandidateVisible();
        BOOL eAfterAssoc = sendStrict('3');
        Expect(doc == L"\u65E53" && eAfterAssoc == FALSE &&
               !lineSvc->engineSessionForTest()->isCandidateVisible() &&
               !lineSvc->candidateWindowMutableForTest().isVisible() &&
               assocOpened,
               "Section 20: AssociatedPhrase popup opens after 日, dismisses on OnTestKeyDown('3')=FALSE, and '3' lands in doc");

        // 5. Buffered 'a' (日) + VK_NUMPAD7 discards 日 and commits "7"
        doc.clear();
        sendStrict('A');
        sendStrict(VK_NUMPAD7);
        Expect(doc == L"7" && !lineSvc->engineSessionForTest()->isComposing(),
               "Section 20: CJ3 buffered 'a' + VK_NUMPAD7 discards 日 and commits '7' in strict LINE host");

        // 5b. SmartCantonese universal v1.0.9 parity: idle Half-Width '2' and VK_NUMPAD7 pass through
        //     (OnTestKeyDown=FALSE), Full-Width commits ２/７ (TRUE), idle Ctrl+? commits ？ (TRUE),
        //     and idle Ctrl+/ passes through (FALSE).
        lineSvc->selectInputMethodFromLangBar("SmartCantonese");
        doc.clear();
        BOOL eC2 = sendStrict('2');
        BOOL eCNp7 = sendStrict(VK_NUMPAD7);
        Expect(!eC2 && !eCNp7 && doc == L"27",
               "Section 20: SmartCantonese idle Half-Width '2' and VK_NUMPAD7 pass through (OnTestKeyDown=FALSE)");
        doc.clear();
        lineSvc->engineSessionForTest()->setFullWidthMode(true);
        BOOL eCFw2 = sendStrict('2');
        BOOL eCFwNp7 = sendStrict(VK_NUMPAD7);
        Expect(eCFw2 == TRUE && eCFwNp7 == TRUE && doc == L"\uFF12\uFF17",
               "Section 20: SmartCantonese idle Full-Width '2' and VK_NUMPAD7 commit ２/７ (OnTestKeyDown=TRUE)");
        lineSvc->engineSessionForTest()->setFullWidthMode(false);
        doc.clear();
        BOOL eCtrlQ = sendStrict(VK_OEM_2, true, true);
        BOOL eCtrlSlash = sendStrict(VK_OEM_2, false, true);
        Expect(eCtrlQ == TRUE && eCtrlSlash == FALSE && doc == L"\uFF1F",
               "Section 20: SmartCantonese idle Ctrl+? commits ？ (TRUE) while Ctrl+/ passes through (FALSE)");

        // 6. Universal CJ3 strict-host invariant: zero OnTestKeyDown=TRUE / OnKeyDown=FALSE mismatches
        Expect(!anyMismatch,
               "Section 20: Zero OnTestKeyDown=TRUE / OnKeyDown=FALSE mismatches in strict LINE host");

        SetKeyboardState(savedKeys);
        lineSvc->Deactivate();
        lineSvc->Release();
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // Section 21: v1.0.11 Issue #5 regression test (Win11 multi-UI-thread Notepad startup hang).
    // Thread A owns a top-level frame HWND and blocks without pumping messages while Thread B
    // runs ActivateEx / OnActivated / OnSetFocus with ShouldShowFloatingBar=true and
    // InitialInputMode=Chinese targeting a cross-thread WS_CHILD of Thread A's frame.
    {
        KeyKeyEngineRuntime::EvictSharedInstance();
        std::filesystem::path npUser = tempUser / "notepad_v1011_multithread_hang";
        std::filesystem::create_directories(npUser, ec);
        {
            std::ofstream ofs(npUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>ShouldShowFloatingBar</key><true/>\n"
                << "  <key>InitialInputMode</key><string>Chinese</string>\n"
                << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", npUser.wstring().c_str());

        HANDLE evFrameReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE evBlockNow = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE evFrameBlocked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE evReleaseFrame = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE evAllDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);

        std::atomic<HWND> frameOnA{nullptr};
        bool normFrameNull = false;
        bool normChildNull = false;
        bool normSameThreadOk = false;
        bool childCreated = false;
        bool actOk = false;
        bool barCreatedUnowned = false;
        bool deferredAfterAct = false;
        bool initialChinese = false;
        bool onActivatedOk = false;
        bool revealedOnTimer = false;
        bool onSetFocusOk = false;
        double elapsedMs = 99999.0;

        auto pumpUntilEvent = [](HANDLE ev, DWORD timeoutMs) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            for (;;) {
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline) break;
                const DWORD rem = static_cast<DWORD>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
                DWORD wr = MsgWaitForMultipleObjects(1, &ev, FALSE, rem, QS_ALLINPUT);
                if (wr == WAIT_OBJECT_0 || wr == WAIT_TIMEOUT || wr == WAIT_FAILED) {
                    break;
                }
                MSG msg = {};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
        };

        std::thread threadA([&]() {
            HWND hFrame = CreateWindowExW(
                WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                L"STATIC",
                L"KeyKeyTestNotepadFrameA",
                WS_POPUP,
                -32000, -32000, 320, 200,
                nullptr, nullptr, g_hInstance, nullptr);
            frameOnA.store(hFrame, std::memory_order_release);
            SetEvent(evFrameReady);
            pumpUntilEvent(evBlockNow, 5000);
            SetEvent(evFrameBlocked);
            // Simulate a blocked WinUI 3 host UI thread not pumping messages during TSF activation.
            WaitForSingleObject(evReleaseFrame, 5000);
            pumpUntilEvent(evAllDone, 5000);
            if (hFrame && IsWindow(hFrame)) {
                DestroyWindow(hFrame);
            }
        });

        std::thread threadB([&]() {
            HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            HWND hChildOnB = nullptr;
            if (WaitForSingleObject(evFrameReady, 5000) == WAIT_OBJECT_0) {
                HWND hFrame = frameOnA.load(std::memory_order_acquire);
                if (hFrame) {
                    hChildOnB = CreateWindowExW(
                        0,
                        L"STATIC",
                        L"KeyKeyTestNotepadInputSiteB",
                        WS_CHILD | WS_VISIBLE,
                        0, 0, 120, 40,
                        hFrame, nullptr, g_hInstance, nullptr);
                    childCreated = (hChildOnB != nullptr);
                }
                SetEvent(evBlockNow);
                if (WaitForSingleObject(evFrameBlocked, 5000) == WAIT_OBJECT_0 && hFrame && hChildOnB) {
                    normFrameNull = (NormalizePopupOwnerHwnd(hFrame) == nullptr);
                    normChildNull = (NormalizePopupOwnerHwnd(hChildOnB) == nullptr);

                    HWND sameFrame = CreateWindowExW(
                        WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                        L"STATIC",
                        L"KeyKeyTestSameThreadFrameB",
                        WS_POPUP,
                        -32000, -32000, 100, 60,
                        nullptr, nullptr, g_hInstance, nullptr);
                    HWND sameChild = sameFrame ? CreateWindowExW(
                        0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                        0, 0, 40, 20, sameFrame, nullptr, g_hInstance, nullptr) : nullptr;
                    normSameThreadOk = (sameFrame != nullptr && sameChild != nullptr &&
                                        NormalizePopupOwnerHwnd(sameChild) == sameFrame);

                    // Warm the shared runtime once before timing TSF activation so we measure
                    // window-manager/activation responsiveness rather than cold lexicon mmap.
                    (void)KeyKeyEngineRuntime::SharedInstance(g_hInstance);

                    MockThreadMgr npTm;
                    MockEditableTfContext npCtx;
                    npCtx.backend.provideActiveView = true;
                    npCtx.backend.viewHwnd = hChildOnB;
                    npCtx.backend.layoutRect = RECT{120, 120, 122, 144};
                    MockSingleContextDocMgr npDoc(&npCtx);
                    npTm.focusedDocMgr = &npDoc;

                    auto* npSvc = new KeyKeyTextService();
                    const auto t0 = std::chrono::steady_clock::now();
                    HRESULT hrAct = npSvc->ActivateEx(&npTm, 95, 0);
                    actOk = SUCCEEDED(hrAct) && npSvc->hasRuntimeForTest();
                    if (actOk) {
                        auto& bar = npSvc->floatingBarWindowMutableForTest();
                        bar.setForegroundOverrideForTest(0);
                        HWND barHwnd = bar.hwnd();
                        barCreatedUnowned = (barHwnd != nullptr && GetWindow(barHwnd, GW_OWNER) == nullptr);
                        deferredAfterAct = (!bar.isVisible() && bar.isDeferredShowPendingForTest());
                        initialChinese = !bar.state().isAlphanumeric;

                        onActivatedOk = SUCCEEDED(npSvc->OnActivated(
                            CLSID_KeyKeyTextService, GUID_KeyKeyProfile, TRUE));

                        if (barHwnd && deferredAfterAct) {
                            bar.setForegroundOverrideForTest(1);
                            SendMessageW(barHwnd, WM_TIMER, FloatingBarWindow::deferredShowTimerIdForTest(), 0);
                            revealedOnTimer = (bar.isVisible() && !bar.isDeferredShowPendingForTest());
                        }

                        onSetFocusOk = SUCCEEDED(npSvc->OnSetFocus(&npDoc, nullptr));
                        bar.hide();
                    }
                    const auto t1 = std::chrono::steady_clock::now();
                    elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

                    npSvc->OnSetFocus(nullptr, &npDoc);
                    npSvc->Deactivate();
                    npSvc->Release();
                    if (sameFrame && IsWindow(sameFrame)) {
                        DestroyWindow(sameFrame);
                    }
                }
            }
            SetEvent(evBlockNow);
            SetEvent(evReleaseFrame);
            if (hChildOnB && IsWindow(hChildOnB)) {
                DestroyWindow(hChildOnB);
            }
            SetEvent(evAllDone);
            if (SUCCEEDED(hrCo)) {
                CoUninitialize();
            }
        });

        threadB.join();
        threadA.join();
        if (evFrameReady) CloseHandle(evFrameReady);
        if (evBlockNow) CloseHandle(evBlockNow);
        if (evFrameBlocked) CloseHandle(evFrameBlocked);
        if (evReleaseFrame) CloseHandle(evReleaseFrame);
        if (evAllDone) CloseHandle(evAllDone);

        std::cout << "  [Section 21] Blocked cross-thread frame ActivateEx+OnActivated+OnSetFocus elapsed="
                  << elapsedMs << " ms" << std::endl;
        Expect(childCreated && normFrameNull && normChildNull && normSameThreadOk,
               "Section 21: NormalizePopupOwnerHwnd rejects cross-thread same-PID frame/child and keeps same-thread GA_ROOT");
        Expect(actOk && barCreatedUnowned && deferredAfterAct && initialChinese,
               "Section 21: ActivateEx with floating bar ON + Chinese creates unowned FloatingBar and defers reveal");
        Expect(onActivatedOk && revealedOnTimer && onSetFocusOk && elapsedMs < 200.0,
               "Section 21: ActivateEx/OnActivated/OnSetFocus complete without deadlock (<200ms) while frame thread is blocked and timer reveals bar");

        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 22. SmartCantonese preedit header in CandidateWindow (Horizontal Light & Vertical Dark WIC PNGs)
    //     and UiHostProtocol v2 (`kUiHostProtocolVersion == 2u`) round-trip of `headerText`.
    {
        Expect(kUiHostProtocolVersion == 2u, "Section 22: kUiHostProtocolVersion is bumped to 2");
        CandidateWindowData wireIn;
        wireIn.candidates = {L"\u6478", L"\u9B54", L"\u78E8", L"\u6469", L"\u9EBC"};
        wireIn.selectionKeys = {L'1', L'2', L'3', L'4', L'5'};
        wireIn.highlightedIndex = 1;
        wireIn.currentPage = 0;
        wireIn.pageCount = 2;
        wireIn.horizontal = true;
        wireIn.fontSizePt = 14;
        wireIn.themeMode = "Light";
        wireIn.headerText = L"\u5947 mo";

        UiHostWireWriter writer(UiHostCommand::UpdateCandidate);
        writer.writeCandidateData(wireIn);
        Expect(writer.ok(), "Section 22: UiHostWireWriter encoded CandidateWindowData with headerText");
        UiHostWireReader reader(writer.bytes().data(), writer.bytes().size());
        UiHostCommand outCmd = UiHostCommand::HideAll;
        CandidateWindowData wireOut;
        Expect(reader.readHeader(outCmd) && outCmd == UiHostCommand::UpdateCandidate &&
               reader.readCandidateData(wireOut) && wireOut.headerText == L"\u5947 mo" &&
               wireOut.candidates == wireIn.candidates && wireOut.highlightedIndex == 1,
               "Section 22: UiHostProtocol v2 round-trips CandidateWindowData.headerText cleanly");

        // Backward compatibility: legacy v1 UpdateCandidate payload (no trailing headerText, followed by
        // RECT caretRect + bool useInputBufAnchor as parsed at KeyKeyUIHost.cpp:577) succeeds with empty
        // headerText; unsupported versions 0 and 3 are rejected.
        CandidateWindowData wireV1In = wireIn;
        wireV1In.headerText.clear();
        UiHostWireWriter writerV1Base(UiHostCommand::UpdateCandidate);
        writerV1Base.writeCandidateData(wireV1In);
        const size_t candEndV2 = writerV1Base.bytes().size();
        const RECT rcV1In = {100, 200, 120, 224};
        writerV1Base.writeRect(rcV1In);
        writerV1Base.writeBool(true);
        std::vector<uint8_t> v1Bytes = writerV1Base.bytes();
        Expect(candEndV2 > 16 && v1Bytes.size() == candEndV2 + sizeof(RECT) + 1,
               "Section 22: v1 base payload has expected length");
        if (candEndV2 > 16 && v1Bytes.size() == candEndV2 + sizeof(RECT) + 1) {
            uint32_t v1Ver = 1u;
            std::memcpy(v1Bytes.data() + 4, &v1Ver, sizeof(v1Ver));
            // Strip v2 trailing empty headerText length right before RECT + bool tail
            v1Bytes.erase(v1Bytes.begin() + static_cast<std::ptrdiff_t>(candEndV2 - sizeof(uint32_t)),
                          v1Bytes.begin() + static_cast<std::ptrdiff_t>(candEndV2));
            UiHostWireReader readerV1(v1Bytes.data(), v1Bytes.size());
            UiHostCommand cmdV1 = UiHostCommand::HideAll;
            CandidateWindowData wireV1Out;
            wireV1Out.headerText = L"stale";
            RECT rcV1Out = {};
            bool useBufV1Out = false;
            Expect(readerV1.readHeader(cmdV1) && cmdV1 == UiHostCommand::UpdateCandidate &&
                   readerV1.readCandidateData(wireV1Out) && wireV1Out.headerText.empty() &&
                   wireV1Out.candidates == wireV1In.candidates && wireV1Out.highlightedIndex == 1 &&
                   readerV1.readRect(rcV1Out) && rcV1Out.left == 100 && rcV1Out.top == 200 &&
                   rcV1Out.right == 120 && rcV1Out.bottom == 224 &&
                   readerV1.readBool(useBufV1Out) && useBufV1Out,
                   "Section 22: UiHostProtocol v1 UpdateCandidate payload (with trailing RECT+bool) accepted with headerText cleared");

            for (uint32_t badVer : {0u, 3u}) {
                std::vector<uint8_t> badBytes = v1Bytes;
                std::memcpy(badBytes.data() + 4, &badVer, sizeof(badVer));
                UiHostWireReader badReader(badBytes.data(), badBytes.size());
                UiHostCommand badCmd = UiHostCommand::HideAll;
                Expect(!badReader.readHeader(badCmd),
                       "Section 22: UiHostProtocol rejects unsupported version " + std::to_string(badVer));
            }
        }

        IWICImagingFactory* wic = nullptr;
        ID2D1Factory* d2d = nullptr;
        HRESULT hrWic = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_IWICImagingFactory, reinterpret_cast<void**>(&wic));
        HRESULT hrD2d = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
        Expect(SUCCEEDED(hrWic) && wic != nullptr && SUCCEEDED(hrD2d) && d2d != nullptr,
               "Section 22: WIC and Direct2D factories initialized for header render audit");

        std::filesystem::path hdrDir = tempUser / "header_audit";
        std::filesystem::create_directories(hdrDir, ec);
        std::filesystem::path exportDir;
        wchar_t envBuf[MAX_PATH * 2] = {};
        DWORD envLen = GetEnvironmentVariableW(L"KEYKEYWIN_HEADER_PNG_DIR", envBuf, MAX_PATH * 2);
        if (envLen > 0 && envLen < MAX_PATH * 2) {
            exportDir = std::filesystem::path(envBuf);
            std::filesystem::create_directories(exportDir, ec);
        }

        if (wic && d2d) {
            auto auditHeaderMode = [&](bool horizontal, const std::string& theme, const std::string& filename) {
                CandidateWindowData d = wireIn;
                d.horizontal = horizontal;
                d.themeMode = theme;
                CandidateWindow cw;
                int w = 0, h = 0;
                cw.configureForRenderAudit(d, 144, ScaleByDpi(1200, 144), w, h);
                RECT hr = cw.headerRect();
                const auto& items = cw.itemRects();
                Expect(hr.bottom > hr.top && !items.empty() && hr.bottom < items[0].top,
                       "Section 22: " + filename + " headerRect sits strictly above itemRects[0]");
                std::filesystem::path pngPath = hdrDir / filename;
                bool ok = RenderD2DCallbackToPng(wic, d2d, w, h, pngPath, [&](ID2D1RenderTarget* rt) {
                    cw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), 144, true);
                });
                std::error_code szEc;
                Expect(ok && std::filesystem::exists(pngPath) && std::filesystem::file_size(pngPath, szEc) > 0,
                       "Section 22: Rendered non-empty " + filename);
                if (ok && !exportDir.empty()) {
                    std::filesystem::copy_file(pngPath, exportDir / filename,
                                               std::filesystem::copy_options::overwrite_existing, szEc);
                }
            };
            auditHeaderMode(true, "Light", "cand_header_horiz_light.png");
            auditHeaderMode(false, "Dark", "cand_header_vert_dark.png");

            CandidateWindowData noHdr = wireIn;
            noHdr.headerText.clear();
            CandidateWindow cwEmpty;
            int ew = 0, eh = 0;
            cwEmpty.configureForRenderAudit(noHdr, 144, ScaleByDpi(1200, 144), ew, eh);
            Expect(cwEmpty.headerRect().bottom == cwEmpty.headerRect().top,
                   "Section 22: Empty headerText leaves headerRect empty (zero pixel change for other IMs)");
        }
        if (d2d) d2d->Release();
        if (wic) wic->Release();
    }

    // 23. Issue #15 Bug #1: Excel direct-cell 1st-keystroke TSF composition promotion & trailing-preedit
    //     adoption against real Windows 11 msctf.dll contexts (Variants A, B, C + multi-key & password negative controls).
    {
        std::filesystem::path excelUser = tempUser / "excel_firstkey_v1018";
        std::filesystem::create_directories(excelUser, ec);
        {
            std::ofstream plist(excelUser / "com.keykeywin.KeyKey.plist", std::ios::binary);
            plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  << "<plist version=\"1.0\"><dict>\n"
                  << "  <key>PrimaryInputMethod</key><string>SmartMandarin</string>\n"
                  << "  <key>ShouldShowFloatingBar</key><string>false</string>\n"
                  << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", excelUser.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        BYTE savedKeys23[256] = {};
        GetKeyboardState(savedKeys23);
        BYTE cleanKeys23[256] = {};
        SetKeyboardState(cleanKeys23);

        ITfThreadMgr* excelTm = nullptr;
        HRESULT hrExcelTm = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_ITfThreadMgr, reinterpret_cast<void**>(&excelTm));
        Expect(SUCCEEDED(hrExcelTm) && excelTm != nullptr,
               "Section 23: Real Windows 11 CLSID_TF_ThreadMgr instantiated for Excel promotion tests");
        if (excelTm) {
            TfClientId excelTid = TF_CLIENTID_NULL;
            HRESULT hrAct = ActivateRealThreadMgrHermetic(excelTm, &excelTid);
            Expect(SUCCEEDED(hrAct) && excelTid != TF_CLIENTID_NULL,
                   "Section 23: Real ITfThreadMgr::Activate succeeded");
            if (SUCCEEDED(hrAct)) {
                auto* adaptedTm = new RealMsctfThreadMgrAdapter(excelTm);
                auto* svc23 = new KeyKeyTextService();
                HRESULT hrTip = svc23->ActivateEx(adaptedTm, excelTid, 0);
                Expect(SUCCEEDED(hrTip), "Section 23: KeyKeyTextService::ActivateEx succeeded");

                auto createRealDoc = [&](ITfDocumentMgr*& outDoc, ITfContext*& outCtx, const std::wstring& seedText) -> bool {
                    TfEditCookie dummyEc = TF_INVALID_EDIT_COOKIE;
                    if (FAILED(excelTm->CreateDocumentMgr(&outDoc)) || !outDoc) return false;
                    if (FAILED(outDoc->CreateContext(excelTid, 0, nullptr, &outCtx, &dummyEc)) || !outCtx) return false;
                    if (FAILED(outDoc->Push(outCtx))) return false;
                    auto* es = new (std::nothrow) KeyKeyEditSession([outCtx, seedText](TfEditCookie ec) -> HRESULT {
                        ITfRange* startR = nullptr;
                        HRESULT hr = outCtx->GetStart(ec, &startR);
                        if (FAILED(hr) || !startR) return FAILED(hr) ? hr : E_FAIL;
                        if (!seedText.empty()) {
                            hr = startR->SetText(ec, 0, seedText.c_str(), static_cast<LONG>(seedText.size()));
                            if (SUCCEEDED(hr)) {
                                startR->Collapse(ec, TF_ANCHOR_END);
                            }
                        }
                        if (SUCCEEDED(hr)) {
                            TF_SELECTION sel = {};
                            sel.range = startR;
                            sel.style.ase = TF_AE_NONE;
                            sel.style.fInterimChar = FALSE;
                            hr = outCtx->SetSelection(ec, 1, &sel);
                        }
                        startR->Release();
                        return hr;
                    });
                    if (!es) return false;
                    HRESULT hrSess = S_OK;
                    HRESULT hrReq = outCtx->RequestEditSession(excelTid, es, TF_ES_SYNC | TF_ES_READWRITE, &hrSess);
                    es->Release();
                    return SUCCEEDED(hrReq) && SUCCEEDED(hrSess);
                };

                auto readDocText = [&](ITfContext* ctx) -> std::wstring {
                    std::wstring out;
                    if (!ctx) return out;
                    auto* es = new (std::nothrow) KeyKeyEditSession([ctx, &out](TfEditCookie ec) -> HRESULT {
                        ITfRange* sR = nullptr;
                        ITfRange* eR = nullptr;
                        if (FAILED(ctx->GetStart(ec, &sR)) || !sR) return E_FAIL;
                        if (FAILED(ctx->GetEnd(ec, &eR)) || !eR) { sR->Release(); return E_FAIL; }
                        sR->ShiftEndToRange(ec, eR, TF_ANCHOR_END);
                        WCHAR buf[256] = {};
                        ULONG cch = 0;
                        HRESULT hr = sR->GetText(ec, 0, buf, ARRAYSIZE(buf) - 1, &cch);
                        if (SUCCEEDED(hr) && cch > 0) out.assign(buf, cch);
                        eR->Release();
                        sR->Release();
                        return hr;
                    });
                    if (es) {
                        HRESULT hrSess = S_OK;
                        ctx->RequestEditSession(excelTid, es, TF_ES_SYNC | TF_ES_READ, &hrSess);
                        es->Release();
                    }
                    return out;
                };

                auto hostTerminateCompositions = [&](ITfContext* ctx) {
                    bool terminatedViaHost = false;
                    ITfContextOwnerCompositionServices* compSvc = nullptr;
                    if (ctx && SUCCEEDED(ctx->QueryInterface(IID_ITfContextOwnerCompositionServices,
                                                             reinterpret_cast<void**>(&compSvc))) && compSvc) {
                        terminatedViaHost = SUCCEEDED(compSvc->TerminateComposition(nullptr)) &&
                                            !svc23->hasActiveCompositionForTest();
                        compSvc->Release();
                    }
                    if (!terminatedViaHost) {
                        svc23->OnCompositionTerminated(1, nullptr);
                    }
                };

                auto sendKey = [&](ITfContext* ctx, UINT vk) {
                    BOOL eaten = FALSE;
                    svc23->OnTestKeyDown(ctx, vk, 0, &eaten);
                    if (eaten) {
                        svc23->OnKeyDown(ctx, vk, 0, &eaten);
                    }
                };

                if (SUCCEEDED(hrTip)) {
                    HWND excelMainHwnd = CreateWindowExW(
                        0, L"STATIC", L"MockXLMAIN", WS_POPUP, 0, 0, 400, 300,
                        nullptr, nullptr, g_hInstance, nullptr);
                    HWND excel7GridHwnd = excelMainHwnd
                        ? CreateWindowExW(0, L"STATIC", L"MockEXCEL7", WS_CHILD, 0, 0, 400, 300,
                                          excelMainHwnd, nullptr, g_hInstance, nullptr)
                        : nullptr;
                    HWND excel6CellHwnd = excelMainHwnd
                        ? CreateWindowExW(0, L"STATIC", L"MockEXCEL6", WS_CHILD, 10, 10, 120, 24,
                                          excelMainHwnd, nullptr, g_hInstance, nullptr)
                        : nullptr;
                    HWND foreignTopHwnd = CreateWindowExW(
                        0, L"STATIC", L"MockOtherTop", WS_POPUP, 500, 0, 300, 200,
                        nullptr, nullptr, g_hInstance, nullptr);
                    const bool hwndsReady =
                        excelMainHwnd != nullptr &&
                        excel7GridHwnd != nullptr &&
                        excel6CellHwnd != nullptr &&
                        foreignTopHwnd != nullptr &&
                        GetAncestor(excel7GridHwnd, GA_ROOT) == excelMainHwnd &&
                        GetAncestor(excel6CellHwnd, GA_ROOT) == excelMainHwnd &&
                        GetAncestor(foreignTopHwnd, GA_ROOT) == foreignTopHwnd;
                    Expect(hwndsReady,
                           "Section 23: Created real Win32 XLMAIN frame, distinct EXCEL7/EXCEL6 child HWNDs, and foreign top-level HWND");

                    class HwndContextView final : public ITfContextView {
                    public:
                        explicit HwndContextView(HWND hwnd) : m_hwnd(hwnd) {}
                        STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                            if (!ppv) return E_INVALIDARG;
                            if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContextView)) {
                                *ppv = static_cast<ITfContextView*>(this);
                                AddRef();
                                return S_OK;
                            }
                            *ppv = nullptr;
                            return E_NOINTERFACE;
                        }
                        STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
                        STDMETHODIMP_(ULONG) Release() override {
                            LONG c = InterlockedDecrement(&m_ref);
                            if (c == 0) delete this;
                            return static_cast<ULONG>(c);
                        }
                        STDMETHODIMP GetRangeFromPoint(TfEditCookie, const POINT*, DWORD, ITfRange**) override { return E_NOTIMPL; }
                        STDMETHODIMP GetTextExt(TfEditCookie, ITfRange*, RECT*, BOOL*) override { return E_NOTIMPL; }
                        STDMETHODIMP GetScreenExt(RECT*) override { return E_NOTIMPL; }
                        STDMETHODIMP GetWnd(HWND* phwnd) override {
                            if (!phwnd) return E_INVALIDARG;
                            *phwnd = m_hwnd;
                            return S_OK;
                        }
                    private:
                        volatile LONG m_ref = 1;
                        HWND m_hwnd = nullptr;
                    };

                    class RealMsctfHwndContextAdapter final : public ITfContext, public ITfContextComposition {
                    public:
                        RealMsctfHwndContextAdapter(ITfContext* inner, HWND viewHwnd, bool rejectStartCompNullOk)
                            : m_inner(inner), m_viewHwnd(viewHwnd), m_rejectStartCompNullOk(rejectStartCompNullOk) {
                            if (m_inner) m_inner->AddRef();
                        }
                        ~RealMsctfHwndContextAdapter() {
                            if (m_inner) m_inner->Release();
                        }
                        STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                            if (!ppv) return E_INVALIDARG;
                            if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContext)) {
                                *ppv = static_cast<ITfContext*>(this);
                                AddRef();
                                return S_OK;
                            }
                            if (m_rejectStartCompNullOk && IsEqualIID(riid, IID_ITfContextComposition)) {
                                *ppv = static_cast<ITfContextComposition*>(this);
                                AddRef();
                                return S_OK;
                            }
                            return m_inner ? m_inner->QueryInterface(riid, ppv) : E_NOINTERFACE;
                        }
                        STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
                        STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }

                        STDMETHODIMP RequestEditSession(TfClientId tid, ITfEditSession* pes, DWORD dwFlags, HRESULT* phr) override {
                            return m_inner->RequestEditSession(tid, pes, dwFlags, phr);
                        }
                        STDMETHODIMP InWriteSession(TfClientId tid, BOOL* pf) override { return m_inner->InWriteSession(tid, pf); }
                        STDMETHODIMP GetSelection(TfEditCookie ec, ULONG idx, ULONG cnt, TF_SELECTION* pSel, ULONG* pc) override {
                            return m_inner->GetSelection(ec, idx, cnt, pSel, pc);
                        }
                        STDMETHODIMP SetSelection(TfEditCookie ec, ULONG cnt, const TF_SELECTION* pSel) override {
                            return m_inner->SetSelection(ec, cnt, pSel);
                        }
                        STDMETHODIMP GetStart(TfEditCookie ec, ITfRange** pp) override { return m_inner->GetStart(ec, pp); }
                        STDMETHODIMP GetEnd(TfEditCookie ec, ITfRange** pp) override { return m_inner->GetEnd(ec, pp); }
                        STDMETHODIMP GetActiveView(ITfContextView** pp) override {
                            if (!pp) return E_INVALIDARG;
                            *pp = new HwndContextView(m_viewHwnd);
                            return S_OK;
                        }
                        STDMETHODIMP EnumViews(IEnumTfContextViews** pp) override { return m_inner->EnumViews(pp); }
                        STDMETHODIMP GetStatus(TF_STATUS* pdcs) override { return m_inner->GetStatus(pdcs); }
                        STDMETHODIMP GetProperty(REFGUID g, ITfProperty** pp) override { return m_inner->GetProperty(g, pp); }
                        STDMETHODIMP GetAppProperty(REFGUID g, ITfReadOnlyProperty** pp) override { return m_inner->GetAppProperty(g, pp); }
                        STDMETHODIMP TrackProperties(const GUID** p1, ULONG c1, const GUID** p2, ULONG c2, ITfReadOnlyProperty** pp) override {
                            return m_inner->TrackProperties(p1, c1, p2, c2, pp);
                        }
                        STDMETHODIMP EnumProperties(IEnumTfProperties** pp) override { return m_inner->EnumProperties(pp); }
                        STDMETHODIMP GetDocumentMgr(ITfDocumentMgr** pp) override { return m_inner->GetDocumentMgr(pp); }
                        STDMETHODIMP CreateRangeBackup(TfEditCookie ec, ITfRange* r, ITfRangeBackup** pp) override {
                            return m_inner->CreateRangeBackup(ec, r, pp);
                        }

                        STDMETHODIMP StartComposition(TfEditCookie, ITfRange*, ITfCompositionSink*, ITfComposition** ppComp) override {
                            if (!ppComp) return E_INVALIDARG;
                            *ppComp = nullptr;
                            return S_OK;
                        }
                        STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
                        STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
                        STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override { return E_NOTIMPL; }
                    private:
                        volatile LONG m_ref = 1;
                        ITfContext* m_inner = nullptr;
                        HWND m_viewHwnd = nullptr;
                        bool m_rejectStartCompNullOk = false;
                    };

                    struct BoundRealDoc {
                        ITfDocumentMgr* rawDoc = nullptr;
                        ITfContext* rawCtx = nullptr;
                        std::unique_ptr<RealMsctfHwndContextAdapter> adapter;
                        std::unique_ptr<MockSingleContextDocMgr> doc;

                        ITfContext* ctx() const { return adapter.get(); }
                        ITfDocumentMgr* docMgr() const { return doc.get(); }

                        void teardown(KeyKeyTextService* svc) {
                            if (svc && doc) {
                                svc->OnSetFocus(nullptr, doc.get());
                            }
                            doc.reset();
                            adapter.reset();
                            if (rawDoc) {
                                rawDoc->Pop(TF_POPF_ALL);
                            }
                            if (rawCtx) {
                                rawCtx->Release();
                                rawCtx = nullptr;
                            }
                            if (rawDoc) {
                                rawDoc->Release();
                                rawDoc = nullptr;
                            }
                        }
                    };

                    auto createBoundDoc = [&](BoundRealDoc& out, HWND viewHwnd, const std::wstring& seedText,
                                              bool rejectStartComp = false) -> bool {
                        if (!createRealDoc(out.rawDoc, out.rawCtx, seedText)) {
                            return false;
                        }
                        out.adapter = std::make_unique<RealMsctfHwndContextAdapter>(out.rawCtx, viewHwnd, rejectStartComp);
                        out.doc = std::make_unique<MockSingleContextDocMgr>(out.adapter.get());
                        return true;
                    };

                    // 23a. Variant A: EXCEL7 grid 1st key 'S' (ㄋ) -> EXCEL6 in-cell pre-seeded with L"ㄋ" (same GA_ROOT XLMAIN)
                    {
                        BoundRealDoc gridA, cellA;
                        const bool readyA = hwndsReady &&
                                            createBoundDoc(gridA, excel7GridHwnd, L"") &&
                                            createBoundDoc(cellA, excel6CellHwnd, L"\u310B");
                        Expect(readyA, "Section 23a: Created EXCEL7/EXCEL6 real msctf.dll fixtures under XLMAIN");
                        if (readyA) {
                            svc23->OnSetFocus(gridA.docMgr(), nullptr);
                            sendKey(gridA.ctx(), 'S');
                            Expect(svc23->hasActiveCompositionForTest() && readDocText(gridA.rawCtx) == L"\u310B",
                                   "Section 23a: Grid context starts 1st-keystroke composition ㄋ");
                            svc23->OnSetFocus(cellA.docMgr(), gridA.docMgr());
                            Expect(svc23->hasActiveCompositionForTest() &&
                                   svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(cellA.rawCtx) == L"\u310B",
                                   "Section 23a: Same-GA_ROOT promotion adopts existing ㄋ in in-cell editor without duplicating ㄋㄋ");
                            sendKey(cellA.ctx(), 'U');
                            sendKey(cellA.ctx(), '3');
                            sendKey(cellA.ctx(), VK_RETURN);
                            Expect(readDocText(cellA.rawCtx) == L"\u4F60",
                                   "Section 23a: Completing su3+Enter in promoted in-cell editor produces exact 你 (no stranded ㄋ)");
                        }
                        cellA.teardown(svc23);
                        gridA.teardown(svc23);
                    }

                    // 23b. Variant B: EXCEL7 grid 'S' -> host TerminateComposition -> OnSetFocus onto empty EXCEL6 in-cell ctx
                    {
                        BoundRealDoc gridB, cellB;
                        const bool readyB = hwndsReady &&
                                            createBoundDoc(gridB, excel7GridHwnd, L"") &&
                                            createBoundDoc(cellB, excel6CellHwnd, L"");
                        Expect(readyB, "Section 23b: Created EXCEL7/EXCEL6 real msctf.dll empty-target fixtures");
                        if (readyB) {
                            svc23->OnSetFocus(gridB.docMgr(), nullptr);
                            sendKey(gridB.ctx(), 'S');
                            hostTerminateCompositions(gridB.rawCtx);
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   svc23->engineSessionForTest()->isComposing(),
                                   "Section 23b: Host OnCompositionTerminated after 1st keystroke preserves engine preedit");
                            svc23->OnSetFocus(cellB.docMgr(), gridB.docMgr());
                            Expect(svc23->hasActiveCompositionForTest() && readDocText(cellB.rawCtx) == L"\u310B",
                                   "Section 23b: OnSetFocus onto empty EXCEL6 editor replays ㄋ into live composition");
                            sendKey(cellB.ctx(), 'U');
                            sendKey(cellB.ctx(), '3');
                            sendKey(cellB.ctx(), VK_RETURN);
                            Expect(readDocText(cellB.rawCtx) == L"\u4F60",
                                   "Section 23b: Completing su3+Enter after terminated grid promotion produces exact 你");
                        }
                        cellB.teardown(svc23);
                        gridB.teardown(svc23);
                    }

                    // 23c. Variant C: Same-context host TerminateComposition leaving ㄋ -> 2nd keystroke adopts ㄋ (and Esc erases it),
                    //      plus commit-after-cleared-termination guard (adoption cleared after fallback InsertTextAtSelection).
                    {
                        BoundRealDoc sameC;
                        const bool readyC = hwndsReady && createBoundDoc(sameC, excel7GridHwnd, L"");
                        Expect(readyC, "Section 23c: Created real msctf.dll same-context fixture");
                        if (readyC) {
                            svc23->OnSetFocus(sameC.docMgr(), nullptr);
                            sendKey(sameC.ctx(), 'S');
                            hostTerminateCompositions(sameC.rawCtx);
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(sameC.rawCtx) == L"\u310B",
                                   "Section 23c: Same-context TerminateComposition leaves plain ㄋ and preserves session");
                            sendKey(sameC.ctx(), 'U');
                            sendKey(sameC.ctx(), '3');
                            sendKey(sameC.ctx(), VK_RETURN);
                            Expect(readDocText(sameC.rawCtx) == L"\u4F60",
                                   "Section 23c: 2nd keystroke adopts trailing ㄋ in place and commits exact 你");
                        }
                        sameC.teardown(svc23);
                    }

                    {
                        BoundRealDoc sameEsc;
                        const bool readyEsc = hwndsReady && createBoundDoc(sameEsc, excel7GridHwnd, L"");
                        Expect(readyEsc, "Section 23c: Created real msctf.dll Esc-cancel fixture");
                        if (readyEsc) {
                            svc23->OnSetFocus(sameEsc.docMgr(), nullptr);
                            sendKey(sameEsc.ctx(), 'S');
                            hostTerminateCompositions(sameEsc.rawCtx);
                            sendKey(sameEsc.ctx(), VK_ESCAPE);
                            Expect(readDocText(sameEsc.rawCtx).empty() &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23c: Esc after same-context TerminateComposition erases stranded ㄋ cleanly");
                        }
                        sameEsc.teardown(svc23);
                    }

                    {
                        BoundRealDoc sameCommit;
                        const bool readyCommit = hwndsReady && createBoundDoc(sameCommit, excel7GridHwnd, L"");
                        Expect(readyCommit, "Section 23c-commit: Created real msctf.dll cleared-termination commit fixture");
                        if (readyCommit) {
                            svc23->selectInputMethodFromLangBar("Generic-cj-cin");
                            svc23->OnSetFocus(sameCommit.docMgr(), nullptr);
                            sendKey(sameCommit.ctx(), 'B');
                            Expect(readDocText(sameCommit.rawCtx) == L"\u6708",
                                   "Section 23c-commit: Generic-cj-cin 'b' inserts 1st-keystroke radical 月");
                            hostTerminateCompositions(sameCommit.rawCtx);
                            // Simulate a host that cleared the terminated text range before keystroke 2 commits 月
                            auto* clearEs = new (std::nothrow) KeyKeyEditSession([raw = sameCommit.rawCtx](TfEditCookie ec) -> HRESULT {
                                ITfRange* sR = nullptr; ITfRange* eR = nullptr;
                                if (FAILED(raw->GetStart(ec, &sR)) || !sR) return E_FAIL;
                                if (FAILED(raw->GetEnd(ec, &eR)) || !eR) { sR->Release(); return E_FAIL; }
                                sR->ShiftEndToRange(ec, eR, TF_ANCHOR_END);
                                HRESULT hr = sR->SetText(ec, 0, L"", 0);
                                if (SUCCEEDED(hr)) {
                                    sR->Collapse(ec, TF_ANCHOR_START);
                                    TF_SELECTION sel = {};
                                    sel.range = sR;
                                    sel.style.ase = TF_AE_NONE;
                                    sel.style.fInterimChar = FALSE;
                                    raw->SetSelection(ec, 1, &sel);
                                }
                                eR->Release(); sR->Release();
                                return hr;
                            });
                            if (clearEs) {
                                HRESULT hrSess = S_OK;
                                sameCommit.rawCtx->RequestEditSession(excelTid, clearEs, TF_ES_SYNC | TF_ES_READWRITE, &hrSess);
                                clearEs->Release();
                            }
                            Expect(readDocText(sameCommit.rawCtx).empty(),
                                   "Section 23c-commit: Simulated host cleared terminated composition text to empty");
                            sendKey(sameCommit.ctx(), VK_SPACE);
                            Expect(readDocText(sameCommit.rawCtx) == L"\u6708" &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23c-commit: Committing 月 after cleared termination preserves committed 月 (not erased by Step 2)");
                            svc23->selectInputMethodFromLangBar("SmartMandarin");
                        }
                        sameCommit.teardown(svc23);
                    }

                    // 23d. Negative controls: >=2 keystrokes, IS_PASSWORD, pre-existing suffix, non-terminated inline
                    //      origin, non-terminated floating-buffer origin, cross-window GA_ROOT mismatch, and null-HWND.
                    {
                        BoundRealDoc neg1, neg2;
                        const bool readyNeg = hwndsReady &&
                                              createBoundDoc(neg1, excel7GridHwnd, L"") &&
                                              createBoundDoc(neg2, excel6CellHwnd, L"");
                        Expect(readyNeg, "Section 23d: Created real msctf.dll multi-key negative-control fixtures");
                        if (readyNeg) {
                            svc23->OnSetFocus(neg1.docMgr(), nullptr);
                            sendKey(neg1.ctx(), 'S');
                            sendKey(neg1.ctx(), 'U');
                            svc23->OnSetFocus(neg2.docMgr(), neg1.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23d: Multi-keystroke composition (2 keys) still clears cleanly on OnSetFocus");
                        }
                        neg2.teardown(svc23);
                        neg1.teardown(svc23);
                    }

                    {
                        BoundRealDoc gridP;
                        const bool readyPwd = hwndsReady && createBoundDoc(gridP, excel7GridHwnd, L"");
                        Expect(readyPwd, "Section 23d: Created real msctf.dll password negative-control fixture");
                        if (readyPwd) {
                            MockEditableTfContext pwdCtx;
                            pwdCtx.backend.provideActiveView = true;
                            pwdCtx.backend.viewHwnd = excel6CellHwnd;
                            pwdCtx.exposeInputScope = true;
                            pwdCtx.inputScopeProp.scope = IS_PASSWORD;
                            MockSingleContextDocMgr pwdDoc(&pwdCtx);
                            svc23->OnSetFocus(gridP.docMgr(), nullptr);
                            sendKey(gridP.ctx(), 'S');
                            svc23->OnSetFocus(&pwdDoc, gridP.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing() &&
                                   pwdCtx.backend.currentComposingText.empty(),
                                   "Section 23d: Focus transition into same-window IS_PASSWORD context never promotes preedit");
                            svc23->OnSetFocus(nullptr, &pwdDoc);
                        }
                        gridP.teardown(svc23);
                    }

                    {
                        BoundRealDoc origS, suffixS;
                        const bool readySuffix = hwndsReady &&
                                                 createBoundDoc(origS, excel7GridHwnd, L"") &&
                                                 createBoundDoc(suffixS, excel6CellHwnd, L"Hello\u310B");
                        Expect(readySuffix, "Section 23d: Created real msctf.dll pre-existing suffix negative-control fixtures");
                        if (readySuffix) {
                            svc23->OnSetFocus(origS.docMgr(), nullptr);
                            sendKey(origS.ctx(), 'S');
                            svc23->OnSetFocus(suffixS.docMgr(), origS.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(suffixS.rawCtx) == L"Hello\u310B",
                                   "Section 23d: Same-window field ending in ㄋ never adopts or deletes pre-existing text");
                        }
                        suffixS.teardown(svc23);
                        origS.teardown(svc23);
                    }

                    {
                        BoundRealDoc origU, emptyU;
                        const bool readyUnrelEmpty = hwndsReady &&
                                                     createBoundDoc(origU, excel7GridHwnd, L"") &&
                                                     createBoundDoc(emptyU, excel6CellHwnd, L"");
                        Expect(readyUnrelEmpty, "Section 23d: Created real msctf.dll non-terminated inline empty-target fixtures");
                        if (readyUnrelEmpty) {
                            svc23->OnSetFocus(origU.docMgr(), nullptr);
                            sendKey(origU.ctx(), 'S');
                            svc23->OnSetFocus(emptyU.docMgr(), origU.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(emptyU.rawCtx).empty(),
                                   "Section 23d: Unrelated switch from active non-terminated inline origin to empty field clears cleanly");
                        }
                        emptyU.teardown(svc23);
                        origU.teardown(svc23);
                    }

                    {
                        BoundRealDoc floatOrig, emptyTarget;
                        const bool readyFloatNeg = hwndsReady &&
                                                   createBoundDoc(floatOrig, excel7GridHwnd, L"", true) &&
                                                   createBoundDoc(emptyTarget, excel6CellHwnd, L"");
                        Expect(readyFloatNeg, "Section 23d: Created real msctf.dll non-terminated floating-buffer negative fixtures");
                        if (readyFloatNeg) {
                            svc23->OnSetFocus(floatOrig.docMgr(), nullptr);
                            sendKey(floatOrig.ctx(), 'S');
                            Expect(svc23->isUsingFloatingInputBufferForTest() &&
                                   !svc23->hasActiveCompositionForTest() &&
                                   svc23->engineSessionForTest()->isComposing(),
                                   "Section 23d: Floating-buffer origin has m_composition==nullptr without host termination");
                            svc23->OnSetFocus(emptyTarget.docMgr(), floatOrig.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->isUsingFloatingInputBufferForTest() &&
                                   !svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(emptyTarget.rawCtx).empty(),
                                   "Section 23d: Non-terminated floating-buffer origin never falsely promotes into empty target");
                        }
                        emptyTarget.teardown(svc23);
                        floatOrig.teardown(svc23);
                    }

                    {
                        BoundRealDoc origWin, foreignWin;
                        const bool readyCrossWin = hwndsReady &&
                                                   createBoundDoc(origWin, excel7GridHwnd, L"") &&
                                                   createBoundDoc(foreignWin, foreignTopHwnd, L"\u310B");
                        Expect(readyCrossWin, "Section 23d: Created real msctf.dll cross-window GA_ROOT mismatch fixtures");
                        if (readyCrossWin) {
                            svc23->OnSetFocus(origWin.docMgr(), nullptr);
                            sendKey(origWin.ctx(), 'S');
                            svc23->OnSetFocus(foreignWin.docMgr(), origWin.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing() &&
                                   readDocText(foreignWin.rawCtx) == L"\u310B",
                                   "Section 23d: Cross-window focus jump (distinct GA_ROOT HWND) rejects promotion");
                        }
                        foreignWin.teardown(svc23);
                        origWin.teardown(svc23);
                    }

                    {
                        BoundRealDoc nullOrig, realTarget, realOrig, nullTarget;
                        const bool readyNullHwnd = hwndsReady &&
                                                   createBoundDoc(nullOrig, nullptr, L"") &&
                                                   createBoundDoc(realTarget, excel6CellHwnd, L"\u310B") &&
                                                   createBoundDoc(realOrig, excel7GridHwnd, L"") &&
                                                   createBoundDoc(nullTarget, nullptr, L"\u310B");
                        Expect(readyNullHwnd, "Section 23d: Created real msctf.dll null-HWND fail-closed fixtures");
                        if (readyNullHwnd) {
                            svc23->OnSetFocus(nullOrig.docMgr(), nullptr);
                            sendKey(nullOrig.ctx(), 'S');
                            svc23->OnSetFocus(realTarget.docMgr(), nullOrig.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23d: Null origin HWND -> real target HWND rejects promotion");

                            svc23->OnSetFocus(realOrig.docMgr(), nullptr);
                            sendKey(realOrig.ctx(), 'S');
                            svc23->OnSetFocus(nullTarget.docMgr(), realOrig.docMgr());
                            Expect(!svc23->hasActiveCompositionForTest() &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23d: Real origin HWND -> null target HWND rejects promotion");
                        }
                        nullTarget.teardown(svc23);
                        realOrig.teardown(svc23);
                        realTarget.teardown(svc23);
                        nullOrig.teardown(svc23);
                    }

                    // 23e. Floating-buffer fallback adoption retention (commit AND Esc cancel):
                    //      StartComposition returns S_OK with null composition on promoted EXCEL6 cell pre-seeded with ㄋ.
                    {
                        BoundRealDoc gridE, cellE;
                        const bool readyE = hwndsReady &&
                                            createBoundDoc(gridE, excel7GridHwnd, L"") &&
                                            createBoundDoc(cellE, excel6CellHwnd, L"\u310B", true);
                        Expect(readyE, "Section 23e: Created real msctf.dll floating-fallback commit fixtures");
                        if (readyE) {
                            svc23->OnSetFocus(gridE.docMgr(), nullptr);
                            sendKey(gridE.ctx(), 'S');
                            svc23->OnSetFocus(cellE.docMgr(), gridE.docMgr());
                            Expect(svc23->isUsingFloatingInputBufferForTest() &&
                                   !svc23->hasActiveCompositionForTest() &&
                                   svc23->engineSessionForTest()->isComposing(),
                                   "Section 23e: StartComposition S_OK/null rejection falls back to floating buffer while keeping session");
                            sendKey(cellE.ctx(), 'U');
                            sendKey(cellE.ctx(), '3');
                            sendKey(cellE.ctx(), VK_RETURN);
                            Expect(readDocText(cellE.rawCtx) == L"\u4F60" &&
                                   !svc23->isUsingFloatingInputBufferForTest(),
                                   "Section 23e: Floating-buffer commit retains adoption identity and replaces ㄋ with exact 你 (not ㄋ你)");
                        }
                        cellE.teardown(svc23);
                        gridE.teardown(svc23);
                    }

                    {
                        BoundRealDoc gridEsc, cellEsc;
                        const bool readyEscE = hwndsReady &&
                                               createBoundDoc(gridEsc, excel7GridHwnd, L"") &&
                                               createBoundDoc(cellEsc, excel6CellHwnd, L"\u310B", true);
                        Expect(readyEscE, "Section 23e: Created real msctf.dll floating-fallback Esc-cancel fixtures");
                        if (readyEscE) {
                            svc23->OnSetFocus(gridEsc.docMgr(), nullptr);
                            sendKey(gridEsc.ctx(), 'S');
                            svc23->OnSetFocus(cellEsc.docMgr(), gridEsc.docMgr());
                            Expect(svc23->isUsingFloatingInputBufferForTest() &&
                                   svc23->engineSessionForTest()->isComposing(),
                                   "Section 23e: Floating-buffer fallback active before Esc cancel");
                            sendKey(cellEsc.ctx(), VK_ESCAPE);
                            Expect(readDocText(cellEsc.rawCtx).empty() &&
                                   !svc23->isUsingFloatingInputBufferForTest() &&
                                   !svc23->engineSessionForTest()->isComposing(),
                                   "Section 23e: Floating-buffer Esc cancel retains adoption identity and erases stranded ㄋ cleanly");
                        }
                        cellEsc.teardown(svc23);
                        gridEsc.teardown(svc23);
                    }

                    svc23->OnSetFocus(nullptr, nullptr);
                    svc23->Deactivate();
                    if (excel6CellHwnd) DestroyWindow(excel6CellHwnd);
                    if (excel7GridHwnd) DestroyWindow(excel7GridHwnd);
                    if (excelMainHwnd) DestroyWindow(excelMainHwnd);
                    if (foreignTopHwnd) DestroyWindow(foreignTopHwnd);
                }
                svc23->Release();
                adaptedTm->Release();
                excelTm->Deactivate();
            }
            excelTm->Release();
        }
        SetKeyboardState(savedKeys23);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 24. v1.0.19: Custom/Legacy Color Parsing (Issue #15 S6) & Strict-Host SmartCantonese Numpad Selection (#18)
    {
        // 24a. ThemeHelper TryParseCustomColor & ResolveUiPaletteWithCustomColors (#RRGGBB, #RGB, legacy Color <argb>, Color <r> <g> <b>)
        auto nearF = [](float a, float b) -> bool {
            return (a > b ? (a - b) : (b - a)) < 0.01f;
        };
        D2D1_COLOR_F cHex6 = {}, cHex3 = {}, cArgb = {}, cTriplet = {}, cBad = {};
        Expect(TryParseCustomColor("#10B981", cHex6) &&
               nearF(cHex6.r, 16.0f / 255.0f) && nearF(cHex6.g, 185.0f / 255.0f) && nearF(cHex6.b, 129.0f / 255.0f),
               "Section 24a: TryParseCustomColor parses #RRGGBB (#10B981)");
        Expect(TryParseCustomColor("#f80", cHex3) &&
               nearF(cHex3.r, 1.0f) && nearF(cHex3.g, 136.0f / 255.0f) && nearF(cHex3.b, 0.0f),
               "Section 24a: TryParseCustomColor expands #RGB shorthand (#f80 -> #ff8800)");
        Expect(TryParseCustomColor("Color -16711936", cArgb) &&
               nearF(cArgb.r, 0.0f) && nearF(cArgb.g, 1.0f) && nearF(cArgb.b, 0.0f),
               "Section 24a: TryParseCustomColor parses legacy Yahoo! KeyKey 'Color -16711936' (.NET ARGB)");
        Expect(TryParseCustomColor("Color 16 185 129", cTriplet) &&
               nearF(cTriplet.r, 16.0f / 255.0f) && nearF(cTriplet.g, 185.0f / 255.0f) && nearF(cTriplet.b, 129.0f / 255.0f),
               "Section 24a: TryParseCustomColor parses legacy 'Color <r> <g> <b>' triplet");
        Expect(!TryParseCustomColor("Color 999 0 0", cBad) &&
               !TryParseCustomColor("Color abc", cBad) &&
               !TryParseCustomColor("#12", cBad),
               "Section 24a: TryParseCustomColor rejects malformed custom/legacy color strings");

        UiPalette palCustom = ResolveUiPaletteWithCustomColors("Light", "#10B981", "Color -16777216", "#f80");
        Expect(palCustom.isDark &&
               nearF(palCustom.highlightBg.r, 16.0f / 255.0f) && nearF(palCustom.highlightBg.g, 185.0f / 255.0f) &&
               nearF(palCustom.background.r, 0.0f) && nearF(palCustom.background.g, 0.0f) && nearF(palCustom.background.b, 0.0f) &&
               nearF(palCustom.textPrimary.r, 1.0f) && nearF(palCustom.textPrimary.g, 136.0f / 255.0f),
               "Section 24a: ResolveUiPaletteWithCustomColors applies #RRGGBB, legacy ARGB background, and #RGB text");

        // 24b. Strict-host SmartCantonese OnTestKeyDown/OnKeyDown VK_NUMPAD1 selection + VK_ADD/VK_SUBTRACT paging
        std::filesystem::path np24User = tempUser / "v1019_numpad_tsf_24";
        std::filesystem::create_directories(np24User, ec);
        {
            std::ofstream pfs(np24User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "</dict></plist>\n";
        }
        {
            std::ofstream scfs(np24User / "com.keykeywin.KeyKey.SmartCantonese.plist", std::ios::binary);
            scfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 << "<plist version=\"1.0\"><dict>\n"
                 << "  <key>RomanizationScheme</key><string>NewYale</string>\n"
                 << "  <key>AllowNumericToneInput</key><string>true</string>\n"
                 << "  <key>CandidateSelectionKeys</key><string>1234567890</string>\n"
                 << "</dict></plist>\n";
        }
        BYTE savedKeys24[256] = {};
        GetKeyboardState(savedKeys24);
        BYTE numKeys24[256] = {};
        numKeys24[VK_NUMLOCK] = 0x01;
        SetKeyboardState(numKeys24);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", np24User.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr npTm;
        MockEditableTfContext npCtx;
        MockSingleContextDocMgr npDoc(&npCtx);
        npTm.focusedDocMgr = &npDoc;

        auto* npSvc = new KeyKeyTextService();
        Expect(SUCCEEDED(npSvc->ActivateEx(&npTm, 1, 0)),
               "Section 24b: Activated KeyKeyTextService for SmartCantonese Numpad test");
        npSvc->OnSetFocus(&npDoc, nullptr);

        // Idle VK_NUMPAD1 must NOT be eaten.
        BOOL eaten24 = FALSE;
        npSvc->OnTestKeyDown(&npCtx, VK_NUMPAD1, 0, &eaten24);
        Expect(eaten24 == FALSE, "Section 24b: Idle OnTestKeyDown(VK_NUMPAD1) passes through");

        // Type "nei" -> open candidate panel, page with VK_ADD/VK_SUBTRACT, commit candidate #1 with VK_NUMPAD1.
        for (UINT vk : {UINT('N'), UINT('E'), UINT('I')}) {
            eaten24 = FALSE;
            npSvc->OnTestKeyDown(&npCtx, vk, 0, &eaten24);
            Expect(eaten24 == TRUE, "Section 24b: SmartCantonese typing key claimed by OnTestKeyDown");
            npSvc->OnKeyDown(&npCtx, vk, 0, &eaten24);
        }
        eaten24 = FALSE;
        npSvc->OnTestKeyDown(&npCtx, VK_ADD, 0, &eaten24);
        Expect(eaten24 == TRUE, "Section 24b: OnTestKeyDown(VK_ADD) claims key when candidate panel is open");
        npSvc->OnKeyDown(&npCtx, VK_ADD, 0, &eaten24);
        Expect(npSvc->lastCandidateWindowDataForTest().currentPage == 1,
               "Section 24b: OnKeyDown(VK_ADD) advances candidate panel to page 1");
        eaten24 = FALSE;
        npSvc->OnTestKeyDown(&npCtx, VK_SUBTRACT, 0, &eaten24);
        Expect(eaten24 == TRUE, "Section 24b: OnTestKeyDown(VK_SUBTRACT) claims key when candidate panel is open");
        npSvc->OnKeyDown(&npCtx, VK_SUBTRACT, 0, &eaten24);
        Expect(npSvc->lastCandidateWindowDataForTest().currentPage == 0,
               "Section 24b: OnKeyDown(VK_SUBTRACT) returns candidate panel to page 0");

        eaten24 = FALSE;
        npSvc->OnTestKeyDown(&npCtx, VK_NUMPAD1, 0, &eaten24);
        Expect(eaten24 == TRUE, "Section 24b: OnTestKeyDown(VK_NUMPAD1) claims selection key with AllowNumericToneInput=true");
        eaten24 = FALSE;
        npSvc->OnKeyDown(&npCtx, VK_NUMPAD1, 0, &eaten24);
        Expect(eaten24 == TRUE && !npCtx.backend.committedHistory.empty() &&
               !npCtx.backend.committedHistory.back().empty() &&
               npCtx.backend.committedHistory.back() != L"1" &&
               !npSvc->engineSessionForTest()->isComposing(),
               "Section 24b: OnKeyDown(VK_NUMPAD1) commits Chinese candidate #1 cleanly instead of literal '1'");

        npSvc->OnSetFocus(nullptr, &npDoc);
        npSvc->Deactivate();
        npSvc->Release();
        SetKeyboardState(savedKeys24);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 25. v1.0.28 (Issues #25 & #24): Mini Floating Bar Width pill toggle + TSF AssociatedPhrase Chi->Eng cleanup.
    {
        std::filesystem::path v28User = tempUser / "v1028_minibar_and_assoc_25";
        std::filesystem::create_directories(v28User, ec);
        {
            std::ofstream pfs(v28User / "com.keykeywin.KeyKey.plist", std::ios::binary);
            pfs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>Generic-cj-cin</string>\n"
                << "  <key>ActivatedAroundFilters</key><array>\n"
                << "    <string>AssociatedPhrase</string>\n"
                << "  </array>\n"
                << "</dict></plist>\n";
        }
        BYTE savedKeys25[256] = {};
        GetKeyboardState(savedKeys25);
        BYTE plainKeys25[256] = {};
        SetKeyboardState(plainKeys25);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", v28User.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr tm25;
        MockEditableTfContext ctx25;
        MockSingleContextDocMgr doc25(&ctx25);
        tm25.focusedDocMgr = &doc25;

        auto* svc25 = new KeyKeyTextService();
        Expect(SUCCEEDED(svc25->ActivateEx(&tm25, 25, 0)),
               "Section 25: Activated KeyKeyTextService for v1.0.28 Mini Bar & AssociatedPhrase test");
        svc25->OnSetFocus(&doc25, nullptr);

        // 25a. Issue #25: Mini Floating Bar shows clickable Width pill (`半`/`全`) toggling isFullWidthMode().
        svc25->floatingBarWindowMutableForTest().show(svc25->floatingBarWindowForTest().state(), -1, -1);
        svc25->toggleFloatingBarMiniModeFromUi();
        Expect(svc25->isFloatingBarMiniMode() && svc25->floatingBarWindowForTest().state().miniMode,
               "Section 25a: FloatingBar switched into Mini Mode");
        Expect(!svc25->isFullWidthMode() && !svc25->floatingBarWindowForTest().state().isFullWidth,
               "Section 25a: Mini Mode starts in Half-Width");
        svc25->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Width);
        Expect(svc25->isFullWidthMode() && svc25->floatingBarWindowForTest().state().isFullWidth,
               "Section 25a: Clicking Mini Mode Width pill flips to Full-Width");
        svc25->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::Width);
        Expect(!svc25->isFullWidthMode() && !svc25->floatingBarWindowForTest().state().isFullWidth,
               "Section 25a: Second Mini Mode Width pill click restores Half-Width");
        svc25->toggleFloatingBarMiniModeFromUi();

        // 25b. Issue #24: toggleAlphanumericFromLangBar dismisses AssociatedPhrase popup so 'T','I','N' pass through.
        BOOL eaten25 = FALSE;
        svc25->OnTestKeyDown(&ctx25, 'P', 0, &eaten25);
        Expect(eaten25 == TRUE, "Section 25b: 'P' claimed in Generic-cj-cin");
        svc25->OnKeyDown(&ctx25, 'P', 0, &eaten25);
        eaten25 = FALSE;
        svc25->OnTestKeyDown(&ctx25, VK_SPACE, 0, &eaten25);
        Expect(eaten25 == TRUE, "Section 25b: Space claimed to commit 心");
        svc25->OnKeyDown(&ctx25, VK_SPACE, 0, &eaten25);
        Expect(!ctx25.backend.committedHistory.empty() &&
               ctx25.backend.committedHistory.back() == L"\u5FC3" &&
               !svc25->engineSessionForTest()->isComposing() &&
               svc25->engineSessionForTest()->isCandidateVisible(),
               "Section 25b: Committed 心 with AssociatedPhrase candidate popup visible");

        svc25->toggleAlphanumericFromLangBar();
        Expect(svc25->isAlphanumericMode() &&
               !svc25->engineSessionForTest()->isCandidateVisible() &&
               !svc25->candidateWindowForTest().isVisible(),
               "Section 25b: toggleAlphanumericFromLangBar closes AssociatedPhrase popup");
        for (UINT vk : {UINT('T'), UINT('I'), UINT('N')}) {
            eaten25 = TRUE;
            svc25->OnTestKeyDown(&ctx25, vk, 0, &eaten25);
            Expect(eaten25 == FALSE, "Section 25b: OnTestKeyDown passes English letters through after LangBar Chi->Eng toggle");
        }

        svc25->OnSetFocus(nullptr, &doc25);
        svc25->Deactivate();
        svc25->Release();

        // 25c. Issue #24: Real msctf.dll GUID_COMPARTMENT_KEYBOARD_OPENCLOSE=0 dismisses AssociatedPhrase popup.
        ITfThreadMgr* realTm25 = nullptr;
        HRESULT hrTm25 = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_ITfThreadMgr, reinterpret_cast<void**>(&realTm25));
        Expect(SUCCEEDED(hrTm25) && realTm25 != nullptr, "Section 25c: Real CLSID_TF_ThreadMgr created");
        if (SUCCEEDED(hrTm25) && realTm25) {
            TfClientId realTid25 = TF_CLIENTID_NULL;
            HRESULT hrRealAct25 = ActivateRealThreadMgrHermetic(realTm25, &realTid25);
            Expect(SUCCEEDED(hrRealAct25), "Section 25c: realTm25->Activate succeeded");
            if (SUCCEEDED(hrRealAct25)) {
                auto* adaptedTm25 = new RealMsctfThreadMgrAdapter(realTm25);
                auto* liveSvc25 = new KeyKeyTextService();
                HRESULT hrAct25 = liveSvc25->ActivateEx(adaptedTm25, realTid25, 0);
                Expect(SUCCEEDED(hrAct25), "Section 25c: ActivateEx succeeded against real msctf.dll");
                if (SUCCEEDED(hrAct25)) {
                    ITfCompartmentMgr* compMgr25 = nullptr;
                    HRESULT hrCompMgr25 = realTm25->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr25));
                    Expect(SUCCEEDED(hrCompMgr25) && compMgr25 != nullptr,
                           "Section 25c: QueryInterface(IID_ITfCompartmentMgr) succeeded");
                    if (SUCCEEDED(hrCompMgr25) && compMgr25) {
                        MockEditableTfContext liveCtx25;
                        MockSingleContextDocMgr liveDoc25(&liveCtx25);
                        liveSvc25->OnSetFocus(&liveDoc25, nullptr);

                        BOOL e25 = FALSE;
                        liveSvc25->OnTestKeyDown(&liveCtx25, 'P', 0, &e25);
                        liveSvc25->OnKeyDown(&liveCtx25, 'P', 0, &e25);
                        e25 = FALSE;
                        liveSvc25->OnTestKeyDown(&liveCtx25, VK_SPACE, 0, &e25);
                        liveSvc25->OnKeyDown(&liveCtx25, VK_SPACE, 0, &e25);
                        Expect(!liveSvc25->engineSessionForTest()->isComposing() &&
                               liveSvc25->engineSessionForTest()->isCandidateVisible(),
                               "Section 25c: Real msctf.dll session shows AssociatedPhrase popup after 心");

                        ITfCompartment* openComp = nullptr;
                        HRESULT hrOpenComp = compMgr25->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &openComp);
                        Expect(SUCCEEDED(hrOpenComp) && openComp != nullptr,
                               "Section 25c: GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE) succeeded");
                        if (SUCCEEDED(hrOpenComp) && openComp) {
                            VARIANT v;
                            VariantInit(&v);
                            v.vt = VT_I4;
                            v.lVal = 0;
                            Expect(SUCCEEDED(openComp->SetValue(realTid25, &v)),
                                   "Section 25c: External write OPENCLOSE=0 succeeds");
                            openComp->Release();
                        }
                        Expect(liveSvc25->isAlphanumericMode() &&
                               !liveSvc25->engineSessionForTest()->isCandidateVisible(),
                               "Section 25c: Compartment OnChange(OPENCLOSE=0) clears AssociatedPhrase popup");
                        e25 = TRUE;
                        liveSvc25->OnTestKeyDown(&liveCtx25, 'T', 0, &e25);
                        Expect(e25 == FALSE, "Section 25c: OnTestKeyDown('T') passes through cleanly after OPENCLOSE=0");

                        liveSvc25->OnSetFocus(nullptr, &liveDoc25);
                        compMgr25->Release();
                    }
                    liveSvc25->Deactivate();
                }
                liveSvc25->Release();
                adaptedTm25->Release();
                realTm25->Deactivate();
            }
            realTm25->Release();
        }

        SetKeyboardState(savedKeys25);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 26. v1.0.30: SymbolWindow category-dropdown focus-loss guards across all 3 TSF sinks,
    //     Category 5 (單位貨幣) £ click resilience against >= 4 px micro-jitter (vs title-bar drag),
    //     OnSetThreadFocus restoration, and remote KeyKeyUIHost HideSymbolWindow deferred ack.
    {
        std::filesystem::path userDir26 = tempUser / L"SymbolDropdownV1030";
        std::filesystem::create_directories(userDir26, ec);
        BYTE savedKeys26[256] = {};
        GetKeyboardState(savedKeys26);
        BYTE plainKeys26[256] = {};
        SetKeyboardState(plainKeys26);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", userDir26.c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr tm26;
        auto* svc26 = new KeyKeyTextService();
        HRESULT hrAct26 = svc26->ActivateEx(&tm26, 2601, 0);
        Expect(SUCCEEDED(hrAct26), "Section 26a: ActivateEx succeeded for SymbolWindow dropdown & click-drag suite");

        MockEditableTfContext ctx26;
        MockSingleContextDocMgr doc26(&ctx26);
        tm26.focusedDocMgr = &doc26;
        svc26->OnSetFocus(&doc26, nullptr);

        // Open SymbolWindow and verify all 3 TSF focus-loss sinks preserve visibility while dropdown menu is open.
        svc26->toggleSymbolWindowForTest(nullptr, false);
        Expect(svc26->symbolWindowForTest().isVisible(),
               "Section 26a: toggleSymbolWindow opens SymbolWindow cleanly");

        bool dropdownInvoked = false;
        bool visibleAfterKeyFocusLoss = false;
        bool visibleAfterThreadFocusLoss = false;
        bool visibleAfterDocFocusLoss = false;
        svc26->symbolWindowMutableForTest().setDropdownMenuRunner(
            [&](HMENU hMenu, POINT) -> UINT {
                dropdownInvoked = true;
                svc26->symbolWindowMutableForTest().setInDropdownMenu(true);
                svc26->floatingBarWindowMutableForTest().setInPopupMenu(true);

                svc26->OnSetFocus(FALSE);
                visibleAfterKeyFocusLoss = svc26->symbolWindowForTest().isVisible();
                svc26->OnKillThreadFocus();
                visibleAfterThreadFocusLoss = svc26->symbolWindowForTest().isVisible();
                svc26->OnSetFocus(nullptr, &doc26);
                visibleAfterDocFocusLoss = svc26->symbolWindowForTest().isVisible();

                svc26->symbolWindowMutableForTest().setInDropdownMenu(false);
                svc26->floatingBarWindowMutableForTest().setInPopupMenu(false);
                DestroyMenu(hMenu);
                // Select Category 5 (單位貨幣 / Units & Currency, containing £).
                return 105u;
            });

        svc26->symbolWindowMutableForTest().triggerCategoryDropdownForTest();
        Expect(dropdownInvoked &&
                   visibleAfterKeyFocusLoss &&
                   visibleAfterThreadFocusLoss &&
                   visibleAfterDocFocusLoss &&
                   svc26->symbolWindowForTest().isVisible() &&
                   svc26->symbolWindowForTest().selectedCategory() == 5,
               "Section 26a: SymbolWindow stays visible across OnSetFocus(FALSE), OnKillThreadFocus, and OnSetFocus(nullptr) during category dropdown and switches to Category 5 (單位貨幣)");

        // Restore focus and locate £ (U+00A3) in Category 5; click with 6 px diagonal mouse jitter (>= 4 px drag threshold).
        svc26->OnSetFocus(&doc26, nullptr);
        const auto& sw26 = svc26->symbolWindowForTest();
        HWND swHwnd26 = sw26.hwnd();
        Expect(swHwnd26 != nullptr && sw26.isVisible(), "Section 26a: SymbolWindow HWND active after focus restore");

        int poundSlot = -1;
        {
            auto rt26 = KeyKeyEngineRuntime::SharedInstance(nullptr);
            auto cats26 = rt26 ? rt26->symbolCategories() : std::vector<KeyKeySymbolCategory>{};
            if (5 < cats26.size()) {
                const auto& visIdx = sw26.visibleItemIndices();
                for (size_t s = 0; s < visIdx.size() && s < sw26.itemRects().size(); ++s) {
                    if (visIdx[s] < cats26[5].items.size() && cats26[5].items[visIdx[s]] == L"\u00A3") {
                        poundSlot = static_cast<int>(s);
                        break;
                    }
                }
            }
        }
        Expect(poundSlot >= 0, "Section 26a: Located £ (U+00A3) cell rect in Category 5 (單位貨幣)");
        if (poundSlot >= 0 && swHwnd26) {
            const RECT pr = sw26.itemRects()[static_cast<size_t>(poundSlot)];
            const int cx = (pr.left + pr.right) / 2;
            const int cy = (pr.top + pr.bottom) / 2;
            const int dxDown = (std::max)(static_cast<int>(pr.left + 1), cx - 3);
            const int dyDown = (std::max)(static_cast<int>(pr.top + 1), cy - 3);
            const int dxUp = (std::min)(static_cast<int>(pr.right - 1), dxDown + 6);
            const int dyUp = (std::min)(static_cast<int>(pr.bottom - 1), dyDown + 6);
            ctx26.backend.committedHistory.clear();
            SendMessageW(swHwnd26, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(dxDown, dyDown));
            SendMessageW(swHwnd26, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dxUp, dyUp));
            SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(dxUp, dyUp));
            Expect(sw26.isDockedToBar(),
                   "Section 26a: Clicking £ with 6 px jitter does not initiate window drag");
            Expect(!ctx26.backend.committedHistory.empty() &&
                       ctx26.backend.committedHistory.back() == L"\u00A3",
                   "Section 26a: Clicking £ in Category 5 with 6 px mouse jitter commits £ cleanly");

            // CodeRabbit Finding 2: Pressing on a sibling symbol and sliding onto £ cancels activation cleanly
            // without dragging the window or committing either symbol; pressing on empty frame and releasing on £
            // also commits nothing.
            if (sw26.itemRects().size() > 1) {
                const size_t otherSlot = (poundSlot > 0) ? static_cast<size_t>(poundSlot - 1) : static_cast<size_t>(poundSlot + 1);
                const RECT orRc = sw26.itemRects()[otherSlot];
                const int ocx = (orRc.left + orRc.right) / 2;
                const int ocy = (orRc.top + orRc.bottom) / 2;
                ctx26.backend.committedHistory.clear();
                SendMessageW(swHwnd26, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(ocx, ocy));
                SendMessageW(swHwnd26, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cx, cy));
                SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
                Expect(sw26.isDockedToBar() && ctx26.backend.committedHistory.empty(),
                       "Section 26a: Sliding from sibling symbol onto £ cancels activation without dragging or committing");

                ctx26.backend.committedHistory.clear();
                SendMessageW(swHwnd26, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
                SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
                Expect(ctx26.backend.committedHistory.empty(),
                       "Section 26a: Pressing on empty frame and releasing on £ commits nothing");

                // Poet Blocker 1 regression: Rapid 2nd click within GetDoubleClickTime() delivers
                // WM_LBUTTONDBLCLK + WM_LBUTTONUP under CS_DBLCLKS and MUST still commit £.
                ctx26.backend.committedHistory.clear();
                SendMessageW(swHwnd26, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(cx, cy));
                SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
                Expect(ctx26.backend.committedHistory.size() == 1 &&
                           ctx26.backend.committedHistory.back() == L"\u00A3",
                       "Section 26a: Rapid double-click (WM_LBUTTONDBLCLK + WM_LBUTTONUP) on £ still commits £ cleanly");

                // Poet Blocker 2 regression: Holding LMB on a symbol cell and scrolling via WM_MOUSEWHEEL
                // MUST cancel the press (not morph it into an empty-frame window drag on subsequent WM_MOUSEMOVE).
                {
                    auto rtWheel = KeyKeyEngineRuntime::SharedInstance(nullptr);
                    auto wheelCats = rtWheel ? rtWheel->symbolCategories() : std::vector<KeyKeySymbolCategory>{};
                    size_t multiPageCat = wheelCats.size();
                    for (size_t ci = 0; ci < wheelCats.size(); ++ci) {
                        if (wheelCats[ci].isButtonList && wheelCats[ci].items.size() > 40) {
                            multiPageCat = ci;
                            break;
                        }
                    }
                    if (multiPageCat < wheelCats.size()) {
                        svc26->symbolWindowMutableForTest().selectCategory(multiPageCat, false);
                        if (!sw26.itemRects().empty()) {
                            const RECT r0 = sw26.itemRects()[0];
                            const int wcx = (r0.left + r0.right) / 2;
                            const int wcy = (r0.top + r0.bottom) / 2;
                            ctx26.backend.committedHistory.clear();
                            SendMessageW(swHwnd26, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(wcx, wcy));
                            SendMessageW(swHwnd26, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<short>(-WHEEL_DELTA)), 0);
                            SendMessageW(swHwnd26, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(wcx + 20, wcy));
                            SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(wcx + 20, wcy));
                            Expect(sw26.isDockedToBar() && ctx26.backend.committedHistory.empty(),
                                   "Section 26a: WM_MOUSEWHEEL during held symbol press cancels press without dragging or committing");
                        }
                        svc26->symbolWindowMutableForTest().selectCategory(5, false);
                    }
                }
            }

            // Intentional drag on non-interactive header area still moves SymbolWindow.
            RECT beforeDrag = {};
            GetWindowRect(swHwnd26, &beforeDrag);
            SendMessageW(swHwnd26, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(18, 12));
            SendMessageW(swHwnd26, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(38, 12));
            SendMessageW(swHwnd26, WM_LBUTTONUP, 0, MAKELPARAM(38, 12));
            Expect(!sw26.isDockedToBar(),
                   "Section 26a: Intentional title-bar drag on non-interactive header still moves SymbolWindow");
        }

        // Outside dropdown menu, OnKillThreadFocus hides SymbolWindow; OnSetFocus(pdim) while
        // m_hasThreadFocusLoss == true MUST NOT pop SymbolWindow on an unfocused background thread;
        // OnSetThreadFocus then restores it cleanly.
        svc26->OnKillThreadFocus();
        Expect(!svc26->symbolWindowForTest().isVisible() && svc26->hasThreadFocusLossForTest(),
               "Section 26a: Outside dropdown menu, OnKillThreadFocus hides SymbolWindow");
        svc26->OnSetFocus(&doc26, nullptr);
        Expect(!svc26->symbolWindowForTest().isVisible(),
               "Section 26a: OnSetFocus(pdim) does not pop SymbolWindow while m_hasThreadFocusLoss is true");
        svc26->OnSetThreadFocus();
        Expect(svc26->symbolWindowForTest().isVisible(),
               "Section 26a: OnSetThreadFocus restores wanted SymbolWindow");

        // Blocker 2 regression: Active composition / candidate popup visible during mid-dropdown
        // OnSetFocus(nullptr) triggers detachCompositionWithoutClearingSession() — local SymbolWindow
        // MUST stay visible when isInDropdownMenu() is true.
        {
            BOOL e26 = FALSE;
            svc26->OnTestKeyDown(&ctx26, 'A', 0, &e26);
            svc26->OnKeyDown(&ctx26, 'A', 0, &e26);
            Expect(svc26->engineSessionForTest() &&
                       (svc26->engineSessionForTest()->isComposing() ||
                        svc26->engineSessionForTest()->isCandidateVisible()),
                   "Section 26a-2: Active preedit/candidate established before mid-dropdown OnSetFocus(nullptr)");
            svc26->symbolWindowMutableForTest().setInDropdownMenu(true);
            svc26->floatingBarWindowMutableForTest().setInPopupMenu(true);
            svc26->OnSetFocus(nullptr, &doc26);
            Expect(svc26->symbolWindowForTest().isVisible(),
                   "Section 26a-2: detachCompositionWithoutClearingSession preserves local SymbolWindow mid-dropdown");
            svc26->symbolWindowMutableForTest().setInDropdownMenu(false);
            svc26->floatingBarWindowMutableForTest().setInPopupMenu(false);

            // Blocker 1 regression: If dropdown runner hides SymbolWindow due to focus loss and returns 0,
            // SymbolWindow::showCategoryDropdownMenu MUST NOT resurrect the hidden window.
            svc26->symbolWindowMutableForTest().setDropdownMenuRunner(
                [&](HMENU hMenu, POINT) -> UINT {
                    svc26->symbolWindowMutableForTest().hide();
                    DestroyMenu(hMenu);
                    return 0u;
                });
            svc26->symbolWindowMutableForTest().triggerCategoryDropdownForTest();
            Expect(!svc26->symbolWindowForTest().isVisible(),
                   "Section 26a-3: Returning 0 after focus-loss hide in dropdown runner does not resurrect SymbolWindow");

            // Re-focus to restore SymbolWindow before Section 26b.
            svc26->OnSetFocus(&doc26, nullptr);
            Expect(svc26->symbolWindowForTest().isVisible(),
                   "Section 26a-3: Restored SymbolWindow on foreground return before Section 26b");
        }

        // 26b. Remote KeyKeyUIHost HideSymbolWindow deferred-ack preserves m_remoteSymbolWindowVisible across
        //      same-process OnSetFocus(nullptr) (both idle and active-composition detach paths), then clears when not deferred.
        {
            struct MockSymHostState {
                int showSymCount = 0;
                int hideSymCount = 0;
                bool deferSymOnHide = true;
            } mockSymSt;
            std::wstring mockSymCls = L"KeyKeyMockSymHost26_" + std::to_wstring(GetCurrentProcessId());
            HINSTANCE hInst26 = GetModuleHandleW(nullptr);
            WNDCLASSEXW mwc26 = {};
            mwc26.cbSize = sizeof(mwc26);
            mwc26.hInstance = hInst26;
            mwc26.lpszClassName = mockSymCls.c_str();
            mwc26.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
                if (msg == WM_NCCREATE) {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                    return TRUE;
                }
                auto* st = reinterpret_cast<MockSymHostState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                if (msg == WM_COPYDATA && st && lp) {
                    const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
                    if (cds->dwData == static_cast<ULONG_PTR>(kUiHostProtocolMagic) && cds->lpData && cds->cbData > 0) {
                        UiHostWireReader r(reinterpret_cast<const uint8_t*>(cds->lpData), cds->cbData);
                        UiHostCommand cmd = UiHostCommand::HideAll;
                        if (r.readHeader(cmd)) {
                            if (cmd == UiHostCommand::ShowSymbolWindow) {
                                st->showSymCount++;
                                return static_cast<LRESULT>(kUiHostAckHandled);
                            }
                            if (cmd == UiHostCommand::HideSymbolWindow) {
                                st->hideSymCount++;
                                LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                                if (st->deferSymOnHide) {
                                    ack |= static_cast<LRESULT>(kUiHostAckSymbolWindowDeferred);
                                }
                                return ack;
                            }
                            if (cmd == UiHostCommand::HideAll) {
                                LRESULT ack = static_cast<LRESULT>(kUiHostAckHandled);
                                if (st->deferSymOnHide) {
                                    ack |= static_cast<LRESULT>(kUiHostAckSymbolWindowDeferred);
                                }
                                return ack;
                            }
                            return static_cast<LRESULT>(kUiHostAckHandled);
                        }
                    }
                }
                return DefWindowProcW(hwnd, msg, wp, lp);
            };
            RegisterClassExW(&mwc26);
            HWND mockHost26 = CreateWindowExW(
                0, mockSymCls.c_str(), L"", 0, 0, 0, 0, 0,
                HWND_MESSAGE, nullptr, hInst26, &mockSymSt);
            Expect(mockHost26 != nullptr, "Section 26b: Created in-process mock UIHost for HideSymbolWindow deferral test");
            if (mockHost26) {
                svc26->toggleSymbolWindowForTest(nullptr, false); // close local symbol window first
                UiHostClient::SetHostWindowClassOverrideForTest(mockSymCls.c_str());
                svc26->setForceRemoteUiHostForTest(true);
                svc26->toggleSymbolWindowForTest(nullptr, false); // open remote symbol window
                Expect(svc26->isRemoteSymbolWindowVisibleForTest() && mockSymSt.showSymCount >= 1,
                       "Section 26b: Remote SymbolWindow opened via mock UIHost");

                // Direct HideSymbolWindow deferred-ack verification via UiHostClient (mirrors same-process OnSetFocus(nullptr)).
                {
                    UiHostClient directSymClient;
                    Expect(directSymClient.ensureCallbackWindow(hInst26, [](UiHostCallbackType, LPARAM) {}),
                           "Section 26b: Created UiHostClient callback window for direct HideSymbolWindow check");
                    bool directDeferred = false;
                    mockSymSt.deferSymOnHide = true;
                    Expect(directSymClient.sendHideSymbolWindow(&directDeferred) && directDeferred && mockSymSt.hideSymCount >= 1,
                           "Section 26b: UiHostClient::sendHideSymbolWindow reports kUiHostAckSymbolWindowDeferred when host is in dropdown menu");
                    mockSymSt.deferSymOnHide = false;
                    directDeferred = true;
                    Expect(directSymClient.sendHideSymbolWindow(&directDeferred) && !directDeferred,
                           "Section 26b: UiHostClient::sendHideSymbolWindow clears deferred flag once host exits dropdown menu");
                    mockSymSt.deferSymOnHide = true;
                }

                // Simulate mid-dropdown OnSetFocus(nullptr) while actively composing: triggers
                // detachCompositionWithoutClearingSession() -> sendHideSymbolWindow(&symDeferred),
                // preserving m_remoteSymbolWindowVisible across the deferred ack.
                {
                    BOOL e26b = FALSE;
                    svc26->OnTestKeyDown(&ctx26, 'A', 0, &e26b);
                    svc26->OnKeyDown(&ctx26, 'A', 0, &e26b);
                    const int hideBeforeDetach = mockSymSt.hideSymCount;
                    svc26->OnSetFocus(nullptr, &doc26);
                    Expect(mockSymSt.hideSymCount > hideBeforeDetach && svc26->isRemoteSymbolWindowVisibleForTest(),
                           "Section 26b: detachCompositionWithoutClearingSession preserves m_remoteSymbolWindowVisible across deferred HideSymbolWindow ack");
                    svc26->OnSetFocus(&doc26, nullptr);
                }

                // Simulate idle mid-dropdown OnSetFocus(nullptr): host returns kUiHostAckSymbolWindowDeferred.
                svc26->OnSetFocus(nullptr, &doc26);
                Expect(svc26->isRemoteSymbolWindowVisibleForTest(),
                       "Section 26b: Deferred HideSymbolWindow/HideAll ack preserves m_remoteSymbolWindowVisible mid-dropdown");

                // Simulate non-deferred focus loss after dropdown closes: remote visibility clears cleanly.
                mockSymSt.deferSymOnHide = false;
                svc26->OnSetFocus(nullptr, &doc26);
                Expect(!svc26->isRemoteSymbolWindowVisibleForTest(),
                       "Section 26b: Non-deferred HideSymbolWindow/HideAll clears m_remoteSymbolWindowVisible cleanly");

                svc26->setForceRemoteUiHostForTest(false);
                UiHostClient::SetHostWindowClassOverrideForTest(nullptr);
                DestroyWindow(mockHost26);
            }
            UnregisterClassW(mockSymCls.c_str(), hInst26);
        }

        svc26->OnSetFocus(nullptr, &doc26);
        svc26->Deactivate();
        svc26->Release();
        SetKeyboardState(savedKeys26);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 27. v1.0.31: Issue #31 end-to-end TSF regression — committing a Chinese character with
    //     AssociatedPhrase enabled and immediately opening Punctuation Keyboard (Ctrl+Alt+, via
    //     OnPreservedKey, OnKeyDown, or Floating Bar), Symbol Table (Ctrl+Alt+.), or Shift+Space
    //     must NEVER duplicate the committed character AND must dismiss transient AssociatedPhrase.
    {
        std::filesystem::path userDir27 = tempUser / L"Issue31NoDupCommitV1031";
        std::filesystem::create_directories(userDir27, ec);
        {
            std::ofstream plist27(userDir27 / L"com.keykeywin.KeyKey.plist", std::ios::binary | std::ios::trunc);
            plist27 << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<plist version=\"1.0\"><dict>\n"
                       "<key>PrimaryInputMethod</key><string>Generic-simplex-cin</string>\n"
                       "<key>ToggleFullWidthWithShiftSpace</key><string>true</string>\n"
                       "<key>ActivatedAroundFilters</key><array><string>AssociatedPhrase</string></array>\n"
                       "</dict></plist>\n";
        }
        BYTE savedKeys27[256] = {};
        GetKeyboardState(savedKeys27);
        BYTE plainKeys27[256] = {};
        SetKeyboardState(plainKeys27);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", userDir27.c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr tm27;
        MockEditableTfContext ctx27;
        MockSingleContextDocMgr doc27(&ctx27);
        tm27.focusedDocMgr = &doc27;
        auto* svc27 = new KeyKeyTextService();
        HRESULT hrAct27 = svc27->ActivateEx(&tm27, 2701, 0);
        Expect(SUCCEEDED(hrAct27), "Section 27: ActivateEx succeeded for Issue #31 duplicate-commit regression suite");
        svc27->OnSetFocus(&doc27, nullptr);

        auto commitFirstQuickCharWithAssoc = [&](const char* label) -> std::wstring {
            ctx27.backend.committedHistory.clear();
            BYTE plain[256] = {};
            SetKeyboardState(plain);
            BOOL eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, 'N', 0, &eaten);
            svc27->OnKeyDown(&ctx27, 'N', 0, &eaten);
            eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, 'L', 0, &eaten);
            svc27->OnKeyDown(&ctx27, 'L', 0, &eaten);
            eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, '1', 0, &eaten);
            svc27->OnKeyDown(&ctx27, '1', 0, &eaten);
            std::wstring joined;
            for (const auto& s : ctx27.backend.committedHistory) joined += s;
            Expect(!joined.empty() && ctx27.backend.committedHistory.size() == 1 &&
                       svc27->engineSessionForTest() != nullptr &&
                       !svc27->engineSessionForTest()->isComposing() &&
                       svc27->engineSessionForTest()->isCandidateVisible(),
                   std::string("Section 27 (") + label + "): Quick commit opens AssociatedPhrase with single committed char");
            return joined;
        };

        // 27a. OnPreservedKey(GUID_KeyKeyPreservedKey_Symbol -> Ctrl+Alt+,) while AssociatedPhrase is open.
        {
            std::wstring first = commitFirstQuickCharWithAssoc("OnPreservedKey Ctrl+Alt+,");
            BOOL eaten = FALSE;
            svc27->OnPreservedKey(&ctx27, GUID_KeyKeyPreservedKey_Symbol, &eaten);
            std::wstring joined;
            for (const auto& s : ctx27.backend.committedHistory) joined += s;
            Expect(eaten == TRUE && joined == first &&
                       !svc27->engineSessionForTest()->isCandidateVisible() &&
                       !svc27->candidateWindowForTest().isVisible() &&
                       svc27->punctuationKeyboardWindowForTest().isVisible(),
                   "Section 27a: OnPreservedKey Ctrl+Alt+, must not duplicate committed char and must dismiss AssociatedPhrase");
            // Toggle punctuation keyboard closed.
            eaten = FALSE;
            svc27->OnPreservedKey(&ctx27, GUID_KeyKeyPreservedKey_Symbol, &eaten);
        }

        // 27b. OnKeyDown(Ctrl+Alt+,) while AssociatedPhrase is open.
        {
            std::wstring first = commitFirstQuickCharWithAssoc("OnKeyDown Ctrl+Alt+,");
            BYTE caKeys[256] = {};
            caKeys[VK_CONTROL] = 0x80;
            caKeys[VK_MENU] = 0x80;
            SetKeyboardState(caKeys);
            BOOL eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, VK_OEM_COMMA, 0, &eaten);
            svc27->OnKeyDown(&ctx27, VK_OEM_COMMA, 0, &eaten);
            std::wstring joined;
            for (const auto& s : ctx27.backend.committedHistory) joined += s;
            Expect(eaten == TRUE && joined == first &&
                       !svc27->engineSessionForTest()->isCandidateVisible() &&
                       !svc27->candidateWindowForTest().isVisible() &&
                       svc27->punctuationKeyboardWindowForTest().isVisible(),
                   "Section 27b: OnKeyDown Ctrl+Alt+, must not duplicate committed char and must dismiss AssociatedPhrase");
            SetKeyboardState(plainKeys27);
            BOOL escEaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, VK_ESCAPE, 0, &escEaten);
            svc27->OnKeyDown(&ctx27, VK_ESCAPE, 0, &escEaten);
        }

        // 27c. OnPreservedKey(GUID_KeyKeyPreservedKey_SymbolTable -> Ctrl+Alt+.) while AssociatedPhrase is open.
        {
            std::wstring first = commitFirstQuickCharWithAssoc("OnPreservedKey Ctrl+Alt+.");
            BOOL eaten = FALSE;
            svc27->OnPreservedKey(&ctx27, GUID_KeyKeyPreservedKey_SymbolTable, &eaten);
            std::wstring joined;
            for (const auto& s : ctx27.backend.committedHistory) joined += s;
            Expect(eaten == TRUE && joined == first &&
                       !svc27->engineSessionForTest()->isCandidateVisible() &&
                       !svc27->candidateWindowForTest().isVisible() &&
                       svc27->symbolWindowForTest().isVisible(),
                   "Section 27c: OnPreservedKey Ctrl+Alt+. must not duplicate committed char and must dismiss AssociatedPhrase");
            eaten = FALSE;
            svc27->OnPreservedKey(&ctx27, GUID_KeyKeyPreservedKey_SymbolTable, &eaten);
        }

        // 27d. Shift+Space both while AssociatedPhrase is open and after dismissing it (idle full-width toggle).
        {
            std::wstring first = commitFirstQuickCharWithAssoc("Shift+Space");
            BYTE shKeys[256] = {};
            shKeys[VK_SHIFT] = 0x80;
            SetKeyboardState(shKeys);
            BOOL eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, VK_SPACE, 0, &eaten);
            svc27->OnKeyDown(&ctx27, VK_SPACE, 0, &eaten);
            std::wstring joined1;
            for (const auto& s : ctx27.backend.committedHistory) joined1 += s;
            Expect(eaten == TRUE && joined1 == first,
                   "Section 27d-1: Shift+Space while AssociatedPhrase is visible must not duplicate committed char");

            // Dismiss AssociatedPhrase via Esc, then toggle full-width via Shift+Space while idle.
            SetKeyboardState(plainKeys27);
            BOOL escEaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, VK_ESCAPE, 0, &escEaten);
            svc27->OnKeyDown(&ctx27, VK_ESCAPE, 0, &escEaten);
            SetKeyboardState(shKeys);
            eaten = FALSE;
            svc27->OnTestKeyDown(&ctx27, VK_SPACE, 0, &eaten);
            svc27->OnKeyDown(&ctx27, VK_SPACE, 0, &eaten);
            std::wstring joined2;
            for (const auto& s : ctx27.backend.committedHistory) joined2 += s;
            Expect(eaten == TRUE && joined2 == first && svc27->engineSessionForTest()->isFullWidthMode(),
                   "Section 27d-2: Idle Shift+Space full-width toggle must not duplicate committed char");
            // Restore half-width.
            svc27->OnKeyDown(&ctx27, VK_SPACE, 0, &eaten);
            SetKeyboardState(plainKeys27);
        }

        // 27e. Floating Bar / LangBar direct punctuation keyboard & symbol window open while AssociatedPhrase is open.
        {
            std::wstring first = commitFirstQuickCharWithAssoc("FloatingBar PunctKeyboard");
            svc27->openPunctuationKeyboardFromLangBar();
            std::wstring joined;
            for (const auto& s : ctx27.backend.committedHistory) joined += s;
            Expect(joined == first &&
                       !svc27->engineSessionForTest()->isCandidateVisible() &&
                       !svc27->candidateWindowForTest().isVisible() &&
                       svc27->punctuationKeyboardWindowForTest().isVisible(),
                   "Section 27e-1: openPunctuationKeyboardFromLangBar dismisses AssociatedPhrase without duplicating commit");
            svc27->openPunctuationKeyboardFromLangBar();

            std::wstring first2 = commitFirstQuickCharWithAssoc("FloatingBar SymbolWindow");
            svc27->openSymbolPopupFromLangBar();
            std::wstring joined2;
            for (const auto& s : ctx27.backend.committedHistory) joined2 += s;
            Expect(joined2 == first2 &&
                       !svc27->engineSessionForTest()->isCandidateVisible() &&
                       !svc27->candidateWindowForTest().isVisible() &&
                       svc27->symbolWindowForTest().isVisible(),
                   "Section 27e-2: openSymbolPopupFromLangBar dismisses AssociatedPhrase without duplicating commit");
            svc27->openSymbolPopupFromLangBar();
        }

        svc27->OnSetFocus(nullptr, &doc27);
        svc27->Deactivate();
        svc27->Release();
        SetKeyboardState(savedKeys27);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 28. v1.0.32 (Issue #34): End-to-end TSF bare Shift raw-ASCII commit + English mode switch
    //     across inline ITfComposition, Floating Input Buffer fallback, and 1-key composition.
    {
        std::filesystem::path u28 = tempUser / "issue34_shift_raw_tsf";
        std::filesystem::create_directories(u28, ec);
        {
            std::ofstream p28(u28 / "com.keykeywin.KeyKey.plist", std::ios::binary);
            p28 << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>SmartCantonese</string>\n"
                << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>false</string>\n"
                << "  <key>CommitRawAsciiOnShiftToggle</key><string>true</string>\n"
                << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>false</string>\n"
                << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u28.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr tm28;
        auto* svc28 = new KeyKeyTextService();
        Expect(SUCCEEDED(svc28->ActivateEx(&tm28, 128, 0)),
               "Section 28: ActivateEx succeeds for Issue #34 TSF suite");

        BYTE savedKeys28[256] = {};
        GetKeyboardState(savedKeys28);
        BYTE plain28[256] = {};
        BYTE shift28[256] = {};
        shift28[VK_SHIFT] = 0x80;

        auto sendKey28 = [&](MockEditableTfContext& ctx, WPARAM vk) -> BOOL {
            SetKeyboardState(plain28);
            BOOL eaten = FALSE;
            svc28->OnTestKeyDown(&ctx, vk, 0, &eaten);
            if (eaten) {
                svc28->OnKeyDown(&ctx, vk, 0, &eaten);
            }
            return eaten;
        };

        auto tapShift28 = [&](MockEditableTfContext& ctx) {
            SetKeyboardState(shift28);
            BOOL dnEaten = FALSE;
            svc28->OnTestKeyDown(&ctx, VK_SHIFT, 0, &dnEaten);
            Expect(dnEaten == FALSE, "Section 28: OnTestKeyDown(VK_SHIFT) does not eat Shift");
            SetKeyboardState(plain28);
            BOOL upTestEaten = FALSE;
            svc28->OnTestKeyUp(&ctx, VK_SHIFT, 0, &upTestEaten);
            Expect(upTestEaten == TRUE, "Section 28: OnTestKeyUp(VK_SHIFT) eats bare Shift tap");
            BOOL upEaten = FALSE;
            svc28->OnKeyUp(&ctx, VK_SHIFT, 0, &upEaten);
            Expect(upEaten == TRUE, "Section 28: OnKeyUp(VK_SHIFT) handles bare Shift tap");
        };

        // 28a. Inline ITfComposition: type 'g','i','t' -> bare Shift replaces composition with "git",
        //      closes popups, enters English mode so 'h','u','b' pass through, 2nd Shift returns to Chinese.
        {
            MockEditableTfContext inlineCtx;
            inlineCtx.backend.provideActiveView = true;
            inlineCtx.backend.layoutRect = RECT{200, 200, 202, 222};
            MockSingleContextDocMgr inlineDoc(&inlineCtx);
            svc28->OnSetFocus(&inlineDoc, nullptr);

            Expect(sendKey28(inlineCtx, 'G') == TRUE &&
                       sendKey28(inlineCtx, 'I') == TRUE &&
                       sendKey28(inlineCtx, 'T') == TRUE,
                   "Section 28a: 'g','i','t' eaten into inline TSF composition");
            Expect(svc28->hasActiveCompositionForTest(),
                   "Section 28a: Inline ITfComposition active before Shift tap");

            tapShift28(inlineCtx);

            std::wstring committed;
            for (const auto& s : inlineCtx.backend.committedHistory) committed += s;
            Expect(committed == L"git" &&
                       !svc28->hasActiveCompositionForTest() &&
                       !svc28->candidateWindowForTest().isVisible() &&
                       svc28->isAlphanumericMode(),
                   "Section 28a: Bare Shift replaces inline composition with 'git', closes popups, enters English mode");
            Expect(sendKey28(inlineCtx, 'H') == FALSE &&
                       sendKey28(inlineCtx, 'U') == FALSE &&
                       sendKey28(inlineCtx, 'B') == FALSE,
                   "Section 28a: Subsequent 'h','u','b' pass straight through in English mode");

            tapShift28(inlineCtx);
            Expect(!svc28->isAlphanumericMode(),
                   "Section 28a: Second bare Shift returns cleanly to Chinese mode");
            svc28->OnSetFocus(nullptr, &inlineDoc);
        }

        // 28b. Floating Input Buffer fallback (`StartComposition` rejected) + 1-key composition + immediate Shift tap.
        {
            MockEditableTfContext floatCtx;
            floatCtx.backend.rejectStartCompositionNullOk = true;
            floatCtx.backend.provideActiveView = true;
            floatCtx.backend.layoutRect = RECT{260, 240, 262, 262};
            MockSingleContextDocMgr floatDoc(&floatCtx);
            svc28->OnSetFocus(&floatDoc, nullptr);

            Expect(sendKey28(floatCtx, 'G') == TRUE,
                   "Section 28b: Single key 'g' eaten in floating input buffer context");
            Expect(svc28->isUsingFloatingInputBufferForTest() &&
                       svc28->inputBufferWindowForTest().isVisible(),
                   "Section 28b: Floating input buffer visible on 1st keystroke");

            tapShift28(floatCtx);

            std::wstring committed;
            for (const auto& s : floatCtx.backend.committedHistory) committed += s;
            Expect(committed == L"g" &&
                       !svc28->isUsingFloatingInputBufferForTest() &&
                       !svc28->inputBufferWindowForTest().isVisible() &&
                       !svc28->candidateWindowForTest().isVisible() &&
                       svc28->isAlphanumericMode(),
                   "Section 28b: 1-key floating-buffer composition + bare Shift commits 'g', hides popups, enters English mode");
            tapShift28(floatCtx);
            svc28->OnSetFocus(nullptr, &floatDoc);
        }

        svc28->Deactivate();
        svc28->Release();
        SetKeyboardState(savedKeys28);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
    }

    // 29. v1.0.35 UiHostProtocol v2 optional candidateAnnotations tail + BlendedMixed badge `混`
    {
        CandidateWindowData src;
        src.headerText = L"tlw";
        src.candidates = {L"\u5718", L"\u9285\u947C\u7063", L"tlw"};
        src.candidateAnnotations = {L"tlw \u00B7 \u5009", L"tlw \u00B7 \u7CB5", L"EN"};
        src.selectionKeys = {L'1', L'2', L'3'};
        src.highlightedIndex = 0;
        src.currentPage = 0;
        src.pageCount = 1;
        src.horizontal = false;
        src.fontSizePt = 14;
        src.themeMode = "Light";
        RECT caretSrc = {100, 120, 102, 142};

        // 29a. Round-trip with trailing candidateAnnotations tail
        UiHostWireWriter wFull(UiHostCommand::UpdateCandidate);
        wFull.writeCandidateData(src);
        wFull.writeRect(caretSrc);
        wFull.writeBool(true);
        wFull.writeCandidateAnnotationsTail(src);
        Expect(wFull.ok(), "Section 29a: UiHostWireWriter encodes UpdateCandidate with annotations tail");

        UiHostWireReader rFull(wFull.bytes().data(), wFull.bytes().size());
        UiHostCommand cmd = UiHostCommand::HideAll;
        CandidateWindowData dst;
        RECT caretDst = {};
        bool useBuf = false;
        Expect(rFull.readHeader(cmd) && cmd == UiHostCommand::UpdateCandidate &&
               rFull.readCandidateData(dst) && rFull.readRect(caretDst) && rFull.readBool(useBuf) &&
               rFull.readCandidateAnnotationsTail(dst) &&
               dst.candidateAnnotations == src.candidateAnnotations &&
               dst.headerText == L"tlw" && useBuf,
               "Section 29a: UiHostWireReader round-trips optional candidateAnnotations tail cleanly");

        // 29b. Backward compatibility: pre-v1.0.35 packet without trailing tail decodes cleanly with empty annotations
        UiHostWireWriter wLegacy(UiHostCommand::UpdateCandidate);
        wLegacy.writeCandidateData(src);
        wLegacy.writeRect(caretSrc);
        wLegacy.writeBool(false);
        UiHostWireReader rLegacy(wLegacy.bytes().data(), wLegacy.bytes().size());
        UiHostCommand legCmd = UiHostCommand::HideAll;
        CandidateWindowData legDst;
        RECT legCaret = {};
        bool legBuf = true;
        Expect(rLegacy.readHeader(legCmd) && legCmd == UiHostCommand::UpdateCandidate &&
               rLegacy.readCandidateData(legDst) && rLegacy.readRect(legCaret) && rLegacy.readBool(legBuf) &&
               rLegacy.readCandidateAnnotationsTail(legDst) &&
               legDst.candidateAnnotations.empty() && !legBuf,
               "Section 29b: Pre-v1.0.35 UpdateCandidate packet without annotations tail remains 100% compatible");

        // 29c. Annotated CandidateWindow layout width grows cleanly in both Vertical & Horizontal modes
        CandidateWindow cwAudit;
        int wNoAnn = 0, hNoAnn = 0, wAnn = 0, hAnn = 0;
        CandidateWindowData plainVert = src;
        plainVert.candidateAnnotations.clear();
        cwAudit.configureForRenderAudit(plainVert, 96, 1200, wNoAnn, hNoAnn);
        cwAudit.configureForRenderAudit(src, 96, 1200, wAnn, hAnn);
        Expect(wAnn > wNoAnn && hAnn == hNoAnn,
               "Section 29c: Annotated vertical CandidateWindow widens for right-aligned annotations without inflating height");

        CandidateWindowData plainHoriz = plainVert;
        plainHoriz.horizontal = true;
        CandidateWindowData annHoriz = src;
        annHoriz.horizontal = true;
        int hwNoAnn = 0, hhNoAnn = 0, hwAnn = 0, hhAnn = 0;
        cwAudit.configureForRenderAudit(plainHoriz, 96, 1200, hwNoAnn, hhNoAnn);
        cwAudit.configureForRenderAudit(annHoriz, 96, 1200, hwAnn, hhAnn);
        Expect(hwAnn > hwNoAnn && hhAnn == hhNoAnn,
               "Section 29c: Annotated horizontal CandidateWindow allocates compact tag width cleanly");

        // 29d. KeyKeyTextService BlendedMixed badge glyph is `混` (\u6DF7)
        std::filesystem::path u29 = tempUser / "v1035_blended_badge_tsf";
        std::filesystem::create_directories(u29, ec);
        {
            std::ofstream p29(u29 / "com.keykeywin.KeyKey.plist", std::ios::binary);
            p29 << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                << "<plist version=\"1.0\"><dict>\n"
                << "  <key>PrimaryInputMethod</key><string>BlendedMixed</string>\n"
                << "</dict></plist>\n";
        }
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u29.wstring().c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();
        MockThreadMgr tm29;
        auto* svc29 = new KeyKeyTextService();
        Expect(SUCCEEDED(svc29->ActivateEx(&tm29, 129, 0)), "Section 29d: ActivateEx succeeds for BlendedMixed badge check");
        Expect(svc29->currentModeBadgeGlyph() == L"\u6DF7",
               "Section 29d: BlendedMixed LangBar/FloatingBar badge glyph is 混");
        svc29->Deactivate();
        svc29->Release();
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);

        // 29e. v1.0.37 CandidateWindow caches DirectWrite widths from computeLayout across matching-DPI paints,
        //      renders byte-for-byte identical pixels compared to live measurement, and falls back cleanly at mismatched DPI.
        {
            IWICImagingFactory* wic29 = nullptr;
            ID2D1Factory* d2d29 = nullptr;
            HRESULT hrW = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_IWICImagingFactory, reinterpret_cast<void**>(&wic29));
            HRESULT hrD = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d29);
            Expect(SUCCEEDED(hrW) && wic29 != nullptr && SUCCEEDED(hrD) && d2d29 != nullptr,
                   "Section 29e: WIC + D2D factories initialized for CandidateWindow cache audit");
            if (wic29 && d2d29) {
                auto renderOffscreen = [&](CandidateWindow& cw, int w, int h, UINT renderDpi,
                                           std::vector<uint8_t>& outPixels) -> bool {
                    outPixels.clear();
                    if (w <= 0 || h <= 0) {
                        return false;
                    }
                    IWICBitmap* bmp = nullptr;
                    if (FAILED(wic29->CreateBitmap(static_cast<UINT>(w), static_cast<UINT>(h),
                                                   GUID_WICPixelFormat32bppPBGRA,
                                                   WICBitmapCacheOnDemand, &bmp)) || !bmp) {
                        return false;
                    }
                    auto props = D2D1::RenderTargetProperties(
                        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                        96.0f, 96.0f);
                    ID2D1RenderTarget* rt = nullptr;
                    bool ok = false;
                    if (SUCCEEDED(d2d29->CreateWicBitmapRenderTarget(bmp, props, &rt)) && rt) {
                        cw.renderToTarget(rt, static_cast<float>(w), static_cast<float>(h), renderDpi, true);
                        rt->Release();
                        WICRect fullRc = {0, 0, w, h};
                        IWICBitmapLock* lock = nullptr;
                        if (SUCCEEDED(bmp->Lock(&fullRc, WICBitmapLockRead, &lock)) && lock) {
                            UINT stride = 0, bufSize = 0;
                            BYTE* ptr = nullptr;
                            const size_t rowBytes = static_cast<size_t>(w) * 4;
                            if (SUCCEEDED(lock->GetStride(&stride)) &&
                                SUCCEEDED(lock->GetDataPointer(&bufSize, &ptr)) &&
                                ptr != nullptr &&
                                stride >= rowBytes &&
                                static_cast<size_t>(bufSize) >= static_cast<size_t>(stride) * static_cast<size_t>(h - 1) + rowBytes) {
                                outPixels.resize(rowBytes * static_cast<size_t>(h));
                                for (int y = 0; y < h; ++y) {
                                    std::memcpy(outPixels.data() + static_cast<size_t>(y) * rowBytes,
                                                ptr + static_cast<size_t>(y) * static_cast<size_t>(stride),
                                                rowBytes);
                                }
                                ok = true;
                            }
                            lock->Release();
                        }
                    }
                    bmp->Release();
                    return ok;
                };
                auto countInkPixels = [](const std::vector<uint8_t>& px) -> size_t {
                    if (px.size() < 4) return 0;
                    const uint8_t b0 = px[0], g0 = px[1], r0 = px[2], a0 = px[3];
                    size_t diff = 0;
                    for (size_t i = 0; i + 3 < px.size(); i += 4) {
                        if (px[i] != b0 || px[i + 1] != g0 || px[i + 2] != r0 || px[i + 3] != a0) {
                            ++diff;
                        }
                    }
                    return diff;
                };

                auto countInteriorGlyphInkPixels = [](const std::vector<uint8_t>& px, int w, int h,
                                                      int x0, int y0, int x1, int y1) -> size_t {
                    if (w <= 0 || h <= 0 || px.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) {
                        return 0;
                    }
                    int cx0 = std::max(0, std::min(x0, w - 1));
                    int cy0 = std::max(0, std::min(y0, h - 1));
                    int cx1 = std::max(cx0, std::min(x1, w));
                    int cy1 = std::max(cy0, std::min(y1, h));
                    if (cx1 <= cx0 || cy1 <= cy0) return 0;
                    const size_t bgIdx = (static_cast<size_t>(cy1 - 1) * static_cast<size_t>(w) +
                                          static_cast<size_t>(cx1 - 1)) * 4;
                    const int bgB = px[bgIdx], bgG = px[bgIdx + 1], bgR = px[bgIdx + 2];
                    size_t ink = 0;
                    for (int y = cy0; y < cy1; ++y) {
                        for (int x = cx0; x < cx1; ++x) {
                            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) +
                                                static_cast<size_t>(x)) * 4;
                            const int dr = std::abs(static_cast<int>(px[idx + 2]) - bgR);
                            const int dg = std::abs(static_cast<int>(px[idx + 1]) - bgG);
                            const int db = std::abs(static_cast<int>(px[idx]) - bgB);
                            if (dr + dg + db > 60) {
                                ++ink;
                            }
                        }
                    }
                    return ink;
                };

                CandidateWindow cwCache;
                int cwW = 0, cwH = 0;
                std::vector<uint8_t> vertCachedPx, vertLivePx, vertMismatchPx;
                cwCache.configureForRenderAudit(src, 96, 1200, cwW, cwH);
                Expect(cwCache.cachedItemMetricsCountForTest() == src.candidates.size(),
                       "Section 29e: Vertical annotated computeLayout caches metrics for every candidate");
                Expect(renderOffscreen(cwCache, cwW, cwH, 96, vertCachedPx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 0 &&
                       countInkPixels(vertCachedPx) > 100 &&
                       countInteriorGlyphInkPixels(vertCachedPx, cwW, cwH, 36, cwH / 2, cwW - 12, cwH - 12) > 50,
                       "Section 29e: Matching-DPI vertical annotated renderToTarget allocates 0 extra TextLayouts with unhighlighted interior candidate glyph ink");

                // Clear cached metrics and re-render at the exact same DPI -> live fallback must produce identical pixels.
                cwCache.clearCachedItemMetricsForTest();
                Expect(renderOffscreen(cwCache, cwW, cwH, 96, vertLivePx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 2 * src.candidates.size() &&
                       vertCachedPx == vertLivePx,
                       "Section 29e: Cached vertical annotated pixels match live-fallback measurement byte-for-byte");

                // Restore cache and verify out-of-band mismatched DPI falls back cleanly to live CreateTextLayout measurement.
                cwCache.configureForRenderAudit(src, 96, 1200, cwW, cwH);
                Expect(renderOffscreen(cwCache, cwW, cwH, 144, vertMismatchPx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 2 * src.candidates.size() &&
                       countInkPixels(vertMismatchPx) > 100,
                       "Section 29e: Mismatched-DPI vertical annotated renderToTarget falls back cleanly to live measurement");

                // Horizontal 144 DPI annotated cache hit must also match live-fallback pixels byte-for-byte.
                std::vector<uint8_t> horizCachedPx, horizLivePx;
                cwCache.configureForRenderAudit(annHoriz, 144, 1800, cwW, cwH);
                Expect(cwCache.cachedItemMetricsCountForTest() == annHoriz.candidates.size() &&
                       renderOffscreen(cwCache, cwW, cwH, 144, horizCachedPx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 0 &&
                       countInkPixels(horizCachedPx) > 100 &&
                       countInteriorGlyphInkPixels(horizCachedPx, cwW, cwH, cwW / 2, 10, cwW - 40, cwH - 10) > 50,
                       "Section 29e: Matching-DPI horizontal annotated renderToTarget allocates 0 extra TextLayouts with unhighlighted interior candidate glyph ink");
                cwCache.clearCachedItemMetricsForTest();
                Expect(renderOffscreen(cwCache, cwW, cwH, 144, horizLivePx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 2 * annHoriz.candidates.size() &&
                       horizCachedPx == horizLivePx,
                       "Section 29e: Cached horizontal annotated pixels match live-fallback measurement byte-for-byte");

                // Unannotated vertical render allocates 0 extra TextLayouts and paints non-empty ink.
                std::vector<uint8_t> plainPx;
                cwCache.configureForRenderAudit(plainVert, 96, 1200, cwW, cwH);
                Expect(renderOffscreen(cwCache, cwW, cwH, 96, plainPx) &&
                       cwCache.lastRenderLayoutAllocCountForTest() == 0 &&
                       countInkPixels(plainPx) > 100 &&
                       countInteriorGlyphInkPixels(plainPx, cwW, cwH, 36, cwH / 2, cwW - 12, cwH - 12) > 50 &&
                       plainPx != vertCachedPx,
                       "Section 29e: Unannotated renderToTarget allocates 0 extra TextLayouts with unhighlighted interior candidate glyph ink and differs from annotated render");
            }
            if (d2d29) d2d29->Release();
            if (wic29) wic29->Release();
        }

        // 29f. v1.0.37 SharedInstance post-eviction warm-rebind contract:
        //      Evicted (.keykey_evicted) data directories are never warm-cached, while a rebound
        //      healthy ActiveRuntimeDir stays warm-cached across activations even when activeEvict==false.
        {
            std::filesystem::path evictBase = tempUser / L"evict_warm_rebind_29f";
            std::filesystem::path oldRt = evictBase / L"runtime-old";
            std::filesystem::path newRt = evictBase / L"runtime-new";
            std::filesystem::path u29f = evictBase / L"user";
            std::filesystem::create_directories(oldRt / L"Databases", ec);
            std::filesystem::create_directories(newRt / L"Databases", ec);
            std::filesystem::create_directories(u29f, ec);
            std::filesystem::path srcKlm = std::filesystem::path(dataDir) / L"Databases" / L"KeyKeyLexicon.klm";
            if (std::filesystem::exists(srcKlm, ec)) {
                std::filesystem::copy_file(srcKlm, oldRt / L"Databases" / L"KeyKeyLexicon.klm",
                                           std::filesystem::copy_options::overwrite_existing, ec);
                std::filesystem::copy_file(srcKlm, newRt / L"Databases" / L"KeyKeyLexicon.klm",
                                           std::filesystem::copy_options::overwrite_existing, ec);
                {
                    std::ofstream evMarker(oldRt / L".keykey_evicted", std::ios::binary | std::ios::trunc);
                    evMarker << "1";
                }
                Expect(!KeyKeyEngineRuntime::IsDataDirectoryHealthy(oldRt.wstring()),
                       "Section 29f: .keykey_evicted directory reports IsDataDirectoryHealthy == false");
                Expect(KeyKeyEngineRuntime::IsDataDirectoryHealthy(newRt.wstring()),
                       "Section 29f: non-evicted runtime directory reports IsDataDirectoryHealthy == true");

                KeyKeyEngineRuntime::EvictSharedInstance();
                SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u29f.wstring().c_str());
                SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", oldRt.wstring().c_str());
                auto oldSp1 = KeyKeyEngineRuntime::SharedInstance(nullptr);
                auto oldSp2 = KeyKeyEngineRuntime::SharedInstance(nullptr);
                Expect(oldSp1 != nullptr && oldSp2 != nullptr && oldSp1.get() != oldSp2.get(),
                       "Section 29f: SharedInstance never warm-caches an evicted runtime directory");
                oldSp1.reset();
                oldSp2.reset();

                SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", newRt.wstring().c_str());
                auto newSp1 = KeyKeyEngineRuntime::SharedInstance(nullptr);
                auto newSp2 = KeyKeyEngineRuntime::SharedInstance(nullptr);
                Expect(newSp1 != nullptr && newSp2 != nullptr && newSp1.get() == newSp2.get(),
                       "Section 29f: SharedInstance keeps a healthy rebound runtime directory warm-cached");
                newSp1.reset();
                newSp2.reset();
                KeyKeyEngineRuntime::EvictSharedInstance();
                SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
                SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
            }
            std::filesystem::remove_all(evictBase, ec);
        }

        // 29g. v1.0.38 BlendedMixed horizontal dynamic remaining-radical hint (`+金·倉`, `譯·粵`)
        //      and TSF OnTestKeyDown idle post-digit `12:30` / `3.14` half-width pass-through vs Chinese `。`.
        {
            CandidateWindowData hintHoriz = src;
            hintHoriz.horizontal = true;
            hintHoriz.candidates = {L"\u9821", L"\u4F46\u4FC2", L"gpt4"};
            hintHoriz.candidateAnnotations = {
                L"grmbc (+\u91D1) \u00B7 \u5009",
                L"but \u00B7 \u82F1\u8B6F\u00B7\u7CB5",
                L"EN"
            };
            CandidateWindow cwHint;
            int hw = 0, hh = 0;
            cwHint.configureForRenderAudit(hintHoriz, 96, 1200, hw, hh);
            Expect(cwHint.cachedFormattedAnnotationForTest(0) == L"+\u91D1\u00B7\u5009" &&
                   cwHint.cachedFormattedAnnotationForTest(1) == L"\u8B6F\u00B7\u7CB5" &&
                   cwHint.cachedFormattedAnnotationForTest(2) == L"EN",
                   "Section 29g: Horizontal CandidateWindow formats '+金·倉', '譯·粵', and 'EN' compactly");

            std::filesystem::path u29g = tempUser / L"v1038_blended_passthrough_tsf";
            std::filesystem::create_directories(u29g, ec);
            {
                std::ofstream p29g(u29g / L"com.keykeywin.KeyKey.plist", std::ios::binary | std::ios::trunc);
                p29g << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                     << "<plist version=\"1.0\"><dict>\n"
                     << "  <key>PrimaryInputMethod</key><string>BlendedMixed</string>\n"
                     << "</dict></plist>\n";
            }
            BYTE savedKeys29g[256] = {};
            GetKeyboardState(savedKeys29g);
            BYTE plain29g[256] = {};
            BYTE shift29g[256] = {};
            shift29g[VK_SHIFT] = 0x80;
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u29g.wstring().c_str());
            KeyKeyEngineRuntime::EvictSharedInstance();

            MockThreadMgr tm29g;
            MockEditableTfContext ctx29g;
            MockSingleContextDocMgr doc29g(&ctx29g);
            tm29g.focusedDocMgr = &doc29g;
            auto* svc29g = new KeyKeyTextService();
            Expect(SUCCEEDED(svc29g->ActivateEx(&tm29g, 1298, 0)),
                   "Section 29g: ActivateEx succeeds for v1.0.38 BlendedMixed pass-through TSF check");
            svc29g->OnSetFocus(&doc29g, nullptr);

            // Typing `12:30` when idle: digits pass through (`*pfEaten == FALSE`), then `:` also passes through!
            SetKeyboardState(plain29g);
            BOOL eaten = TRUE;
            svc29g->OnTestKeyDown(&ctx29g, '1', 0, &eaten);
            Expect(eaten == FALSE, "Section 29g: Idle '1' passes through");
            eaten = TRUE;
            svc29g->OnTestKeyDown(&ctx29g, '2', 0, &eaten);
            Expect(eaten == FALSE, "Section 29g: Idle '2' passes through");
            SetKeyboardState(shift29g);
            eaten = TRUE;
            svc29g->OnTestKeyDown(&ctx29g, VK_OEM_1, 0, &eaten);
            Expect(eaten == FALSE, "Section 29g: Idle ':' after '12' passes through half-width (12:30)");

            // Typing `3.14` when idle: `3` passes through, then `.` passes through half-width!
            SetKeyboardState(plain29g);
            eaten = TRUE;
            svc29g->OnTestKeyDown(&ctx29g, '3', 0, &eaten);
            Expect(eaten == FALSE, "Section 29g: Idle '3' passes through");
            eaten = TRUE;
            svc29g->OnTestKeyDown(&ctx29g, VK_OEM_PERIOD, 0, &eaten);
            Expect(eaten == FALSE, "Section 29g: Idle '.' after '3' passes through half-width (3.14)");

            // After committing Chinese (`oi` + '1' -> `伐`, since multi-page Space defaults to NextPage), `.` is eaten and commits full-width `。`!
            ctx29g.backend.committedHistory.clear();
            for (WPARAM vk : {WPARAM('O'), WPARAM('I'), WPARAM('1')}) {
                eaten = FALSE;
                svc29g->OnTestKeyDown(&ctx29g, vk, 0, &eaten);
                Expect(eaten == TRUE, "Section 29g: BlendedMixed 'oi'+'1' eaten");
                svc29g->OnKeyDown(&ctx29g, vk, 0, &eaten);
            }
            eaten = FALSE;
            svc29g->OnTestKeyDown(&ctx29g, VK_OEM_PERIOD, 0, &eaten);
            Expect(eaten == TRUE, "Section 29g: Idle '.' after Chinese commit is eaten for full-width 。");
            svc29g->OnKeyDown(&ctx29g, VK_OEM_PERIOD, 0, &eaten);
            std::wstring joined29g;
            for (const auto& s : ctx29g.backend.committedHistory) joined29g += s;
            Expect(joined29g == L"\u4F10\u3002",
                   "Section 29g: Chinese commit followed by '.' outputs 伐。");

            svc29g->OnSetFocus(nullptr, &doc29g);
            svc29g->Deactivate();
            svc29g->Release();
            SetKeyboardState(savedKeys29g);
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
            std::filesystem::remove_all(u29g, ec);
        }

        // 29g (v1.1.1): Word-Selector Structural Cure & Peer-Review TSF Verification Suite
        {
            // (a) [CRITICAL-5]: Invoking KeyKeyTsfTests.exe with flag-only args (`--dump-ui-audit <tmp>`)
            //     must return exit code 1 cleanly without dereferencing null session/DLL (zero 0xC0000005 crash).
            wchar_t selfExe[MAX_PATH] = {};
            DWORD exeLen = GetModuleFileNameW(nullptr, selfExe, MAX_PATH);
            if (exeLen > 0 && exeLen < MAX_PATH) {
                std::wstring cmd = L"\"" + std::wstring(selfExe) + L"\" --dump-ui-audit \"" +
                                   (tempUser / L"bad_cli_audit").wstring() + L"\"";
                std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
                cmdBuf.push_back(L'\0');
                STARTUPINFOW si = {};
                si.cb = sizeof(si);
                PROCESS_INFORMATION pi = {};
                BOOL started = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                                              CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
                DWORD exitCode = 0xFFFFFFFF;
                if (started) {
                    WaitForSingleObject(pi.hProcess, 15000);
                    GetExitCodeProcess(pi.hProcess, &exitCode);
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                }
                Expect(started && exitCode == 1,
                       "Section 29g (v1.1.1): KeyKeyTsfTests.exe --dump-ui-audit without positional args exits cleanly with code 1");
            }

            std::filesystem::path u111 = tempUser / L"v111_word_selector_tsf";
            std::filesystem::create_directories(u111, ec);
            {
                std::ofstream p111(u111 / L"com.keykeywin.KeyKey.plist", std::ios::binary | std::ios::trunc);
                p111 << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                     << "<plist version=\"1.0\"><dict>\n"
                     << "  <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\n"
                     << "  <key>EnableEnglishTranslation</key><string>false</string>\n"
                     << "</dict></plist>\n";
            }
            BYTE savedKeys111[256] = {};
            GetKeyboardState(savedKeys111);
            BYTE plain111[256] = {};
            SetKeyboardState(plain111);
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u111.wstring().c_str());
            KeyKeyEngineRuntime::EvictSharedInstance();

            // (b) Chromium [0,0]->[0,0] (`selChanged == FALSE`) OnEndEdit InputScope recovery +
            //     read-only IS_PASSWORD preedit scrubbing & async EndComposition cleanup.
            {
                struct MockNoSelChangeEditRecord final : public ITfEditRecord {
                    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
                        if (!ppv) return E_INVALIDARG;
                        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditRecord)) {
                            *ppv = static_cast<ITfEditRecord*>(this);
                            return S_OK;
                        }
                        *ppv = nullptr;
                        return E_NOINTERFACE;
                    }
                    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
                    STDMETHODIMP_(ULONG) Release() override { return 1; }
                    STDMETHODIMP GetSelectionStatus(BOOL* pfChanged) override {
                        if (pfChanged) *pfChanged = FALSE;
                        return S_OK;
                    }
                    STDMETHODIMP GetTextAndPropertyUpdates(DWORD, const GUID**, ULONG, IEnumTfRanges** ppEnum) override {
                        if (ppEnum) *ppEnum = nullptr;
                        return E_NOTIMPL;
                    }
                } noSelChangeRec;

                MockThreadMgr tm111;
                MockEditableTfContext ctx111;
                ctx111.exposeInputScope = true;
                ctx111.inputScopeProp.scope = IS_PASSWORD;
                MockSingleContextDocMgr doc111(&ctx111);
                tm111.focusedDocMgr = &doc111;

                auto* svc111 = new KeyKeyTextService();
                Expect(SUCCEEDED(svc111->ActivateEx(&tm111, 1111, 0)),
                       "Section 29g (v1.1.1): ActivateEx succeeds for Chromium OnEndEdit & TF_S_ASYNC suite");
                svc111->OnSetFocus(&doc111, nullptr);

                BOOL eaten = TRUE;
                svc111->OnTestKeyDown(&ctx111, 'N', 0, &eaten);
                bool cachedPwd = false;
                Expect(eaten == FALSE && svc111->hasCachedInputScopeForTest(&ctx111, &cachedPwd) && cachedPwd,
                       "Section 29g (v1.1.1): Initial IS_PASSWORD context caches password fail-closed");

                // Chromium moves from empty <input type="password"> [0,0] to empty <input type="text"> [0,0]
                // with GetSelectionStatus(*pfChanged == FALSE) while TF_ES_SYNC is blocked.
                ctx111.backend.blockSyncAndQueueAsync = true;
                ctx111.inputScopeProp.scope = IS_DEFAULT;
                svc111->OnEndEdit(&ctx111, 1, &noSelChangeRec);
                bool afterNoSelPwd = true;
                eaten = FALSE;
                svc111->OnTestKeyDown(&ctx111, 'N', 0, &eaten);
                Expect(svc111->hasCachedInputScopeForTest(&ctx111, &afterNoSelPwd) && !afterNoSelPwd && eaten == TRUE,
                       "Section 29g (v1.1.1): OnEndEdit(selChanged==FALSE, ecReadOnly=1) clears sticky Chromium [0,0]->[0,0] IS_PASSWORD");

                // Start live inline composition ("ngo" -> 我), then flip to IS_PASSWORD inside read-only OnEndEdit:
                // must scrub preedit text via async write cleanup and drop active composition cleanly.
                ctx111.backend.blockSyncAndQueueAsync = false;
                for (WPARAM vk : {WPARAM('N'), WPARAM('G'), WPARAM('O')}) {
                    eaten = FALSE;
                    svc111->OnTestKeyDown(&ctx111, vk, 0, &eaten);
                    svc111->OnKeyDown(&ctx111, vk, 0, &eaten);
                }
                Expect(svc111->hasActiveCompositionForTest() &&
                       !ctx111.backend.currentComposingText.empty() &&
                       svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): Relaxhk 'ngo' established live inline preedit and CandidateWindow");

                ctx111.backend.blockSyncAndQueueAsync = true;
                ctx111.inputScopeProp.scope = IS_PASSWORD;
                svc111->OnEndEdit(&ctx111, 1, &noSelChangeRec);
                Expect(svc111->engineSessionForTest() && !svc111->engineSessionForTest()->isComposing() &&
                       !svc111->candidateWindowForTest().isVisible() &&
                       !ctx111.backend.queuedAsyncSessions.empty(),
                       "Section 29g (v1.1.1): Read-only OnEndEdit IS_DEFAULT->IS_PASSWORD hides CandidateWindow and queues async preedit scrub");
                while (!ctx111.backend.queuedAsyncSessions.empty()) {
                    ctx111.backend.drainOldestAsyncSession();
                }
                Expect(ctx111.backend.currentComposingText.empty() && !svc111->hasActiveCompositionForTest(),
                       "Section 29g (v1.1.1): Draining read-only IS_PASSWORD async cleanup scrubs preedit text and ends composition");

                // (c) TF_S_ASYNC synchronous CandidateWindow presentation + state-mutating !needsEdit Escape generation bump.
                ctx111.inputScopeProp.scope = IS_DEFAULT;
                svc111->OnEndEdit(&ctx111, 1, &noSelChangeRec);
                ctx111.backend.blockSyncAndQueueAsync = true;
                KeyKeyStepResult asyncCandStep;
                asyncCandStep.handled = true;
                asyncCandStep.composingText = L"ngo";
                asyncCandStep.readingRangeUtf16 = {0, 3};
                asyncCandStep.candidateVisible = true;
                asyncCandStep.candidates = {L"\u6211", L"\u9913"};
                asyncCandStep.allCandidates = asyncCandStep.candidates;
                asyncCandStep.candidatesPerPage = 9;
                asyncCandStep.pageCount = 1;
                HRESULT hrAsyncShow = svc111->applyStepResultForTest(&ctx111, asyncCandStep);
                Expect(SUCCEEDED(hrAsyncShow) &&
                       svc111->pendingAsyncEditCountForTest() > 0 &&
                       svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): applyStepResult presents CandidateWindow synchronously under TF_S_ASYNC before callback drain");

                // State-mutating !needsEdit clear (Escape) while async edit is still queued must hide
                // CandidateWindow AND bump m_editGeneration so draining stale session cannot resurrect it!
                KeyKeyStepResult cancelStep;
                cancelStep.handled = true;
                cancelStep.candidateVisible = false;
                svc111->applyStepResultForTest(&ctx111, cancelStep);
                Expect(!svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): Cancel step hides CandidateWindow immediately while async edit pending");
                while (!ctx111.backend.queuedAsyncSessions.empty()) {
                    ctx111.backend.drainOldestAsyncSession();
                }
                Expect(!svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): Draining stale queued TF_S_ASYNC callback after !needsEdit cancel does not resurrect CandidateWindow");

                // (d) ITfKeyEventSink::OnSetFocus(FALSE -> TRUE) restores active CandidateWindow without OnSetThreadFocus.
                ctx111.backend.blockSyncAndQueueAsync = false;
                for (WPARAM vk : {WPARAM('N'), WPARAM('G'), WPARAM('O')}) {
                    eaten = FALSE;
                    svc111->OnTestKeyDown(&ctx111, vk, 0, &eaten);
                    svc111->OnKeyDown(&ctx111, vk, 0, &eaten);
                }
                Expect(svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): CandidateWindow visible prior to ITfKeyEventSink::OnSetFocus(FALSE)");
                svc111->OnSetFocus(FALSE);
                Expect(!svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): ITfKeyEventSink::OnSetFocus(FALSE) hides CandidateWindow");
                svc111->OnSetFocus(TRUE);
                Expect(svc111->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): ITfKeyEventSink::OnSetFocus(TRUE) restores active CandidateWindow symmetrically");

                // (e) OnCompositionTerminated flushes non-empty m_pendingCommitText via ecWrite before clearing.
                ctx111.backend.blockSyncAndQueueAsync = true;
                KeyKeyStepResult pendingCommitStep;
                pendingCommitStep.handled = true;
                pendingCommitStep.committedText = L"\u6E2C\u8A66\u9001\u51FA";
                svc111->applyStepResultForTest(&ctx111, pendingCommitStep);
                Expect(svc111->pendingCommitText() == L"\u6E2C\u8A66\u9001\u51FA" &&
                       ctx111.lastStartedComposition != nullptr,
                       "Section 29g (v1.1.1): Queued async commit staged m_pendingCommitText over active composition");
                svc111->OnCompositionTerminated(1, ctx111.lastStartedComposition);
                Expect(ctx111.backend.currentComposingText == L"\u6E2C\u8A66\u9001\u51FA" &&
                       svc111->pendingCommitText().empty() &&
                       !svc111->hasActiveCompositionForTest(),
                       "Section 29g (v1.1.1): OnCompositionTerminated flushes m_pendingCommitText via ecWrite before clearing");
                while (!ctx111.backend.queuedAsyncSessions.empty()) {
                    ctx111.backend.drainOldestAsyncSession();
                }

                svc111->OnSetFocus(nullptr, &doc111);
                svc111->Deactivate();
                svc111->Release();
            }

            // (f) Desktop activateFlags==0 ignores BeginUIElement *pbShow=FALSE while honoring explicit Show(FALSE/TRUE),
            //     whereas UILess TF_TMF_UIELEMENTENABLEDONLY honors *pbShow=FALSE.
            {
                MockThreadMgr tmDesk;
                tmDesk.initialBeginShow = FALSE;
                MockEditableTfContext ctxDesk;
                auto* svcDesk = new KeyKeyTextService();
                Expect(SUCCEEDED(svcDesk->ActivateEx(&tmDesk, 1112, 0)),
                       "Section 29g (v1.1.1): Desktop ActivateEx succeeds with initialBeginShow=FALSE");
                KeyKeyStepResult cStep;
                cStep.handled = true;
                cStep.composingText = L"ngo";
                cStep.candidateVisible = true;
                cStep.candidates = {L"\u6211", L"\u9913"};
                cStep.allCandidates = cStep.candidates;
                cStep.candidatesPerPage = 9;
                cStep.pageCount = 1;
                svcDesk->applyStepResultForTest(&ctxDesk, cStep);
                Expect(svcDesk->candidateWindowForTest().isVisible() && tmDesk.activeUIElement != nullptr,
                       "Section 29g (v1.1.1): Desktop mode ignores BeginUIElement *pbShow=FALSE hijack and shows CandidateWindow");
                Expect(SUCCEEDED(tmDesk.activeUIElement->Show(FALSE)) && !svcDesk->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): Explicit ITfUIElement::Show(FALSE) still hides desktop CandidateWindow (T4)");
                Expect(SUCCEEDED(tmDesk.activeUIElement->Show(TRUE)) && svcDesk->candidateWindowForTest().isVisible(),
                       "Section 29g (v1.1.1): Explicit ITfUIElement::Show(TRUE) restores desktop CandidateWindow (T4)");
                svcDesk->Deactivate();
                svcDesk->Release();

                MockThreadMgr tmUil;
                tmUil.initialBeginShow = FALSE;
                MockEditableTfContext ctxUil;
                auto* svcUil = new KeyKeyTextService();
                Expect(SUCCEEDED(svcUil->ActivateEx(&tmUil, 1113, TF_TMF_UIELEMENTENABLEDONLY)),
                       "Section 29g (v1.1.1): UILess ActivateEx succeeds with initialBeginShow=FALSE");
                svcUil->applyStepResultForTest(&ctxUil, cStep);
                Expect(!svcUil->candidateWindowForTest().isVisible() && tmUil.activeUIElement != nullptr,
                       "Section 29g (v1.1.1): UILess TF_TMF_UIELEMENTENABLEDONLY honors BeginUIElement *pbShow=FALSE");
                svcUil->Deactivate();
                svcUil->Release();
            }

            // (g) Real msctf.dll OnChange(OPENCLOSE=0 / INPUTMODE_CONVERSION) is ignored on disabled/read-only contexts while Taskbar OPENCLOSE=0 still works.
            {
                ITfThreadMgr* realTm111 = nullptr;
                const HRESULT hrTm111 = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                                         IID_ITfThreadMgr, reinterpret_cast<void**>(&realTm111));
                Expect(SUCCEEDED(hrTm111) && realTm111 != nullptr,
                       "Section 29g (v1.1.1): CLSID_TF_ThreadMgr CoCreateInstance succeeds for OPENCLOSE test");
                if (SUCCEEDED(hrTm111) && realTm111) {
                    TfClientId realTid111 = TF_CLIENTID_NULL;
                    const HRESULT hrActTm111 = ActivateRealThreadMgrHermetic(realTm111, &realTid111);
                    Expect(SUCCEEDED(hrActTm111),
                           "Section 29g (v1.1.1): ActivateRealThreadMgrHermetic succeeds for OPENCLOSE test");
                    if (SUCCEEDED(hrActTm111)) {
                        auto* adapted111 = new RealMsctfThreadMgrAdapter(realTm111);
                        auto* live111 = new KeyKeyTextService();
                        const HRESULT hrSvc111 = live111->ActivateEx(adapted111, realTid111, 0);
                        Expect(SUCCEEDED(hrSvc111),
                               "Section 29g (v1.1.1): KeyKeyTextService::ActivateEx succeeds on real msctf.dll");
                        if (SUCCEEDED(hrSvc111)) {
                            ITfCompartmentMgr* cm111 = nullptr;
                            const HRESULT hrCm111 = realTm111->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&cm111));
                            Expect(SUCCEEDED(hrCm111) && cm111 != nullptr,
                                   "Section 29g (v1.1.1): QueryInterface(IID_ITfCompartmentMgr) succeeds");
                            if (SUCCEEDED(hrCm111) && cm111) {
                                MockEditableTfContext ctxOc;
                                MockSingleContextDocMgr docOc(&ctxOc);
                                live111->OnSetFocus(&docOc, nullptr);
                                Expect(!live111->isAlphanumericMode(),
                                       "Section 29g (v1.1.1): Real msctf.dll session starts in Chinese mode");

                                auto writeOpenClose = [&](LONG val) -> bool {
                                    ITfCompartment* c = nullptr;
                                    const HRESULT hrGet = cm111->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &c);
                                    if (FAILED(hrGet) || !c) {
                                        return false;
                                    }
                                    VARIANT v;
                                    VariantInit(&v);
                                    v.vt = VT_I4;
                                    v.lVal = val;
                                    const HRESULT hrSet = c->SetValue(realTid111, &v);
                                    c->Release();
                                    return SUCCEEDED(hrSet);
                                };

                                // Active context TF_SD_READONLY -> spurious OPENCLOSE=0 must be ignored
                                ctxOc.readOnlyDynamic = true;
                                Expect(writeOpenClose(0),
                                       "Section 29g (v1.1.1): writeOpenClose(0) succeeds on TF_SD_READONLY context");
                                Expect(!live111->isAlphanumericMode(),
                                       "Section 29g (v1.1.1): Spurious OPENCLOSE=0 on TF_SD_READONLY context does not flip Chinese to English");
                                ctxOc.readOnlyDynamic = false;
                                Expect(writeOpenClose(1),
                                       "Section 29g (v1.1.1): writeOpenClose(1) succeeds after TF_SD_READONLY check");

                                // Active context KEYBOARD_DISABLED=1 -> spurious OPENCLOSE=0 must be ignored
                                VARIANT vDis;
                                VariantInit(&vDis);
                                vDis.vt = VT_I4;
                                vDis.lVal = 1;
                                ctxOc.disabledComp.SetValue(realTid111, &vDis);
                                Expect(writeOpenClose(0),
                                       "Section 29g (v1.1.1): writeOpenClose(0) succeeds on KEYBOARD_DISABLED context");
                                Expect(!live111->isAlphanumericMode(),
                                       "Section 29g (v1.1.1): Spurious OPENCLOSE=0 on KEYBOARD_DISABLED context does not flip Chinese to English");
                                vDis.lVal = 0;
                                ctxOc.disabledComp.SetValue(realTid111, &vDis);
                                Expect(writeOpenClose(1),
                                       "Section 29g (v1.1.1): writeOpenClose(1) succeeds after KEYBOARD_DISABLED check");

                                // Windows 11 Taskbar 中/英 click focuses Shell_TrayWnd (OnKillThreadFocus) before
                                // writing OPENCLOSE=0 on a normal enabled context -> must still toggle to English!
                                live111->OnKillThreadFocus();
                                Expect(writeOpenClose(0),
                                       "Section 29g (v1.1.1): writeOpenClose(0) succeeds during Taskbar thread focus loss");
                                Expect(live111->isAlphanumericMode(),
                                       "Section 29g (v1.1.1): Taskbar OPENCLOSE=0 during thread focus loss on normal context still toggles to English");
                                live111->OnSetThreadFocus();
                                Expect(writeOpenClose(1),
                                       "Section 29g (v1.1.1): writeOpenClose(1) restores Chinese mode");

                                live111->OnSetFocus(nullptr, &docOc);
                                cm111->Release();
                            }
                            live111->Deactivate();
                        }
                        live111->Release();
                        adapted111->Release();
                        realTm111->Deactivate();
                    }
                    realTm111->Release();
                }
            }

            SetKeyboardState(savedKeys111);
            SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
            SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
            std::filesystem::remove_all(u111, ec);
        }
    }

    // 30. v1.1.2 Honest Caps Lock [ A ] UI Indicator, Click-on-[ A ] Hint, Focus/Disabled
    //     Reconciliation, Dynamic PopupMenu (Shift+Space), UiHostProtocol EOF Tail, and
    //     OnPreservedKey(FullWidth) Opt-In & Rollover Guard.
    {
        std::filesystem::path u30 = tempUser / L"v112_capslock_ui_and_shiftspace";
        std::filesystem::create_directories(u30, ec);
        auto writePlist30 = [&](bool ignoreShift, bool capsAlpha, bool shiftSpaceFullWidth, bool miniMode = false) {
            std::ofstream pl(u30 / L"com.keykeywin.KeyKey.plist", std::ios::binary | std::ios::trunc);
            pl << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               << "<plist version=\"1.0\"><dict>\n"
               << "  <key>PrimaryInputMethod</key><string>Generic-Relaxhk-cin</string>\n"
               << "  <key>IgnoreShiftAsAlphanumericModeToggleKey</key><string>" << (ignoreShift ? "true" : "false") << "</string>\n"
               << "  <key>EnablesCapsLockAsAlphanumericModeToggle</key><string>" << (capsAlpha ? "true" : "false") << "</string>\n"
               << "  <key>ToggleFullWidthWithShiftSpace</key><string>" << (shiftSpaceFullWidth ? "true" : "false") << "</string>\n"
               << "  <key>ShouldShowFloatingBar</key><string>true</string>\n"
               << "  <key>FloatingBarMiniMode</key><string>" << (miniMode ? "true" : "false") << "</string>\n"
               << "</dict></plist>\n";
        };
        writePlist30(false, false, false, false);

        BYTE savedKeys30[256] = {};
        GetKeyboardState(savedKeys30);
        BYTE cleanKeys30[256] = {};
        SetKeyboardState(cleanKeys30);

        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", dataDir.c_str());
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", u30.c_str());
        KeyKeyEngineRuntime::EvictSharedInstance();

        MockThreadMgr tm30;
        MockEditableTfContext ctx30;
        MockSingleContextDocMgr doc30(&ctx30);
        tm30.focusedDocMgr = &doc30;

        auto* svc30 = new KeyKeyTextService();
        HRESULT hrAct30 = svc30->ActivateEx(&tm30, 3001, 0);
        Expect(SUCCEEDED(hrAct30), "Section 30: ActivateEx succeeded for v1.1.2 Caps Lock UI & Shift+Space suite");
        svc30->setActiveProfileOverrideForTest(1);
        svc30->floatingBarWindowMutableForTest().setForegroundOverrideForTest(1);
        svc30->OnSetFocus(&doc30, nullptr);

        // 30a. Caps Lock OFF in Chinese mode -> Tray badge is L"鬆", Floating Bar shows highlighted [ 中 ].
        Expect(!svc30->isAlphanumericMode() && !svc30->isCapsLockUpperActive(),
               "Section 30a: Starts in Chinese mode with Caps Lock OFF");
        Expect(svc30->currentModeBadgeGlyph() == L"\u9B06",
               "Section 30a: Relaxhk Chinese tray badge glyph is 鬆");
        Expect(svc30->floatingBarWindowForTest().state().isCapsLockUpper == false &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"\u4E2D" &&
                   svc30->floatingBarWindowForTest().segmentActiveHighlightForTest(FloatingBarPart::ChiEng) == true,
               "Section 30a: Normal Floating Bar displays highlighted [ 中 ] when Caps Lock is OFF");

        Expect(!tm30.hasPreservedKey(GUID_KeyKeyPreservedKey_FullWidth),
               "Section 30a: Default startup does NOT register GUID_KeyKeyPreservedKey_FullWidth");

        // 30b. Toggle VK_CAPITAL ON -> eaten == FALSE, badge becomes L"A", Normal & Mini Bar rebuild to unhighlighted [ A ],
        //      isAlphanumericMode() stays false, and TSF GUID_COMPARTMENT_KEYBOARD_OPENCLOSE stays 1.
        BYTE capsKeys30[256] = {};
        capsKeys30[VK_CAPITAL] = 0x01;
        SetKeyboardState(capsKeys30);
        BOOL capTestEaten = TRUE;
        svc30->OnTestKeyDown(&ctx30, VK_CAPITAL, 0, &capTestEaten);
        Expect(capTestEaten == FALSE, "Section 30b: VK_CAPITAL passes through (eaten == FALSE)");
        Expect(svc30->isCapsLockUpperActive() && !svc30->isAlphanumericMode(),
               "Section 30b: Caps Lock ON sets isCapsLockUpperActive() without mutating isAlphanumericMode()");
        Expect(svc30->currentModeBadgeGlyph() == L"A" &&
                   svc30->currentModeTooltip().find(L"Caps Lock") != std::wstring::npos,
               "Section 30b: Tray badge displays L\"A\" with localized Caps Lock tooltip");
        Expect(svc30->floatingBarWindowForTest().state().isCapsLockUpper == true &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"A" &&
                   svc30->floatingBarWindowForTest().segmentActiveHighlightForTest(FloatingBarPart::ChiEng) == false,
               "Section 30b: Normal Floating Bar rebuilds immediately to neutral unhighlighted [ A ]");

        // Verify on real msctf.dll (hermetic TF_TMAE_NOACTIVATETIP) that TSF GUID_COMPARTMENT_KEYBOARD_OPENCLOSE
        // remains 1 under Caps Lock, asserting every setup HRESULT explicitly!
        {
            ITfThreadMgr* realTm30 = nullptr;
            const HRESULT hrTm30 = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                                    IID_ITfThreadMgr, reinterpret_cast<void**>(&realTm30));
            Expect(SUCCEEDED(hrTm30) && realTm30 != nullptr,
                   "Section 30b: Real msctf.dll CoCreateInstance(CLSID_TF_ThreadMgr) succeeded");
            if (SUCCEEDED(hrTm30) && realTm30) {
                TfClientId realTid30 = TF_CLIENTID_NULL;
                const HRESULT hrActTm30 = ActivateRealThreadMgrHermetic(realTm30, &realTid30);
                Expect(SUCCEEDED(hrActTm30),
                       "Section 30b: ActivateRealThreadMgrHermetic succeeded for Caps Lock OPENCLOSE check");
                if (SUCCEEDED(hrActTm30)) {
                    auto* adapted30 = new RealMsctfThreadMgrAdapter(realTm30);
                    auto* live30 = new KeyKeyTextService();
                    const HRESULT hrSvc30 = live30->ActivateEx(adapted30, realTid30, 0);
                    Expect(SUCCEEDED(hrSvc30),
                           "Section 30b: KeyKeyTextService::ActivateEx succeeded on real msctf.dll");
                    if (SUCCEEDED(hrSvc30)) {
                        ITfCompartmentMgr* cm30 = nullptr;
                        const HRESULT hrCm30 = realTm30->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&cm30));
                        Expect(SUCCEEDED(hrCm30) && cm30 != nullptr,
                               "Section 30b: QueryInterface(IID_ITfCompartmentMgr) succeeded");
                        if (SUCCEEDED(hrCm30) && cm30) {
                            MockEditableTfContext ctxReal30;
                            MockSingleContextDocMgr docReal30(&ctxReal30);
                            live30->OnSetFocus(&docReal30, nullptr);
                            BOOL capRealEaten = TRUE;
                            live30->OnTestKeyDown(&ctxReal30, VK_CAPITAL, 0, &capRealEaten);
                            ITfCompartment* openComp30 = nullptr;
                            VARIANT openCloseVal30;
                            VariantInit(&openCloseVal30);
                            bool gotOpenClose = SUCCEEDED(cm30->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &openComp30)) &&
                                                openComp30 != nullptr &&
                                                SUCCEEDED(openComp30->GetValue(&openCloseVal30));
                            if (openComp30) openComp30->Release();
                            Expect(gotOpenClose && openCloseVal30.vt == VT_I4 && openCloseVal30.lVal == 1 &&
                                       live30->isCapsLockUpperActive() && !live30->isAlphanumericMode(),
                                   "Section 30b: Real msctf.dll GUID_COMPARTMENT_KEYBOARD_OPENCLOSE remains 1 under Caps Lock");
                            live30->OnSetFocus(nullptr, &docReal30);
                            cm30->Release();
                        }
                        live30->Deactivate();
                    }
                    live30->Release();
                    adapted30->Release();
                    realTm30->Deactivate();
                }
                realTm30->Release();
            }
        }

        // Mini Mode also shows [ A ] when Caps Lock is ON (Mini badge lives on FloatingBarPart::ChiEng).
        svc30->toggleFloatingBarMiniModeFromUi();
        Expect(svc30->isFloatingBarMiniMode() &&
                   svc30->floatingBarWindowForTest().state().isCapsLockUpper == true &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"A" &&
                   svc30->floatingBarWindowForTest().segmentActiveHighlightForTest(FloatingBarPart::ChiEng) == false,
               "Section 30b: Mini Floating Bar displays neutral unhighlighted [ A ] under Caps Lock");
        svc30->toggleFloatingBarMiniModeFromUi(); // Back to Normal Mode

        // 30c. Clicking FloatingBarPart::ChiEng while Caps Lock is ON must NOT flip Chinese -> English
        //      and must show the localized Caps Lock hint tooltip (zero SendInput/keybd_event);
        //      pressing VK_CAPITAL immediately dismisses that tooltip and reconciles back to [ 中 ].
        svc30->floatingBarWindowMutableForTest().simulateClickPart(FloatingBarPart::ChiEng);
        Expect(!svc30->isAlphanumericMode() && svc30->isCapsLockUpperActive(),
               "Section 30c: Clicking [ A ] under Caps Lock keeps !isAlphanumericMode() (never arms hidden English latch)");
        Expect(svc30->toolTipWindowForTest().isVisible() &&
                   svc30->toolTipWindowForTest().lastMessageForTest().find(L"Caps Lock") != std::wstring::npos,
               "Section 30c: Clicking [ A ] under Caps Lock displays visible localized Caps Lock release hint");
        SetKeyboardState(cleanKeys30);
        BOOL capDismissEaten = TRUE;
        svc30->OnTestKeyDown(&ctx30, VK_CAPITAL, 0, &capDismissEaten);
        Expect(capDismissEaten == FALSE &&
                   !svc30->toolTipWindowForTest().isVisible() &&
                   !svc30->isCapsLockUpperActive() &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"\u4E2D",
               "Section 30c: Pressing VK_CAPITAL immediately dismisses Caps Lock tooltip and restores [ 中 ]");
        // Re-arm Caps Lock ON before Section 30d external focus-switch check.
        SetKeyboardState(capsKeys30);
        svc30->OnTestKeyDown(&ctx30, VK_CAPITAL, 0, &capDismissEaten);
        Expect(svc30->isCapsLockUpperActive(), "Section 30c: Re-armed Caps Lock ON before Section 30d");

        // 30d. External focus switch reconciliation: lose focus -> toggle VK_CAPITAL OFF -> regain focus -> [ 中 ] restored!
        svc30->OnSetFocus(nullptr, &doc30);
        SetKeyboardState(cleanKeys30);
        svc30->OnSetFocus(&doc30, nullptr);
        Expect(!svc30->isCapsLockUpperActive() &&
                   svc30->currentModeBadgeGlyph() == L"\u9B06" &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"\u4E2D" &&
                   svc30->floatingBarWindowForTest().segmentActiveHighlightForTest(FloatingBarPart::ChiEng) == true,
               "Section 30d: Returning focus after toggling Caps Lock OFF externally reconciles badge back to [ 中 ]");

        // Disabled/password context: toggling Caps Lock inside KEYBOARD_DISABLED=1 reconciles on OnTestKeyUp / OnSetFocus!
        VARIANT disOn30;
        VariantInit(&disOn30);
        disOn30.vt = VT_I4;
        disOn30.lVal = 1;
        ctx30.disabledComp.SetValue(3001, &disOn30);
        SetKeyboardState(capsKeys30);
        BOOL disEaten = TRUE;
        svc30->OnTestKeyDown(&ctx30, VK_CAPITAL, 0, &disEaten);
        Expect(disEaten == FALSE && svc30->isCapsLockUpperActive() &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"A",
               "Section 30d: Caps Lock toggled while focused in KEYBOARD_DISABLED/password context reconciles to [ A ]");
        disOn30.lVal = 0;
        ctx30.disabledComp.SetValue(3001, &disOn30);
        SetKeyboardState(cleanKeys30);
        svc30->OnTestKeyUp(&ctx30, VK_CAPITAL, 0, &disEaten);
        Expect(!svc30->isCapsLockUpperActive() &&
                   svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"\u4E2D",
               "Section 30d: OnTestKeyUp(VK_CAPITAL) reconciles badge back to [ 中 ]");

        // 30d-2. Pressing VK_CAPITAL mid-Chinese-composition (both OnTestKeyDown and OnKeyDown) must
        //        preserve inline preedit & CandidateWindow while updating the indicator to [ A ].
        {
            SetKeyboardState(cleanKeys30);
            BOOL kEaten = FALSE;
            for (WPARAM ch : {WPARAM('N'), WPARAM('G'), WPARAM('O')}) {
                svc30->OnTestKeyDown(&ctx30, ch, 0, &kEaten);
                svc30->OnKeyDown(&ctx30, ch, 0, &kEaten);
            }
            Expect(svc30->engineSessionForTest()->isComposing() &&
                       ctx30.backend.currentComposingText == L"ngo" &&
                       svc30->candidateWindowForTest().isVisible(),
                   "Section 30d-2: Mid-composition preedit ('ngo') & CandidateWindow active before Caps Lock");
            SetKeyboardState(capsKeys30);
            BOOL capMidTest = TRUE;
            BOOL capMidDown = TRUE;
            svc30->OnTestKeyDown(&ctx30, VK_CAPITAL, 0, &capMidTest);
            svc30->OnKeyDown(&ctx30, VK_CAPITAL, 0, &capMidDown);
            Expect(capMidTest == FALSE && capMidDown == FALSE &&
                       svc30->engineSessionForTest()->isComposing() &&
                       ctx30.backend.currentComposingText == L"ngo" &&
                       svc30->candidateWindowForTest().isVisible() &&
                       svc30->isCapsLockUpperActive() &&
                       svc30->floatingBarWindowForTest().segmentLabelForTest(FloatingBarPart::ChiEng) == L"A",
                   "Section 30d-2: Mid-composition VK_CAPITAL preserves inline preedit & CandidateWindow while updating badge to [ A ]");
            SetKeyboardState(cleanKeys30);
            svc30->OnTestKeyUp(&ctx30, VK_CAPITAL, 0, &capMidTest);
            svc30->OnKeyDown(&ctx30, VK_ESCAPE, 0, &kEaten);
            svc30->OnKeyDown(&ctx30, VK_ESCAPE, 0, &kEaten);
        }

        // 30e. PopupMenuBuilder dynamically omits (Shift+Space) by default and appends it when opted in;
        //      UiHostProtocol ShowFloatingBar EOF tail round-trips both booleans & falls back cleanly for legacy packets.
        {
            KeyKeyPopupMenuSnapshot snapOff = svc30->capturePopupMenuSnapshot();
            Expect(!snapOff.toggleFullWidthWithShiftSpace,
                   "Section 30e: Default captured popup menu snapshot has toggleFullWidthWithShiftSpace == false");
            auto specsOff = BuildKeyKeyMenuSpecs(snapOff, true, false);
            bool foundFwOff = false;
            for (const auto& sp : specsOff) {
                if (sp.id == kKeyKeyMenuIdToggleFullWidth) {
                    foundFwOff = true;
                    Expect(sp.text.find(L"Shift+Space") == std::wstring::npos,
                           "Section 30e: Default popup menu omits (Shift+Space) hint");
                }
            }
            Expect(foundFwOff, "Section 30e: Found Full-Width menu entry when Shift+Space disabled");

            // Round-trip ShowFloatingBar v1.1.2 EOF tail (strictly after FloatingBarPunctTail)
            FloatingBarState txBar = svc30->floatingBarWindowForTest().state();
            txBar.isCapsLockUpper = true;
            txBar.badgeGlyph = L"A";
            KeyKeyPopupMenuSnapshot txMenu = snapOff;
            txMenu.toggleFullWidthWithShiftSpace = true;

            UiHostWireWriter wNew(UiHostCommand::ShowFloatingBar);
            wNew.writeFloatingBarState(txBar);
            wNew.writeMenuSnapshot(txMenu);
            wNew.writeBool(txBar.punctKeyboardAvailable);
            wNew.writeBool(txBar.punctKeyboardOpen);
            wNew.writeBool(txBar.isCapsLockUpper);
            wNew.writeBool(txMenu.toggleFullWidthWithShiftSpace);

            UiHostWireReader rNew(wNew.bytes().data(), wNew.bytes().size());
            UiHostCommand cmdNew = UiHostCommand::HideAll;
            FloatingBarState rxBar;
            KeyKeyPopupMenuSnapshot rxMenu;
            Expect(rNew.readHeader(cmdNew) && cmdNew == UiHostCommand::ShowFloatingBar &&
                       rNew.readFloatingBarState(rxBar) &&
                       rNew.readMenuSnapshot(rxMenu) &&
                       rNew.readFloatingBarPunctTail(rxBar, rxMenu.punctuationKeyboardAvailable, false) &&
                       rNew.readFloatingBarCapsAndMenuTail(rxBar, rxMenu) &&
                       rxBar.isCapsLockUpper == true &&
                       rxMenu.toggleFullWidthWithShiftSpace == true,
                   "Section 30e: UiHostProtocol ShowFloatingBar EOF tail round-trips isCapsLockUpper & toggleFullWidthWithShiftSpace");

            // Legacy pre-reboot packet (no 2-byte EOF tail) safely falls back without failing parse!
            UiHostWireWriter wOld(UiHostCommand::ShowFloatingBar);
            wOld.writeFloatingBarState(txBar);
            wOld.writeMenuSnapshot(txMenu);
            wOld.writeBool(txBar.punctKeyboardAvailable);
            wOld.writeBool(txBar.punctKeyboardOpen);

            UiHostWireReader rOld(wOld.bytes().data(), wOld.bytes().size());
            UiHostCommand cmdOld = UiHostCommand::HideAll;
            FloatingBarState rxOldBar;
            KeyKeyPopupMenuSnapshot rxOldMenu;
            Expect(rOld.readHeader(cmdOld) && cmdOld == UiHostCommand::ShowFloatingBar &&
                       rOld.readFloatingBarState(rxOldBar) &&
                       rOld.readMenuSnapshot(rxOldMenu) &&
                       rOld.readFloatingBarPunctTail(rxOldBar, rxOldMenu.punctuationKeyboardAvailable, false) &&
                       rOld.readFloatingBarCapsAndMenuTail(rxOldBar, rxOldMenu) &&
                       rxOldBar.isCapsLockUpper == true &&
                       rxOldMenu.toggleFullWidthWithShiftSpace == false,
                   "Section 30e: Legacy ShowFloatingBar packet without EOF tail falls back cleanly");

            // Truncated 1-byte EOF tail must be rejected (never silently treated as absent legacy packet)!
            UiHostWireWriter wTrunc(UiHostCommand::ShowFloatingBar);
            wTrunc.writeFloatingBarState(txBar);
            wTrunc.writeMenuSnapshot(txMenu);
            wTrunc.writeBool(txBar.punctKeyboardAvailable);
            wTrunc.writeBool(txBar.punctKeyboardOpen);
            wTrunc.writeBool(txBar.isCapsLockUpper); // intentionally omit 2nd tail byte!

            UiHostWireReader rTrunc(wTrunc.bytes().data(), wTrunc.bytes().size());
            UiHostCommand cmdTrunc = UiHostCommand::HideAll;
            FloatingBarState rxTruncBar;
            KeyKeyPopupMenuSnapshot rxTruncMenu;
            Expect(rTrunc.readHeader(cmdTrunc) && cmdTrunc == UiHostCommand::ShowFloatingBar &&
                       rTrunc.readFloatingBarState(rxTruncBar) &&
                       rTrunc.readMenuSnapshot(rxTruncMenu) &&
                       rTrunc.readFloatingBarPunctTail(rxTruncBar, rxTruncMenu.punctuationKeyboardAvailable, false) &&
                       !rTrunc.readFloatingBarCapsAndMenuTail(rxTruncBar, rxTruncMenu),
                   "Section 30e: Truncated 1-byte ShowFloatingBar EOF tail is rejected cleanly");
        }

        // 30f. Default OnPreservedKey(GUID_KeyKeyPreservedKey_FullWidth) returns *pfEaten = FALSE;
        //      after opting in, held-Shift rollover (Shift+'I' -> Space) is rejected while standalone Shift+Space toggles!
        {
            BOOL fwDefEaten = TRUE;
            svc30->OnPreservedKey(&ctx30, GUID_KeyKeyPreservedKey_FullWidth, &fwDefEaten);
            Expect(fwDefEaten == FALSE && !svc30->isFullWidthMode(),
                   "Section 30f: Default OnPreservedKey(FullWidth) is disabled (*pfEaten == FALSE)");

            // Opt into ToggleFullWidthWithShiftSpace = true and trigger live config reload via OnSetFocus
            // (sleep past the 250ms unsignaled poll throttle in checkAndReloadConfigIfNeeded(false)).
            writePlist30(false, false, true, false);
            Sleep(280);
            svc30->OnSetFocus(nullptr, &doc30);
            svc30->OnSetFocus(&doc30, nullptr);

            KeyKeyPopupMenuSnapshot snapOn = svc30->capturePopupMenuSnapshot();
            Expect(snapOn.toggleFullWidthWithShiftSpace &&
                       tm30.hasPreservedKey(GUID_KeyKeyPreservedKey_FullWidth),
                   "Section 30f: Live reload enables toggleFullWidthWithShiftSpace & registers GUID_KeyKeyPreservedKey_FullWidth");
            auto specsOn = BuildKeyKeyMenuSpecs(snapOn, true, false);
            bool foundHintOn = false;
            for (const auto& sp : specsOn) {
                if (sp.id == kKeyKeyMenuIdToggleFullWidth && sp.text.find(L"(Shift+Space)") != std::wstring::npos) {
                    foundHintOn = true;
                }
            }
            Expect(foundHintOn, "Section 30f: Opt-in popup menu displays (Shift+Space) hint");

            // Held-Shift rollover: Shift down -> 'I' -> OnPreservedKey(FullWidth) must NOT toggle!
            BYTE shiftKeys30[256] = {};
            shiftKeys30[VK_SHIFT] = 0x80;
            SetKeyboardState(shiftKeys30);
            BOOL dummyEaten = FALSE;
            svc30->OnTestKeyDown(&ctx30, VK_SHIFT, 0, &dummyEaten);
            svc30->OnTestKeyDown(&ctx30, 'I', 0, &dummyEaten);
            BOOL rolloverPreservedEaten = TRUE;
            svc30->OnPreservedKey(&ctx30, GUID_KeyKeyPreservedKey_FullWidth, &rolloverPreservedEaten);
            Expect(rolloverPreservedEaten == FALSE && !svc30->isFullWidthMode(),
                   "Section 30f: OnPreservedKey(FullWidth) rejects held-Shift rollover after Shift+I");

            // Release Shift and press standalone Shift + OnPreservedKey(FullWidth) -> toggles ON!
            SetKeyboardState(cleanKeys30);
            svc30->OnTestKeyUp(&ctx30, VK_SHIFT, 0, &dummyEaten);
            SetKeyboardState(shiftKeys30);
            svc30->OnTestKeyDown(&ctx30, VK_SHIFT, 0, &dummyEaten);
            BOOL standaloneEaten = FALSE;
            svc30->OnPreservedKey(&ctx30, GUID_KeyKeyPreservedKey_FullWidth, &standaloneEaten);
            Expect(standaloneEaten == TRUE && svc30->isFullWidthMode(),
                   "Section 30f: Standalone opted-in OnPreservedKey(FullWidth) toggles Full-Width ON");
            svc30->toggleFullWidthFromLangBar(); // Restore Half-Width
            SetKeyboardState(cleanKeys30);
            svc30->OnTestKeyUp(&ctx30, VK_SHIFT, 0, &dummyEaten);

            // Verify rollover rejection ALSO holds when IgnoreShiftAsAlphanumericModeToggleKey=true (default Shift-off)!
            writePlist30(true, false, true, false);
            Sleep(280);
            svc30->OnSetFocus(nullptr, &doc30);
            svc30->OnSetFocus(&doc30, nullptr);
            SetKeyboardState(shiftKeys30);
            svc30->OnTestKeyDown(&ctx30, VK_SHIFT, 0, &dummyEaten);
            svc30->OnTestKeyDown(&ctx30, 'I', 0, &dummyEaten);
            BOOL rolloverIgnoreShiftEaten = TRUE;
            svc30->OnPreservedKey(&ctx30, GUID_KeyKeyPreservedKey_FullWidth, &rolloverIgnoreShiftEaten);
            Expect(rolloverIgnoreShiftEaten == FALSE && !svc30->isFullWidthMode(),
                   "Section 30f: OnPreservedKey(FullWidth) rejects held-Shift rollover even with IgnoreShiftToggle=true");
            SetKeyboardState(cleanKeys30);
            svc30->OnTestKeyUp(&ctx30, VK_SHIFT, 0, &dummyEaten);
        }

        svc30->OnSetFocus(nullptr, &doc30);
        svc30->Deactivate();
        svc30->Release();
        SetKeyboardState(savedKeys30);
        SetEnvironmentVariableW(L"KEYKEYWIN_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"KEYKEYWIN_USER_DIR", nullptr);
        std::filesystem::remove_all(u30, ec);
    }

    KeyKeyEngineRuntime::EvictSharedInstance();
    EvictSharedDirect2DFactories();

    if (!uiAuditOutDir.empty()) {
        DumpNativeTsfUiAuditPngs(uiAuditOutDir, dataDir, tempUser);
    }

    std::filesystem::remove_all(tempUser, ec);
    SetKeyboardState(initialThreadKeys);
    CoUninitialize();

    if (g_failures > 0) {
        std::cerr << "KeyKeyTsfTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyTsfTests PASSED." << std::endl;
    return 0;
}
