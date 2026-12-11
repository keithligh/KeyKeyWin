//
// KeyKeyTsfTests.cpp
// Automated verification of KeyKeyTSF DLL COM exports, TSF interfaces, DisplayAttributeProvider,
// Virtual-Key routing (Shift tap, CapsLock, idle Space/Tab pass-through, Ctrl+\), UI windows,
// DPI clamping, and taskbar badge icon rendering.
//

#include "../WindowsModern/Core/KeyKeyEngine.h"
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

#include <algorithm>
#include <filesystem>
#include <iostream>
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

    std::filesystem::remove_all(tempUser, ec);
    CoUninitialize();

    if (g_failures > 0) {
        std::cerr << "KeyKeyTsfTests FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "All KeyKeyTsfTests PASSED." << std::endl;
    return 0;
}
