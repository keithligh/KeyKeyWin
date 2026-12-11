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
#include "../WindowsModern/TSF/NotifyWindow.h"
#include "../WindowsModern/TSF/SymbolWindow.h"
#include "../WindowsModern/TSF/LangBarButton.h"
#include "../WindowsModern/TSF/UIElement.h"
#include "../WindowsModern/TSF/ThemeHelper.h"

#include <msctf.h>
#include <ctffunc.h>
#include <olectl.h>

#include <algorithm>
#include <climits>
#include <filesystem>
#include <iostream>
#include <new>
#include <string>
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

    std::wstring currentComposingText;
    std::vector<std::wstring> committedHistory;
    int endCompositionCount = 0;
    int setSelectionCount = 0;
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

class MockEditableTfContext final
    : public ITfContext
    , public ITfContextComposition
    , public ITfInsertAtSelection {
public:
    EditableDocBackend backend;
    MockTfProperty prop;

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfContext)) {
            *ppv = static_cast<ITfContext*>(this);
        } else if (IsEqualIID(riid, IID_ITfContextComposition)) {
            *ppv = static_cast<ITfContextComposition*>(this);
        } else if (IsEqualIID(riid, IID_ITfInsertAtSelection)) {
            *ppv = static_cast<ITfInsertAtSelection*>(this);
        } else {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }
    STDMETHODIMP_(ULONG) Release() override { return static_cast<ULONG>(InterlockedDecrement(&m_ref)); }

    // ITfContext
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* pes, DWORD dwFlags, HRESULT* phrSession) override {
        if (!pes || !phrSession) return E_INVALIDARG;
        if (backend.rejectAllEditSessionsReadOnly) {
            *phrSession = TF_E_READONLY;
            return S_OK;
        }
        if ((dwFlags & TF_ES_SYNC) != 0 && backend.blockSyncAndQueueAsync) {
            *phrSession = TF_E_SYNCHRONOUS;
            return S_OK;
        }
        if ((dwFlags & TF_ES_SYNC) == 0 && backend.blockSyncAndQueueAsync) {
            pes->AddRef();
            backend.queuedAsyncSessions.push_back(pes);
            *phrSession = TF_S_ASYNC;
            return S_OK;
        }
        *phrSession = pes->DoEditSession(1);
        return S_OK;
    }
    STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override {
        ++backend.setSelectionCount;
        return backend.failSetSelection ? E_FAIL : S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
    STDMETHODIMP GetProperty(REFGUID guidProp, ITfProperty** ppProp) override {
        if (!ppProp) return E_INVALIDARG;
        if (IsEqualGUID(guidProp, GUID_PROP_ATTRIBUTE)) {
            *ppProp = &prop;
            prop.AddRef();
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

    // ITfContextComposition
    STDMETHODIMP StartComposition(TfEditCookie, ITfRange*, ITfCompositionSink*, ITfComposition** ppComposition) override {
        if (!ppComposition) return E_INVALIDARG;
        if (backend.rejectStartCompositionNullOk) {
            *ppComposition = nullptr;
            return S_OK;
        }
        *ppComposition = new MockTfComposition(&backend);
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

    STDMETHODIMP AddMenuItem(UINT uId, DWORD dwFlags, HBITMAP, HBITMAP, const WCHAR* pch, ULONG cch, ITfMenu** ppMenu) override {
        if (ppMenu) *ppMenu = nullptr;
        items.push_back({uId, dwFlags, (pch && cch > 0) ? std::wstring(pch, cch) : std::wstring()});
        return S_OK;
    }

private:
    volatile LONG m_ref = 1;
};

class MockThreadMgr final
    : public ITfThreadMgr
    , public ITfSource
    , public ITfKeystrokeMgr
    , public ITfLangBarItemMgr
    , public ITfUIElementMgr {
public:
    int threadMgrSinkCount = 0;
    int keyEventSinkCount = 0;
    std::vector<GUID> preservedKeys;
    ITfLangBarItem* activeLangBarItem = nullptr;
    ITfUIElement* activeUIElement = nullptr;
    BOOL initialBeginShow = TRUE;
    int beginUIElementCount = 0;
    int updateUIElementCount = 0;
    int endUIElementCount = 0;

    ~MockThreadMgr() {
        if (activeLangBarItem) activeLangBarItem->Release();
        if (activeUIElement) activeUIElement->Release();
    }

    bool hasPreservedKey(REFGUID rguid) const {
        for (const auto& g : preservedKeys) {
            if (IsEqualGUID(g, rguid)) return true;
        }
        return false;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfThreadMgr)) {
            *ppv = static_cast<ITfThreadMgr*>(this);
        } else if (IsEqualIID(riid, IID_ITfSource)) {
            *ppv = static_cast<ITfSource*>(this);
        } else if (IsEqualIID(riid, IID_ITfKeystrokeMgr)) {
            *ppv = static_cast<ITfKeystrokeMgr*>(this);
        } else if (IsEqualIID(riid, IID_ITfLangBarItemMgr)) {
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

    // ITfThreadMgr
    STDMETHODIMP Activate(TfClientId* ptid) override { if (ptid) *ptid = 1; return S_OK; }
    STDMETHODIMP Deactivate() override { return S_OK; }
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
    STDMETHODIMP GetFocus(ITfDocumentMgr** ppdimFocus) override {
        if (!ppdimFocus) return E_INVALIDARG;
        *ppdimFocus = nullptr;
        return S_OK;
    }
    STDMETHODIMP SetFocus(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP IsThreadFocus(BOOL* pf) override { if (pf) *pf = TRUE; return S_OK; }
    STDMETHODIMP GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOTIMPL; }

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) override {
        if (!punk || !pdwCookie) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
            ++threadMgrSinkCount;
            *pdwCookie = 42;
            return S_OK;
        }
        return CONNECT_E_CANNOTCONNECT;
    }
    STDMETHODIMP UnadviseSink(DWORD dwCookie) override {
        if (dwCookie == 42 && threadMgrSinkCount > 0) {
            --threadMgrSinkCount;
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
    STDMETHODIMP PreserveKey(TfClientId, REFGUID rguid, const TF_PRESERVEDKEY*, const WCHAR*, ULONG) override {
        preservedKeys.push_back(rguid);
        return S_OK;
    }
    STDMETHODIMP UnpreserveKey(REFGUID rguid, const TF_PRESERVEDKEY*) override {
        preservedKeys.erase(
            std::remove_if(preservedKeys.begin(), preservedKeys.end(), [&](const GUID& g) {
                return IsEqualGUID(g, rguid) != FALSE;
            }),
            preservedKeys.end());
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

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: KeyKeyTsfTests <path_to_KeyKeyTSF_dll> <cooked_data_dir>" << std::endl;
        return 1;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::wstring dllPath = KeyKeyEngineRuntime::Utf8ToWide(argv[1]);
    std::wstring dataDir = KeyKeyEngineRuntime::Utf8ToWide(argv[2]);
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
                    checkQi(IID_ITfKeyEventSink, "ITfKeyEventSink");
                    checkQi(IID_ITfCompositionSink, "ITfCompositionSink");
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

        // Shift+Space toggles Full-width mode; idle Space then emits U+3000
        BYTE shiftState[256] = {};
        shiftState[VK_SHIFT] = 0x80;
        r = s1->handleVirtualKey(VK_SPACE, 0, shiftState, false, false);
        Expect(r.handled && s1->isFullWidthMode(), "Shift+Space enables Full-Width mode");
        r = s1->handleVirtualKey(VK_SPACE, 0, idleState, false, false);
        Expect(r.handled && r.committedText == L"\u3000", "Full-Width idle Space emits U+3000");
        // Toggle back to Half-width
        s1->handleVirtualKey(VK_SPACE, 0, shiftState, false, false);
        Expect(!s1->isFullWidthMode(), "Second Shift+Space restores Half-Width mode");

        // Single Shift tap under REAL TSF OnTestKeyDown -> OnTestKeyUp -> OnKeyUp gating:
        // OnTestKeyDown(VK_SHIFT) returns handled=false (so OnKeyDown is NOT called), then
        // OnTestKeyUp(VK_SHIFT) returns handled=true and OnKeyUp toggles Chinese -> English!
        Expect(!s1->isAlphanumericMode(), "Initial mode is Chinese");
        KeyKeyStepResult tDown = s1->handleVirtualKey(VK_SHIFT, 0, shiftState, false, true);
        Expect(!tDown.handled, "TSF OnTestKeyDown(VK_SHIFT) does not eat Shift keydown");
        KeyKeyStepResult tUp = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, true);
        Expect(tUp.handled, "TSF OnTestKeyUp(VK_SHIFT) eats quick Shift tap release");
        r = s1->handleVirtualKey(VK_SHIFT, 0, idleState, true, false);
        Expect(r.handled && s1->isAlphanumericMode(), "Quick Shift tap under real TSF testOnly gating toggles to English mode");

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
               (lbInfo.dwStyle & TF_LBI_STYLE_BTN_MENU) != 0 &&
               (lbInfo.dwStyle & TF_LBI_STYLE_SHOWNINTRAY) != 0,
               "LangBarButton::GetInfo exposes TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_BTN_MENU | TF_LBI_STYLE_SHOWNINTRAY");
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
            L"\u4E2D\u83EF\u6C11\u570B", L"\u81FA\u7063\u81FA\u5317", L"\u65B0\u5317\u5E02\u653F",
            L"\u9AD8\u96C4\u6E2F\u90FD", L"\u81FA\u4E2D\u79D1\u5B78", L"\u81FA\u5357\u53E4\u90FD",
            L"\u6843\u5712\u6A5F\u5834", L"\u65B0\u7AF9\u5712\u5340", L"\u82B1\u84EE\u592A\u9B6F"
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

        // 18 symbol categories tab paging (T5)
        std::vector<KeyKeySymbolCategory> cats(18);
        for (size_t i = 0; i < cats.size(); ++i) {
            cats[i].name = L"\u985E" + std::to_wstring(i + 1);
            cats[i].isButtonList = true;
            cats[i].items = {L"[" + std::to_wstring(i + 1) + L"]"};
        }
        std::wstring chosenSymbol;
        sw.setOnSymbolSelected([&](const std::wstring& sym) { chosenSymbol = sym; });
        sw.show(cats, caret, "Dark");
        Expect(sw.isVisible() && sw.nextTabPageRect().right > sw.nextTabPageRect().left,
               "SymbolWindow shows tab-page navigation buttons when categories exceed single strip");

        for (int clicks = 0; clicks < 6; ++clicks) {
            const auto& vis = sw.visibleTabCategories();
            if (std::find(vis.begin(), vis.end(), static_cast<size_t>(17)) != vis.end()) {
                break;
            }
            RECT nextBtn = sw.nextTabPageRect();
            SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0,
                         MAKELPARAM((nextBtn.left + nextBtn.right) / 2, (nextBtn.top + nextBtn.bottom) / 2));
        }
        const auto& visAfter = sw.visibleTabCategories();
        auto itCat17 = std::find(visAfter.begin(), visAfter.end(), static_cast<size_t>(17));
        Expect(itCat17 != visAfter.end(), "SymbolWindow tab paging reaches 18th category (index 17)");
        if (itCat17 != visAfter.end()) {
            size_t slot = static_cast<size_t>(std::distance(visAfter.begin(), itCat17));
            RECT tab17 = sw.tabRects()[slot];
            SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0,
                         MAKELPARAM((tab17.left + tab17.right) / 2, (tab17.top + tab17.bottom) / 2));
            Expect(sw.selectedCategory() == 17 && !sw.itemRects().empty(),
                   "Clicking paged 18th category tab selects category 17 and lays out its items");
            if (!sw.itemRects().empty()) {
                RECT item0 = sw.itemRects()[0];
                SendMessageW(sw.hwnd(), WM_LBUTTONUP, 0,
                             MAKELPARAM((item0.left + item0.right) / 2, (item0.top + item0.bottom) / 2));
                Expect(chosenSymbol == L"[18]", "Clicking symbol in 18th category emits expected item");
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

            // T7b: StartComposition returning S_OK with null ITfComposition* must clear engine composition & suppress candidates
            editCtx.backend.rejectStartCompositionNullOk = true;
            KeyKeyStepResult rejectedStep;
            rejectedStep.handled = true;
            rejectedStep.composingText = L"\u4F60";
            rejectedStep.candidateVisible = true;
            rejectedStep.candidates = {L"\u4F60", L"\u59B3"};
            rejectedStep.allCandidates = rejectedStep.candidates;
            svc->engineSessionForTest()->handleOVKey('u', 0); // prime engine composition ("ㄧ")
            Expect(svc->engineSessionForTest()->isComposing(), "Engine session has active composition before StartComposition rejection");
            HRESULT hrReject = svc->applyStepResultForTest(&editCtx, rejectedStep);
            Expect(FAILED(hrReject) &&
                   !svc->engineSessionForTest()->isComposing() &&
                   !svc->candidateWindowForTest().isVisible() &&
                   tm.beginUIElementCount == 0,
                   "Null StartComposition output reconciles engine composition and prevents candidate UI publication");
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
            svc->OnPreservedKey(&editCtx, GUID_KeyKeyPreservedKey_Symbol, &preservedEaten);
            Expect(editCtx.backend.currentComposingText == preeditBefore &&
                   editCtx.backend.endCompositionCount == endCountBefore &&
                   svc->candidateWindowForTest().isVisible() &&
                   svc->symbolWindowForTest().isVisible(),
                   "Ctrl+Alt+, mid-composition opens SymbolWindow while preserving active preedit and candidate popup");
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

            // T3: Verify LangBarButton left-click OnClick still toggles Chinese/English with TF_LBI_STYLE_BTN_MENU enabled
            if (tm.activeLangBarItem) {
                ITfLangBarItemButton* lbBtn = nullptr;
                if (SUCCEEDED(tm.activeLangBarItem->QueryInterface(IID_ITfLangBarItemButton, reinterpret_cast<void**>(&lbBtn))) && lbBtn) {
                    bool beforeAlpha = svc->isAlphanumericMode();
                    POINT pt = {};
                    RECT rc = {};
                    Expect(SUCCEEDED(lbBtn->OnClick(TF_LBI_CLK_LEFT, pt, &rc)) &&
                           svc->isAlphanumericMode() != beforeAlpha,
                           "LangBarButton left-click toggles alphanumeric mode alongside TF_LBI_STYLE_BTN_MENU");
                    lbBtn->OnClick(TF_LBI_CLK_LEFT, pt, &rc); // restore Chinese mode
                    lbBtn->Release();
                }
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
    }

    std::filesystem::remove_all(tempUser, ec);
    CoUninitialize();

    if (g_failures > 0) {
        std::cerr << "KeyKeyTsfTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyTsfTests PASSED." << std::endl;
    return 0;
}
