//
// TextService.cpp
// Core Windows 11 TSF Text Input Processor implementing ITfTextInputProcessorEx and sinks.
//

#include "TextService.h"
#include "ComServer.h"
#include "DisplayAttribute.h"
#include "EditSession.h"
#include "Guids.h"
#include "LangBarButton.h"
#include "ThemeHelper.h"
#include "UIElement.h"

#include <inputscope.h>
#include <oleauto.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <new>

#ifndef TF_TMF_IMMERSIVEMODE
#define TF_TMF_IMMERSIVEMODE 0x40000000
#endif

#ifndef TF_SS_TRANSITORY
#define TF_SS_TRANSITORY 0x00000004
#endif

namespace KeyKeyWin {

namespace {

bool IsKeyKeyTsfDiagEnabled() {
    static const bool s_enabled = []() -> bool {
        wchar_t buf[16] = {};
        const DWORD len = GetEnvironmentVariableW(L"KEYKEY_TSF_DIAG", buf, ARRAYSIZE(buf));
        return len > 0 && buf[0] != L'0';
    }();
    return s_enabled;
}

void KeyKeyTsfDiagLog(const wchar_t* tag, const wchar_t* fmt, ...) {
    if (!IsKeyKeyTsfDiagEnabled() || !tag || !fmt) {
        return;
    }
    wchar_t body[512] = {};
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(body, ARRAYSIZE(body), _TRUNCATE, fmt, args);
    va_end(args);

    wchar_t line[640] = {};
    _snwprintf_s(
        line,
        ARRAYSIZE(line),
        _TRUNCATE,
        L"[KeyKeyTSF][pid=%lu][tid=%lu][%s] %s\r\n",
        GetCurrentProcessId(),
        GetCurrentThreadId(),
        tag,
        body);
    OutputDebugStringW(line);
}

bool IsSecureMode(DWORD flags) {
    return (flags & TF_TMF_SECUREMODE) != 0;
}

bool IsImmersiveMode(DWORD flags) {
    return (flags & TF_TMF_IMMERSIVEMODE) != 0;
}

bool IsNonImmersiveGameUiLessMode(DWORD flags) {
    return ((flags & TF_TMF_UIELEMENTENABLEDONLY) != 0) && !IsImmersiveMode(flags);
}

bool IsPureModifierVirtualKey(UINT vk) {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
           vk == VK_LWIN || vk == VK_RWIN;
}

bool IsPasswordOrPinInputScope(InputScope scope) {
    return scope == IS_PASSWORD ||
           scope == IS_NUMERIC_PASSWORD ||
           scope == IS_NUMERIC_PIN ||
           scope == IS_ALPHANUMERIC_PIN ||
           scope == IS_ALPHANUMERIC_PIN_SET;
}

bool ProbeInputScopePropertyWithCookie(
    TfEditCookie ec,
    ITfContext* ctx,
    ITfReadOnlyProperty* prop,
    bool& outIsPassword) {
    if (!ctx || !prop || ec == TF_INVALID_COOKIE) {
        return false;
    }
    TF_SELECTION sel = {};
    ULONG fetched = 0;
    if (FAILED(ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched == 0 || !sel.range) {
        return false;
    }
    bool isPwd = false;
    VARIANT var;
    VariantInit(&var);
    const HRESULT hrVal = prop->GetValue(ec, sel.range, &var);
    if (FAILED(hrVal)) {
        VariantClear(&var);
        sel.range->Release();
        return false;
    }
    if (var.vt == VT_UNKNOWN) {
        if (!var.punkVal) {
            VariantClear(&var);
            sel.range->Release();
            return false;
        }
        ITfInputScope* inputScope = nullptr;
        if (FAILED(var.punkVal->QueryInterface(kIID_ITfInputScope, reinterpret_cast<void**>(&inputScope))) || !inputScope) {
            VariantClear(&var);
            sel.range->Release();
            return false;
        }
        InputScope* scopes = nullptr;
        UINT count = 0;
        const HRESULT hrScopes = inputScope->GetInputScopes(&scopes, &count);
        if (FAILED(hrScopes) || (count > 0 && !scopes)) {
            if (scopes) {
                CoTaskMemFree(scopes);
            }
            inputScope->Release();
            VariantClear(&var);
            sel.range->Release();
            return false;
        }
        if (scopes) {
            for (UINT i = 0; i < count; ++i) {
                if (IsPasswordOrPinInputScope(scopes[i])) {
                    isPwd = true;
                    break;
                }
            }
            CoTaskMemFree(scopes);
        }
        inputScope->Release();
    }
    VariantClear(&var);
    sel.range->Release();
    outIsPassword = isPwd;
    return true;
}

constexpr ULONGLONG kFirstKeyPromotionWindowMs = 250ULL;

bool IsAnyMouseButtonPhysicallyDown() {
    return ((GetAsyncKeyState(VK_LBUTTON) |
             GetAsyncKeyState(VK_RBUTTON) |
             GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
}

HWND QueryContextRootHwnd(ITfContext* ctx) {
    if (!ctx) {
        return nullptr;
    }
    ITfContextView* view = nullptr;
    if (FAILED(ctx->GetActiveView(&view)) || !view) {
        return nullptr;
    }
    HWND hwnd = nullptr;
    HRESULT hr = view->GetWnd(&hwnd);
    view->Release();
    if (FAILED(hr) || !hwnd || !IsWindow(hwnd)) {
        return nullptr;
    }
    HWND root = GetAncestor(hwnd, GA_ROOT);
    return root ? root : hwnd;
}

ITfRange* FindTrailingPreeditRange(TfEditCookie ec,
                                   ITfRange* baseRange,
                                   const std::wstring& expectedText,
                                   bool requireContextStart) {
    if (!baseRange || expectedText.empty()) {
        return nullptr;
    }
    ITfRange* probeRange = nullptr;
    if (FAILED(baseRange->Clone(&probeRange)) || !probeRange) {
        return nullptr;
    }
    if (FAILED(probeRange->Collapse(ec, TF_ANCHOR_START))) {
        probeRange->Release();
        return nullptr;
    }
    const LONG expectedLen = static_cast<LONG>(expectedText.size());
    LONG shifted = 0;
    if (FAILED(probeRange->ShiftStart(ec, -expectedLen, &shifted, nullptr)) ||
        shifted != -expectedLen) {
        probeRange->Release();
        return nullptr;
    }
    std::wstring existing(expectedText.size(), L'\0');
    ULONG fetched = 0;
    if (FAILED(probeRange->GetText(ec, 0, &existing[0], static_cast<ULONG>(existing.size()), &fetched)) ||
        fetched != static_cast<ULONG>(expectedText.size()) ||
        existing != expectedText) {
        probeRange->Release();
        return nullptr;
    }
    if (requireContextStart) {
        ITfRange* startCheck = nullptr;
        if (FAILED(probeRange->Clone(&startCheck)) || !startCheck) {
            probeRange->Release();
            return nullptr;
        }
        LONG extraBack = 0;
        const HRESULT hrCollapse = startCheck->Collapse(ec, TF_ANCHOR_START);
        const HRESULT hrShift = SUCCEEDED(hrCollapse)
            ? startCheck->ShiftStart(ec, -1, &extraBack, nullptr)
            : hrCollapse;
        startCheck->Release();
        if (FAILED(hrShift) || extraBack != 0) {
            probeRange->Release();
            return nullptr;
        }
    }
    return probeRange;
}

bool IsKeyboardDisabledCompartment(IUnknown* owner) {
    if (!owner) {
        return false;
    }
    ITfCompartmentMgr* compMgr = nullptr;
    if (FAILED(owner->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) || !compMgr) {
        return false;
    }
    bool disabled = false;
    ITfCompartment* comp = nullptr;
    if (SUCCEEDED(compMgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_DISABLED, &comp)) && comp) {
        VARIANT var;
        VariantInit(&var);
        if (SUCCEEDED(comp->GetValue(&var)) && var.vt == VT_I4 && var.lVal != 0) {
            disabled = true;
        }
        VariantClear(&var);
        comp->Release();
    }
    compMgr->Release();
    return disabled;
}

std::wstring GetSiblingExePath(HINSTANCE hInst, const wchar_t* exeName) {
    std::wstring resolved = ResolveActiveRuntimeSubPath(hInst, exeName);
    if (!resolved.empty()) {
        return resolved;
    }
    std::wstring path;
    if (FAILED(GetModuleFullPath(hInst, path)) || path.empty()) {
        return exeName;
    }
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return exeName;
    }
    return path.substr(0, pos + 1) + exeName;
}

} // namespace

KeyKeyTextService::KeyKeyTextService()
    : m_refCount(1) {
    DllAddRef();
}

KeyKeyTextService::~KeyKeyTextService() {
    unadviseTextLayoutSink();
    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    setCompositionContext(nullptr);
    invalidateInputScopeCache();
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }
    if (m_uiElement) {
        m_uiElement->setShowCallback(nullptr);
        m_uiElement->setBehaviorCallbacks(nullptr, nullptr, nullptr);
        m_uiElement->setDocumentMgr(nullptr);
        m_uiElement->Release();
        m_uiElement = nullptr;
    }
    if (m_langBarButton) {
        m_langBarButton->detachOwner();
        m_langBarButton->Release();
        m_langBarButton = nullptr;
    }
    m_candidateWindow.destroy();
    m_floatingBarWindow.destroy();
    m_inputBufferWindow.destroy();
    m_punctuationKeyboardWindow.destroy();
    m_notifyWindow.destroy();
    m_toolTipWindow.destroy();
    m_symbolWindow.destroy();
    hideAllRemotePopups();
    m_uiHostClient.destroy();
    DllRelease();
}

STDMETHODIMP KeyKeyTextService::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) {
        return E_INVALIDARG;
    }
    *ppvObj = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfTextInputProcessor) ||
        IsEqualIID(riid, IID_ITfTextInputProcessorEx)) {
        *ppvObj = static_cast<ITfTextInputProcessorEx*>(this);
    } else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
        *ppvObj = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfThreadFocusSink)) {
        *ppvObj = static_cast<ITfThreadFocusSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfActiveLanguageProfileNotifySink)) {
        *ppvObj = static_cast<ITfActiveLanguageProfileNotifySink*>(this);
    } else if (IsEqualIID(riid, IID_ITfKeyEventSink)) {
        *ppvObj = static_cast<ITfKeyEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
        *ppvObj = static_cast<ITfCompositionSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfTextLayoutSink)) {
        *ppvObj = static_cast<ITfTextLayoutSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfTextEditSink)) {
        *ppvObj = static_cast<ITfTextEditSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfCompartmentEventSink)) {
        *ppvObj = static_cast<ITfCompartmentEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider)) {
        *ppvObj = static_cast<ITfDisplayAttributeProvider*>(this);
    } else if (IsEqualIID(riid, IID_ITfFunction) || IsEqualIID(riid, IID_ITfFnConfigure)) {
        *ppvObj = static_cast<ITfFnConfigure*>(this);
    }

    if (*ppvObj) {
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) KeyKeyTextService::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
}

STDMETHODIMP_(ULONG) KeyKeyTextService::Release() {
    LONG c = InterlockedDecrement(&m_refCount);
    if (c == 0) {
        delete this;
    }
    return static_cast<ULONG>(c);
}

STDMETHODIMP KeyKeyTextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    return ActivateEx(ptim, tid, 0);
}

STDMETHODIMP KeyKeyTextService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) {
    if (!ptim) {
        return E_INVALIDARG;
    }
    if (m_threadMgr) {
        Deactivate();
    }

    auto runtime = KeyKeyEngineRuntime::SharedInstance(g_hInstance);
    if (!runtime || !runtime->isInitialized()) {
        m_session.reset();
        m_runtime.reset();
        return E_FAIL;
    }
    runtime->checkConfigStampsNow();
    auto session = runtime->createSession();
    if (!session) {
        m_session.reset();
        m_runtime.reset();
        return E_FAIL;
    }

    m_threadMgr = ptim;
    m_threadMgr->AddRef();
    m_clientId = tid;
    m_activateFlags = dwFlags;
    // Windows 11 UWP/XAML/SearchHost expose TF_TMF_IMMERSIVEMODE via ITfThreadMgrEx::GetActiveFlags,
    // not via ActivateEx dwFlags. Merge authoritative thread-manager flags so immersive hosts are
    // distinguished from non-immersive fullscreen DirectX UILess games.
    ITfThreadMgrEx* tmEx = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfThreadMgrEx, reinterpret_cast<void**>(&tmEx))) && tmEx) {
        DWORD activeFlags = 0;
        if (SUCCEEDED(tmEx->GetActiveFlags(&activeFlags))) {
            m_activateFlags |= (activeFlags & (TF_TMF_IMMERSIVEMODE | TF_TMF_SECUREMODE | TF_TMF_UIELEMENTENABLEDONLY));
        }
        tmEx->Release();
    }
    m_hasExplicitFocusLoss = false;
    m_hasThreadFocusLoss = false;
    m_isProfileActive = true;
    m_hasValidCaretRect = false;
    m_useRemoteUiHost = false;
    m_remoteCandidateVisible = false;
    m_remoteFloatingBarVisible = false;
    m_remoteInputBufferVisible = false;
    m_remotePunctKeyboardVisible = false;
    m_remoteSymbolWindowVisible = false;
    m_remoteSymbolCategories.clear();
    resetInlineCompositionCache();
    disarmFirstKeyPromotion(true);
    m_symbolWindowWanted = false;
    m_usingFloatingInputBuffer = false;
    m_lastInputBufferData = {};
    m_sawSelfActiveKeyboardProfile = false;
    m_pendingAsyncEditCount = 0;
    invalidateInputScopeCache();
    setCompositionContext(nullptr);
    m_pendingCommitText.clear();
    m_pendingCommitContext = nullptr;
    m_lastEditHr = S_OK;

    m_runtime = std::move(runtime);
    m_session = std::move(session);
    m_session->activate();

    initDisplayAttributeAtoms();

    if (!initThreadMgrEventSink()) {
        Deactivate();
        m_runtime.reset();
        return E_FAIL;
    }
    // Non-fatal on minimal mock hosts that do not expose IID_ITfThreadFocusSink or IID_ITfActiveLanguageProfileNotifySink.
    (void)initThreadFocusSink();
    (void)initActiveLanguageProfileNotifySink();
    if (!initKeyEventSink()) {
        Deactivate();
        m_runtime.reset();
        return E_FAIL;
    }

    registerPreservedKeys();
    initLangBarItem();
    initCompartments();
    refreshSelfActiveKeyboardProfileFlag();

    ITfDocumentMgr* focusedDoc = nullptr;
    if (SUCCEEDED(m_threadMgr->GetFocus(&focusedDoc)) && focusedDoc) {
        focusedDoc->GetTop(&m_activeContext);
        focusedDoc->Release();
        if (m_activeContext) {
            adviseTextLayoutSink(m_activeContext);
            primeCaretRectFromContext(m_activeContext);
            primeInputScopeForContext(m_activeContext);
        }
    }
    if (isFloatingBarEnabled()) {
        ensureFloatingBarWindow();
    }
    UiHostClient::EnsureHostProcessRunning(g_hInstance);
    syncFloatingBar(true, true, true);
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::Deactivate() {
    ++m_editGeneration;
    m_pendingCommitText.clear();
    m_pendingCommitContext = nullptr;
    m_hasExplicitFocusLoss = false;
    m_hasThreadFocusLoss = false;
    m_hasValidCaretRect = false;
    resetInlineCompositionCache();
    disarmFirstKeyPromotion(true);
    m_symbolWindowWanted = false;
    m_usingFloatingInputBuffer = false;
    m_lastInputBufferData = {};
    m_sawSelfActiveKeyboardProfile = false;
    m_pendingAsyncEditCount = 0;
    invalidateInputScopeCache();

    endUIElementIfNeeded();
    if (m_uiElement) {
        m_uiElement->setShowCallback(nullptr);
        m_uiElement->setBehaviorCallbacks(nullptr, nullptr, nullptr);
        m_uiElement->setDocumentMgr(nullptr);
        m_uiElement->Release();
        m_uiElement = nullptr;
    }
    const bool evicting = KeyKeyEngineRuntime::IsEvictionSignaled(g_hInstance);
    if (evicting) {
        m_candidateWindow.destroy();
        m_floatingBarWindow.destroy();
        m_inputBufferWindow.destroy();
        m_punctuationKeyboardWindow.destroy();
        m_notifyWindow.destroy();
        m_toolTipWindow.destroy();
        m_symbolWindow.destroy();
    } else {
        m_candidateWindow.hide();
        m_floatingBarWindow.hide();
        m_inputBufferWindow.hide();
        m_punctuationKeyboardWindow.hide();
        m_notifyWindow.hide();
        m_toolTipWindow.hide();
        m_symbolWindow.hide();
    }
    hideAllRemotePopups();
    m_uiHostClient.destroy();
    m_useRemoteUiHost = false;
    m_remoteSymbolCategories.clear();

    uninitCompartments();
    uninitLangBarItem();
    unregisterPreservedKeys();
    uninitKeyEventSink();
    uninitActiveLanguageProfileNotifySink();
    uninitThreadFocusSink();
    uninitThreadMgrEventSink();
    unadviseTextLayoutSink();
    m_isProfileActive = false;

    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    setCompositionContext(nullptr);
    invalidateInputScopeCache();
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }

    // Critical invariant: destroy EngineSession in Deactivate so SmartMandarin flushes learned bigrams to disk,
    // and reset m_runtime on this service instance; the process-wide warm cache stays ready across Win+Space
    // and is evicted cleanly in DllCanUnloadNow() or immediately when Local\KeyKeyWin_EvictRuntimeEvent is signaled.
    if (m_session) {
        m_session->deactivate();
        m_session.reset();
    }
    m_hasSavedEvictModes = false;
    m_savedEvictAlphaMode = false;
    m_savedEvictFullWidthMode = false;
    m_runtime.reset();
    if (evicting || KeyKeyEngineRuntime::IsEvictionSignaled(g_hInstance)) {
        m_candidateWindow.destroy();
        m_floatingBarWindow.destroy();
        m_inputBufferWindow.destroy();
        m_punctuationKeyboardWindow.destroy();
        m_notifyWindow.destroy();
        m_toolTipWindow.destroy();
        m_symbolWindow.destroy();
        KeyKeyEngineRuntime::EvictSharedInstance();
        EvictSharedDirect2DFactories();
    }

    if (m_threadMgr) {
        m_threadMgr->Release();
        m_threadMgr = nullptr;
    }
    m_clientId = TF_CLIENTID_NULL;
    m_activateFlags = 0;
    return S_OK;
}

bool KeyKeyTextService::initThreadMgrEventSink() {
    if (!m_threadMgr) {
        return false;
    }
    ITfSource* source = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) || !source) {
        return false;
    }
    HRESULT hr = source->AdviseSink(IID_ITfThreadMgrEventSink,
                                    static_cast<ITfThreadMgrEventSink*>(this),
                                    &m_threadMgrEventSinkCookie);
    source->Release();
    return SUCCEEDED(hr);
}

void KeyKeyTextService::uninitThreadMgrEventSink() {
    if (!m_threadMgr || m_threadMgrEventSinkCookie == TF_INVALID_COOKIE) {
        return;
    }
    ITfSource* source = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
        source->UnadviseSink(m_threadMgrEventSinkCookie);
        source->Release();
    }
    m_threadMgrEventSinkCookie = TF_INVALID_COOKIE;
}

bool KeyKeyTextService::initThreadFocusSink() {
    if (!m_threadMgr) {
        return false;
    }
    ITfSource* source = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) || !source) {
        return false;
    }
    DWORD cookie = TF_INVALID_COOKIE;
    HRESULT hr = source->AdviseSink(IID_ITfThreadFocusSink,
                                    static_cast<ITfThreadFocusSink*>(this),
                                    &cookie);
    source->Release();
    if (SUCCEEDED(hr) && cookie != TF_INVALID_COOKIE) {
        m_threadFocusSinkCookie = cookie;
        return true;
    }
    return false;
}

void KeyKeyTextService::uninitThreadFocusSink() {
    if (!m_threadMgr || m_threadFocusSinkCookie == TF_INVALID_COOKIE) {
        return;
    }
    ITfSource* source = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
        source->UnadviseSink(m_threadFocusSinkCookie);
        source->Release();
    }
    m_threadFocusSinkCookie = TF_INVALID_COOKIE;
}

bool KeyKeyTextService::initActiveLanguageProfileNotifySink() {
    if (!m_threadMgr) {
        return false;
    }
    ITfSource* source = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) || !source) {
        return false;
    }
    DWORD cookie = TF_INVALID_COOKIE;
    HRESULT hr = source->AdviseSink(IID_ITfActiveLanguageProfileNotifySink,
                                    static_cast<ITfActiveLanguageProfileNotifySink*>(this),
                                    &cookie);
    source->Release();
    if (SUCCEEDED(hr) && cookie != TF_INVALID_COOKIE) {
        m_activeProfileSinkCookie = cookie;
        return true;
    }
    return false;
}

void KeyKeyTextService::uninitActiveLanguageProfileNotifySink() {
    if (!m_threadMgr || m_activeProfileSinkCookie == TF_INVALID_COOKIE) {
        return;
    }
    ITfSource* source = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
        source->UnadviseSink(m_activeProfileSinkCookie);
        source->Release();
    }
    m_activeProfileSinkCookie = TF_INVALID_COOKIE;
}

bool KeyKeyTextService::initKeyEventSink() {
    if (!m_threadMgr) {
        return false;
    }
    ITfKeystrokeMgr* keyMgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keyMgr))) || !keyMgr) {
        return false;
    }
    HRESULT hr = keyMgr->AdviseKeyEventSink(m_clientId, static_cast<ITfKeyEventSink*>(this), TRUE);
    keyMgr->Release();
    return SUCCEEDED(hr);
}

void KeyKeyTextService::uninitKeyEventSink() {
    if (!m_threadMgr) {
        return;
    }
    ITfKeystrokeMgr* keyMgr = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keyMgr))) && keyMgr) {
        keyMgr->UnadviseKeyEventSink(m_clientId);
        keyMgr->Release();
    }
}

void KeyKeyTextService::registerPreservedKeys() {
    if (!m_threadMgr) {
        return;
    }
    ITfKeystrokeMgr* keyMgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keyMgr))) || !keyMgr) {
        return;
    }

    TF_PRESERVEDKEY pkFullWidth = {VK_SPACE, TF_MOD_SHIFT};
    keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_FullWidth, &pkFullWidth, L"Full/Half Width", 15);

    m_cyclePreservedKeyRegistered = false;
    if (!m_runtime || m_runtime->appearanceSettings().toggleInputMethodWithCtrlBackslash) {
        TF_PRESERVEDKEY pkCycle = {VK_OEM_5, TF_MOD_CONTROL};
        if (SUCCEEDED(keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_CycleIM, &pkCycle, L"Cycle Input Method", 18))) {
            m_cyclePreservedKeyRegistered = true;
        }
    }

    m_symbolPreservedKeyRegistered = false;
    if (isPunctuationKeyboardAvailable()) {
        TF_PRESERVEDKEY pkSymbol = {VK_OEM_COMMA, TF_MOD_CONTROL | TF_MOD_ALT};
        if (SUCCEEDED(keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_Symbol, &pkSymbol, L"Punctuation Keyboard", 20))) {
            m_symbolPreservedKeyRegistered = true;
        }
    }

    m_symbolTablePreservedKeyRegistered = false;
    if (isSymbolPickerAvailable()) {
        TF_PRESERVEDKEY pkTable = {VK_OEM_PERIOD, TF_MOD_CONTROL | TF_MOD_ALT};
        if (SUCCEEDED(keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_SymbolTable, &pkTable, L"Symbol Table", 12))) {
            m_symbolTablePreservedKeyRegistered = true;
        }
    }

    m_simpToggleVk = resolveDesiredSimpToggleVk();
    if (m_simpToggleVk != 0) {
        TF_PRESERVEDKEY pkSimp = {m_simpToggleVk, TF_MOD_CONTROL | TF_MOD_ALT};
        keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_SimpToggle, &pkSimp, L"Simplified Output", 17);
    }

    keyMgr->Release();
}

UINT KeyKeyTextService::resolveDesiredSimpToggleVk() const {
    if (!m_runtime) {
        return 0;
    }
    std::string toggleKey = m_runtime->appearanceSettings().chineseConverterToggleKey;
    if (toggleKey.empty()) {
        return 0;
    }
    char ch = toggleKey[0];
    if (ch >= 'a' && ch <= 'z') {
        ch = static_cast<char>(ch - 'a' + 'A');
    }
    if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
        return static_cast<UINT>(static_cast<unsigned char>(ch));
    }
    return 0;
}

void KeyKeyTextService::syncDynamicPreservedKeys() {
    if (!m_threadMgr) {
        return;
    }
    const UINT desiredVk = resolveDesiredSimpToggleVk();
    const bool wantCycle = !m_runtime || m_runtime->appearanceSettings().toggleInputMethodWithCtrlBackslash;
    if (desiredVk == m_simpToggleVk && wantCycle == m_cyclePreservedKeyRegistered) {
        return;
    }
    ITfKeystrokeMgr* keyMgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keyMgr))) || !keyMgr) {
        return;
    }
    if (wantCycle != m_cyclePreservedKeyRegistered) {
        TF_PRESERVEDKEY pkCycle = {VK_OEM_5, TF_MOD_CONTROL};
        if (wantCycle) {
            if (SUCCEEDED(keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_CycleIM, &pkCycle, L"Cycle Input Method", 18))) {
                m_cyclePreservedKeyRegistered = true;
            }
        } else {
            keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_CycleIM, &pkCycle);
            m_cyclePreservedKeyRegistered = false;
        }
    }
    if (desiredVk != m_simpToggleVk) {
        if (m_simpToggleVk != 0) {
            TF_PRESERVEDKEY oldPk = {m_simpToggleVk, TF_MOD_CONTROL | TF_MOD_ALT};
            keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_SimpToggle, &oldPk);
        }
        if (desiredVk == 0) {
            m_simpToggleVk = 0;
        } else {
            TF_PRESERVEDKEY newPk = {desiredVk, TF_MOD_CONTROL | TF_MOD_ALT};
            if (SUCCEEDED(keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_SimpToggle, &newPk, L"Simplified Output", 17))) {
                m_simpToggleVk = desiredVk;
            } else {
                m_simpToggleVk = 0;
            }
        }
    }
    keyMgr->Release();
}

void KeyKeyTextService::unregisterPreservedKeys() {
    if (!m_threadMgr) {
        return;
    }
    ITfKeystrokeMgr* keyMgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keyMgr))) || !keyMgr) {
        return;
    }
    TF_PRESERVEDKEY pkFullWidth = {VK_SPACE, TF_MOD_SHIFT};
    keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_FullWidth, &pkFullWidth);
    if (m_cyclePreservedKeyRegistered) {
        TF_PRESERVEDKEY pkCycle = {VK_OEM_5, TF_MOD_CONTROL};
        keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_CycleIM, &pkCycle);
        m_cyclePreservedKeyRegistered = false;
    }
    if (m_symbolPreservedKeyRegistered) {
        TF_PRESERVEDKEY pkSymbol = {VK_OEM_COMMA, TF_MOD_CONTROL | TF_MOD_ALT};
        keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_Symbol, &pkSymbol);
        m_symbolPreservedKeyRegistered = false;
    }
    if (m_symbolTablePreservedKeyRegistered) {
        TF_PRESERVEDKEY pkTable = {VK_OEM_PERIOD, TF_MOD_CONTROL | TF_MOD_ALT};
        keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_SymbolTable, &pkTable);
        m_symbolTablePreservedKeyRegistered = false;
    }
    if (m_simpToggleVk != 0) {
        TF_PRESERVEDKEY pkSimp = {m_simpToggleVk, TF_MOD_CONTROL | TF_MOD_ALT};
        keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_SimpToggle, &pkSimp);
        m_simpToggleVk = 0;
    }
    keyMgr->Release();
}

void KeyKeyTextService::initLangBarItem() {
    if (!m_threadMgr || IsSecureMode(m_activateFlags)) {
        return;
    }
    ITfLangBarItemMgr* mgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&mgr))) || !mgr) {
        return;
    }
    m_langBarButton = new (std::nothrow) KeyKeyLangBarButton(this);
    if (m_langBarButton) {
        if (FAILED(mgr->AddItem(static_cast<ITfLangBarItemButton*>(m_langBarButton)))) {
            m_langBarButton->detachOwner();
            m_langBarButton->Release();
            m_langBarButton = nullptr;
        }
    }
    mgr->Release();
}

void KeyKeyTextService::uninitLangBarItem() {
    if (!m_langBarButton) {
        return;
    }
    if (m_threadMgr) {
        ITfLangBarItemMgr* mgr = nullptr;
        if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&mgr))) && mgr) {
            mgr->RemoveItem(static_cast<ITfLangBarItemButton*>(m_langBarButton));
            mgr->Release();
        }
    }
    m_langBarButton->detachOwner();
    m_langBarButton->Release();
    m_langBarButton = nullptr;
}

void KeyKeyTextService::initDisplayAttributeAtoms() {
    ITfCategoryMgr* catMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfCategoryMgr, reinterpret_cast<void**>(&catMgr))) && catMgr) {
        catMgr->RegisterGUID(GUID_KeyKeyDisplayAttrInput, &m_inputAttrAtom);
        catMgr->RegisterGUID(GUID_KeyKeyDisplayAttrTarget, &m_targetAttrAtom);
        catMgr->Release();
    }
}

void KeyKeyTextService::adviseTextLayoutSink(ITfContext* context) {
    if (m_layoutSinkContext == context) {
        return;
    }
    unadviseTextLayoutSink();
    if (!context) {
        return;
    }
    ITfSource* source = nullptr;
    if (SUCCEEDED(context->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
        DWORD layoutCookie = TF_INVALID_COOKIE;
        DWORD editCookie = TF_INVALID_COOKIE;
        const bool advisedLayout =
            SUCCEEDED(source->AdviseSink(IID_ITfTextLayoutSink,
                                         static_cast<ITfTextLayoutSink*>(this),
                                         &layoutCookie)) && layoutCookie != TF_INVALID_COOKIE;
        const bool advisedEdit =
            SUCCEEDED(source->AdviseSink(IID_ITfTextEditSink,
                                         static_cast<ITfTextEditSink*>(this),
                                         &editCookie)) && editCookie != TF_INVALID_COOKIE;
        if (advisedLayout || advisedEdit) {
            m_layoutSinkContext = context;
            m_layoutSinkContext->AddRef();
            m_textLayoutSinkCookie = advisedLayout ? layoutCookie : TF_INVALID_COOKIE;
            m_textEditSinkCookie = advisedEdit ? editCookie : TF_INVALID_COOKIE;
        }
        source->Release();
    }
}

void KeyKeyTextService::unadviseTextLayoutSink() {
    if (m_layoutSinkContext) {
        if (m_textLayoutSinkCookie != TF_INVALID_COOKIE || m_textEditSinkCookie != TF_INVALID_COOKIE) {
            ITfSource* source = nullptr;
            if (SUCCEEDED(m_layoutSinkContext->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
                if (m_textLayoutSinkCookie != TF_INVALID_COOKIE) {
                    source->UnadviseSink(m_textLayoutSinkCookie);
                }
                if (m_textEditSinkCookie != TF_INVALID_COOKIE) {
                    source->UnadviseSink(m_textEditSinkCookie);
                }
                source->Release();
            }
            m_textLayoutSinkCookie = TF_INVALID_COOKIE;
            m_textEditSinkCookie = TF_INVALID_COOKIE;
        }
        m_layoutSinkContext->Release();
        m_layoutSinkContext = nullptr;
    }
    m_textLayoutSinkCookie = TF_INVALID_COOKIE;
    m_textEditSinkCookie = TF_INVALID_COOKIE;
}

void KeyKeyTextService::initCompartments() {
    if (!m_threadMgr) {
        return;
    }
    ITfCompartmentMgr* compMgr = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) && compMgr) {
        auto adviseComp = [&](REFGUID guid, DWORD& outCookie) {
            ITfCompartment* comp = nullptr;
            if (SUCCEEDED(compMgr->GetCompartment(guid, &comp)) && comp) {
                ITfSource* source = nullptr;
                if (SUCCEEDED(comp->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
                    DWORD cookie = TF_INVALID_COOKIE;
                    if (SUCCEEDED(source->AdviseSink(IID_ITfCompartmentEventSink,
                                                     static_cast<ITfCompartmentEventSink*>(this),
                                                     &cookie))) {
                        outCookie = cookie;
                    }
                    source->Release();
                }
                comp->Release();
            }
        };
        adviseComp(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, m_openCloseCompSinkCookie);
        adviseComp(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, m_conversionCompSinkCookie);
        compMgr->Release();
    }
    syncCompartmentsFromSession();
}

void KeyKeyTextService::uninitCompartments() {
    if (m_threadMgr &&
        (m_openCloseCompSinkCookie != TF_INVALID_COOKIE || m_conversionCompSinkCookie != TF_INVALID_COOKIE)) {
        ITfCompartmentMgr* compMgr = nullptr;
        if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) && compMgr) {
            auto unadviseComp = [&](REFGUID guid, DWORD& cookie) {
                if (cookie == TF_INVALID_COOKIE) {
                    return;
                }
                ITfCompartment* comp = nullptr;
                if (SUCCEEDED(compMgr->GetCompartment(guid, &comp)) && comp) {
                    ITfSource* source = nullptr;
                    if (SUCCEEDED(comp->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source))) && source) {
                        source->UnadviseSink(cookie);
                        source->Release();
                    }
                    comp->Release();
                }
                cookie = TF_INVALID_COOKIE;
            };
            unadviseComp(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, m_openCloseCompSinkCookie);
            unadviseComp(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, m_conversionCompSinkCookie);
            compMgr->Release();
        }
    }
    m_openCloseCompSinkCookie = TF_INVALID_COOKIE;
    m_conversionCompSinkCookie = TF_INVALID_COOKIE;
}

void KeyKeyTextService::syncCompartmentsFromSession() {
    if (!m_threadMgr || !m_session || m_updatingCompartments) {
        return;
    }
    struct Guard {
        bool& flag;
        explicit Guard(bool& f) : flag(f) { flag = true; }
        ~Guard() { flag = false; }
    } guard(m_updatingCompartments);

    ITfCompartmentMgr* compMgr = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) && compMgr) {
        const bool isAlpha = m_session->isAlphanumericMode();
        const bool isFull = m_session->isFullWidthMode();

        ITfCompartment* openClose = nullptr;
        if (SUCCEEDED(compMgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &openClose)) && openClose) {
            const LONG wantOpen = isAlpha ? 0 : 1;
            VARIANT cur;
            VariantInit(&cur);
            bool matches = (SUCCEEDED(openClose->GetValue(&cur)) && cur.vt == VT_I4 && cur.lVal == wantOpen);
            VariantClear(&cur);
            if (!matches) {
                VARIANT var;
                VariantInit(&var);
                var.vt = VT_I4;
                var.lVal = wantOpen;
                openClose->SetValue(m_clientId, &var);
            }
            openClose->Release();
        }

        ITfCompartment* conv = nullptr;
        if (SUCCEEDED(compMgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, &conv)) && conv) {
            const LONG modeBits = (isAlpha ? TF_CONVERSIONMODE_ALPHANUMERIC : TF_CONVERSIONMODE_NATIVE) |
                                  (isFull ? TF_CONVERSIONMODE_FULLSHAPE : 0);
            VARIANT cur;
            VariantInit(&cur);
            LONG curVal = 0;
            bool hasCur = (SUCCEEDED(conv->GetValue(&cur)) && cur.vt == VT_I4);
            if (hasCur) {
                curVal = cur.lVal;
            }
            VariantClear(&cur);
            const LONG wantConv = (curVal & ~(TF_CONVERSIONMODE_NATIVE | TF_CONVERSIONMODE_FULLSHAPE)) | modeBits;
            if (!hasCur || curVal != wantConv) {
                VARIANT var;
                VariantInit(&var);
                var.vt = VT_I4;
                var.lVal = wantConv;
                conv->SetValue(m_clientId, &var);
            }
            conv->Release();
        }
        compMgr->Release();
    }
    if (m_langBarButton) {
        m_langBarButton->notifyUpdate();
    }
    syncFloatingBar(false, false);
}

void KeyKeyTextService::setCompositionContext(ITfContext* context) {
    if (m_compositionContext == context) {
        return;
    }
    if (context) {
        context->AddRef();
    }
    if (m_compositionContext) {
        m_compositionContext->Release();
    }
    m_compositionContext = context;
}

void KeyKeyTextService::setCachedInputScopeContext(ITfContext* context, bool isPassword) {
    if (m_cachedInputScopeContext != context) {
        if (context) {
            context->AddRef();
        }
        if (m_cachedInputScopeContext) {
            m_cachedInputScopeContext->Release();
        }
        m_cachedInputScopeContext = context;
    }
    m_cachedInputScopeIsPassword = context ? isPassword : false;
}

void KeyKeyTextService::clearCachedInputScopeContext() {
    setCachedInputScopeContext(nullptr, false);
}

void KeyKeyTextService::setPendingInputScopeProbeContext(ITfContext* context) {
    if (m_pendingInputScopeProbeContext == context) {
        return;
    }
    if (context) {
        context->AddRef();
    }
    if (m_pendingInputScopeProbeContext) {
        m_pendingInputScopeProbeContext->Release();
    }
    m_pendingInputScopeProbeContext = context;
}

void KeyKeyTextService::invalidateInputScopeCache() {
    ++m_inputScopeGeneration;
    clearCachedInputScopeContext();
    setPendingInputScopeProbeContext(nullptr);
}

void KeyKeyTextService::primeInputScopeForContext(ITfContext* context) {
    if (!context || !m_threadMgr || m_hasExplicitFocusLoss) {
        return;
    }
    if (m_cachedInputScopeContext == context || m_pendingInputScopeProbeContext == context) {
        return;
    }
    (void)isContextDisabledOrPassword(context, false);
}

bool KeyKeyTextService::isKeyKeyActiveKeyboardProfile(bool* outQuerySucceeded) const {
    if (outQuerySucceeded) {
        *outQuerySucceeded = false;
    }
    if (m_activeProfileOverrideForTest >= 0) {
        if (outQuerySucceeded) {
            *outQuerySucceeded = true;
        }
        return m_activeProfileOverrideForTest != 0;
    }
    ITfInputProcessorProfileMgr* profileMgr = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_TF_InputProcessorProfiles,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_ITfInputProcessorProfileMgr,
        reinterpret_cast<void**>(&profileMgr));
    if (FAILED(hr) || !profileMgr) {
        return true;
    }
    TF_INPUTPROCESSORPROFILE prof = {};
    HRESULT hrGet = profileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &prof);
    profileMgr->Release();
    if (FAILED(hrGet)) {
        return true;
    }
    if (outQuerySucceeded) {
        *outQuerySucceeded = true;
    }
    return prof.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
           IsEqualCLSID(prof.clsid, CLSID_KeyKeyTextService) != FALSE &&
           IsEqualGUID(prof.guidProfile, GUID_KeyKeyProfile) != FALSE;
}

void KeyKeyTextService::refreshSelfActiveKeyboardProfileFlag() {
    bool queried = false;
    if (isKeyKeyActiveKeyboardProfile(&queried) && queried) {
        m_sawSelfActiveKeyboardProfile = true;
    }
}

void KeyKeyTextService::resetInlineCompositionCache() {
    m_lastInlineComposingText.clear();
    m_lastInlineHighlightRanges.clear();
    m_lastFloatingComposingText.clear();
    m_lastCursorIndex = 0;
}

void KeyKeyTextService::setAdoptTrailingPreedit(const ITfContext* context,
                                                std::wstring text,
                                                bool requireContextStart) {
    if (text.empty()) {
        clearAdoptTrailingPreedit();
        return;
    }
    m_adoptTrailingPreedit = std::move(text);
    m_adoptTrailingPreeditContext = context;
    m_adoptRequireContextStart = requireContextStart;
}

void KeyKeyTextService::clearAdoptTrailingPreedit() {
    m_adoptTrailingPreedit.clear();
    m_adoptTrailingPreeditContext = nullptr;
    m_adoptRequireContextStart = false;
}

void KeyKeyTextService::disarmFirstKeyPromotion(bool clearAdoptPreedit) {
    m_firstKeyPromotionArmed = false;
    m_firstKeyPromotionTick = 0;
    m_firstKeyPromotionOriginContext = nullptr;
    m_firstKeyPromotionOriginRootHwnd = nullptr;
    m_firstKeyPromotionOriginTransitory = false;
    m_firstKeyPromotionOriginTerminated = false;
    m_firstKeyPromotionText.clear();
    if (clearAdoptPreedit) {
        clearAdoptTrailingPreedit();
    }
}

bool KeyKeyTextService::canPromoteFirstKeyComposition(const ITfContext* nextContext, bool allowNullTarget) const {
    if (!m_firstKeyPromotionArmed ||
        m_firstKeyPromotionText.empty() ||
        !m_session ||
        !m_session->isComposing() ||
        !m_isProfileActive ||
        m_hasExplicitFocusLoss ||
        m_hasThreadFocusLoss ||
        IsAnyMouseButtonPhysicallyDown()) {
        return false;
    }
    const ULONGLONG now = GetTickCount64();
    if (now < m_firstKeyPromotionTick || (now - m_firstKeyPromotionTick) > kFirstKeyPromotionWindowMs) {
        return false;
    }
    if (!allowNullTarget) {
        if (!nextContext || nextContext == m_firstKeyPromotionOriginContext) {
            return false;
        }
        HWND targetRoot = QueryContextRootHwnd(const_cast<ITfContext*>(nextContext));
        if (!m_firstKeyPromotionOriginRootHwnd ||
            !targetRoot ||
            targetRoot != m_firstKeyPromotionOriginRootHwnd) {
            return false;
        }
    }
    return true;
}

bool KeyKeyTextService::isValidCrossContextPromotionTarget(ITfContext* nextContext) const {
    if (!nextContext || m_firstKeyPromotionText.empty()) {
        return false;
    }
    const bool originTerminatedOrTransitory =
        m_firstKeyPromotionOriginTerminated || m_firstKeyPromotionOriginTransitory;
    const std::wstring expected = m_firstKeyPromotionText;
    bool ranRead = false;
    bool validTarget = false;

    auto* readSess = new (std::nothrow) KeyKeyEditSession(
        [nextContext, expected, originTerminatedOrTransitory, &ranRead, &validTarget](TfEditCookie ec) -> HRESULT {
            ranRead = true;
            TF_SELECTION sel = {};
            ULONG fetched = 0;
            if (FAILED(nextContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) ||
                fetched == 0 || !sel.range) {
                return S_OK;
            }
            BOOL isEmpty = FALSE;
            if (FAILED(sel.range->IsEmpty(ec, &isEmpty)) || !isEmpty) {
                sel.range->Release();
                return S_OK;
            }

            ITfRange* afterRange = nullptr;
            LONG shiftedAfter = 0;
            bool caretAtEnd = false;
            if (SUCCEEDED(sel.range->Clone(&afterRange)) && afterRange) {
                if (SUCCEEDED(afterRange->ShiftEnd(ec, 1, &shiftedAfter, nullptr)) && shiftedAfter == 0) {
                    caretAtEnd = true;
                }
                afterRange->Release();
            }
            if (!caretAtEnd) {
                sel.range->Release();
                return S_OK;
            }

            ITfRange* beforeRange = nullptr;
            if (SUCCEEDED(sel.range->Clone(&beforeRange)) && beforeRange) {
                const LONG expectedLen = static_cast<LONG>(expected.size());
                LONG shiftedBefore = 0;
                if (SUCCEEDED(beforeRange->ShiftStart(ec, -(expectedLen + 1), &shiftedBefore, nullptr))) {
                    if (shiftedBefore == -expectedLen) {
                        std::wstring existing(expected.size(), L'\0');
                        ULONG got = 0;
                        if (SUCCEEDED(beforeRange->GetText(ec, 0, &existing[0], static_cast<ULONG>(existing.size()), &got)) &&
                            got == static_cast<ULONG>(expected.size()) &&
                            existing == expected) {
                            validTarget = true;
                        }
                    } else if (shiftedBefore == 0 && originTerminatedOrTransitory) {
                        validTarget = true;
                    }
                }
                beforeRange->Release();
            }
            sel.range->Release();
            return S_OK;
        });
    if (!readSess) {
        return false;
    }
    HRESULT hrSession = E_FAIL;
    HRESULT hrReq = nextContext->RequestEditSession(m_clientId, readSess, TF_ES_SYNC | TF_ES_READ, &hrSession);
    readSess->Release();
    if (ranRead && SUCCEEDED(hrReq) && SUCCEEDED(hrSession)) {
        return validTarget;
    }
    if (hrReq == TF_E_SYNCHRONOUS || (SUCCEEDED(hrReq) && hrSession == TF_E_SYNCHRONOUS)) {
        return originTerminatedOrTransitory;
    }
    return false;
}

void KeyKeyTextService::ensureActiveContext(ITfContext* context) {
    if (!context || context == m_activeContext) {
        return;
    }
    const bool switchingAwayFromOtherContext =
        (m_compositionContext != nullptr && m_compositionContext != context) ||
        (m_activeContext != nullptr && m_activeContext != context);
    bool promoteFirstKey = false;
    std::wstring promotePreedit;
    if (switchingAwayFromOtherContext) {
        m_hasValidCaretRect = false;
        dismissToolTipWindow();
        promoteFirstKey =
            canPromoteFirstKeyComposition(context, false) &&
            !isContextDisabledOrPassword(context) &&
            isValidCrossContextPromotionTarget(context);
    }
    if (promoteFirstKey) {
        promotePreedit = m_firstKeyPromotionText;
        disarmFirstKeyPromotion(true);
        detachCompositionWithoutClearingSession(m_compositionContext ? m_compositionContext : m_activeContext);
    } else if (switchingAwayFromOtherContext &&
        (m_composition != nullptr ||
         m_usingFloatingInputBuffer ||
         (m_session && (m_session->isComposing() || m_session->isCandidateVisible())))) {
        cleanupCompositionForContextSwitch(m_compositionContext ? m_compositionContext : m_activeContext);
    } else {
        disarmFirstKeyPromotion(true);
        if (m_pendingCommitContext && m_pendingCommitContext != context) {
            ++m_editGeneration;
            m_pendingCommitText.clear();
            m_pendingCommitContext = nullptr;
        }
    }
    unadviseTextLayoutSink();
    invalidateInputScopeCache();
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }
    m_activeContext = context;
    m_activeContext->AddRef();
    m_hasExplicitFocusLoss = false;
    m_hasThreadFocusLoss = false;
    adviseTextLayoutSink(m_activeContext);
    primeCaretRectFromContext(m_activeContext);
    primeInputScopeForContext(m_activeContext);
    if (promoteFirstKey && m_activeContext && m_session && m_session->isComposing()) {
        setAdoptTrailingPreedit(m_activeContext, std::move(promotePreedit), true);
        applyStepResult(m_activeContext, m_session->snapshotState(), true);
    }
}

void KeyKeyTextService::cleanupCompositionForContextSwitch(ITfContext* oldContext) {
    disarmFirstKeyPromotion(true);
    if (m_session) {
        m_session->clearComposition();
        m_session->cancelPendingShiftTap();
    }
    detachCompositionWithoutClearingSession(oldContext);
}

void KeyKeyTextService::detachCompositionWithoutClearingSession(ITfContext* oldContext) {
    ++m_editGeneration;
    m_pendingCommitText.clear();
    m_pendingCommitContext = nullptr;
    m_hasValidCaretRect = false;
    resetInlineCompositionCache();
    m_usingFloatingInputBuffer = false;
    m_lastInputBufferData = {};

    m_candidateWindow.hide();
    m_inputBufferWindow.hide();
    m_punctuationKeyboardWindow.hide();
    m_toolTipWindow.hide();
    if (!m_symbolWindow.isInDropdownMenu()) {
        m_symbolWindow.hide();
    }
    if (m_useRemoteUiHost || m_forceRemoteUiHostForTest) {
        if (m_remoteCandidateVisible) { m_uiHostClient.sendHideCandidate(); m_remoteCandidateVisible = false; }
        if (m_remoteInputBufferVisible) { m_uiHostClient.sendHideInputBuffer(); m_remoteInputBufferVisible = false; }
        if (m_remotePunctKeyboardVisible) { m_uiHostClient.sendHidePunctKeyboard(); m_remotePunctKeyboardVisible = false; }
        m_uiHostClient.sendHideNotify(true);
        m_remoteToolTipVisible = false;
        if (m_remoteSymbolWindowVisible) {
            bool symDeferred = false;
            m_uiHostClient.sendHideSymbolWindow(&symDeferred);
            m_remoteSymbolWindowVisible = m_remoteSymbolWindowVisible && symDeferred;
        }
    }
    m_symbolKeyboardNavActive = false;
    endUIElementIfNeeded();

    ITfContext* targetContext = oldContext
        ? oldContext
        : (m_compositionContext ? m_compositionContext : m_activeContext);
    if (targetContext) {
        targetContext->AddRef();
    }
    std::shared_ptr<ITfContext> ctxHolder(targetContext, [](ITfContext* p) {
        if (p) p->Release();
    });

    ITfComposition* staleComp = m_composition;
    m_composition = nullptr;
    setCompositionContext(nullptr);
    if (!staleComp) {
        return;
    }

    std::shared_ptr<ITfComposition> compHolder(staleComp, [](ITfComposition* p) {
        if (p) p->Release();
    });
    if (!ctxHolder || !m_threadMgr) {
        return;
    }

    AddRef();
    std::shared_ptr<KeyKeyTextService> selfHolder(this, [](KeyKeyTextService* p) {
        if (p) p->Release();
    });

    auto finalizeCallback = [selfHolder, ctxHolder, compHolder](TfEditCookie ec) -> HRESULT {
        ITfRange* range = nullptr;
        if (SUCCEEDED(compHolder->GetRange(&range)) && range) {
            selfHolder->clearDisplayAttributes(ec, ctxHolder.get(), range);
            range->Release();
        }
        return compHolder->EndComposition(ec);
    };

    auto* syncSess = new (std::nothrow) KeyKeyEditSession(finalizeCallback);
    if (!syncSess) {
        return;
    }
    HRESULT hrSession = S_OK;
    HRESULT hrReq = ctxHolder->RequestEditSession(m_clientId, syncSess, TF_ES_SYNC | TF_ES_READWRITE, &hrSession);
    syncSess->Release();
    if (hrReq == TF_E_SYNCHRONOUS || (SUCCEEDED(hrReq) && hrSession == TF_E_SYNCHRONOUS)) {
        auto* asyncSess = new (std::nothrow) KeyKeyEditSession(finalizeCallback);
        if (asyncSess) {
            HRESULT hrAsync = S_OK;
            ctxHolder->RequestEditSession(m_clientId, asyncSess, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hrAsync);
            asyncSess->Release();
        }
    }
}

bool KeyKeyTextService::queryCompositionCaretRect(TfEditCookie ec,
                                                  ITfContext* context,
                                                  ITfRange* compRange,
                                                  size_t cursorIndex,
                                                  RECT& outRect) {
    if (!context || !compRange) {
        return false;
    }
    ITfContextView* view = nullptr;
    if (FAILED(context->GetActiveView(&view)) || !view) {
        return false;
    }

    bool measured = false;
    RECT rcExt = {};
    BOOL clipped = FALSE;

    ITfRange* caretRange = nullptr;
    if (SUCCEEDED(compRange->Clone(&caretRange)) && caretRange) {
        TF_HALTCOND haltEnd = {};
        haltEnd.pHaltRange = compRange;
        haltEnd.aHaltPos = TF_ANCHOR_END;
        haltEnd.dwFlags = 0;
        caretRange->Collapse(ec, TF_ANCHOR_START);
        LONG shifted = 0;
        caretRange->ShiftStart(ec, static_cast<LONG>(cursorIndex), &shifted, &haltEnd);
        caretRange->Collapse(ec, TF_ANCHOR_START);
        if (SUCCEEDED(view->GetTextExt(ec, caretRange, &rcExt, &clipped)) &&
            (rcExt.right > rcExt.left || rcExt.bottom > rcExt.top)) {
            outRect = rcExt;
            measured = true;
        }
        caretRange->Release();
    }

    if (!measured) {
        rcExt = {};
        clipped = FALSE;
        if (SUCCEEDED(view->GetTextExt(ec, compRange, &rcExt, &clipped)) &&
            (rcExt.right > rcExt.left || rcExt.bottom > rcExt.top)) {
            outRect = rcExt;
            measured = true;
        }
    }

    view->Release();
    return measured;
}

bool KeyKeyTextService::querySelectionCaretRect(TfEditCookie ec,
                                                ITfContext* context,
                                                RECT& outRect) {
    if (!context) {
        return false;
    }
    ITfContextView* view = nullptr;
    if (FAILED(context->GetActiveView(&view)) || !view) {
        return false;
    }
    TF_SELECTION sel = {};
    ULONG fetched = 0;
    bool measured = false;
    if (SUCCEEDED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) &&
        fetched > 0 && sel.range) {
        RECT rcExt = {};
        BOOL clipped = FALSE;
        ITfRange* caretRange = nullptr;
        if (SUCCEEDED(sel.range->Clone(&caretRange)) && caretRange) {
            caretRange->Collapse(ec, TF_ANCHOR_END);
            if (SUCCEEDED(view->GetTextExt(ec, caretRange, &rcExt, &clipped)) &&
                (rcExt.right > rcExt.left || rcExt.bottom > rcExt.top)) {
                outRect = rcExt;
                measured = true;
            }
            caretRange->Release();
        }
        if (!measured) {
            rcExt = {};
            clipped = FALSE;
            if (SUCCEEDED(view->GetTextExt(ec, sel.range, &rcExt, &clipped)) &&
                (rcExt.right > rcExt.left || rcExt.bottom > rcExt.top)) {
                outRect = rcExt;
                measured = true;
            }
        }
        sel.range->Release();
    }
    view->Release();
    return measured;
}

void KeyKeyTextService::primeCaretRectFromContext(ITfContext* context) {
    if (!context || m_clientId == TF_CLIENTID_NULL) {
        return;
    }
    RECT measuredRect = {};
    bool measured = false;
    auto* readSess = new (std::nothrow) KeyKeyEditSession([this, context, &measuredRect, &measured](TfEditCookie ec) -> HRESULT {
        measured = querySelectionCaretRect(ec, context, measuredRect);
        return S_OK;
    });
    if (!readSess) {
        return;
    }
    HRESULT hrSess = S_OK;
    HRESULT hrReq = context->RequestEditSession(m_clientId, readSess, TF_ES_SYNC | TF_ES_READ, &hrSess);
    readSess->Release();
    if (SUCCEEDED(hrReq) && SUCCEEDED(hrSess) && measured) {
        m_lastCaretRect = measuredRect;
        m_hasValidCaretRect = true;
    }
}

ITfContext* KeyKeyTextService::getFocusedContext() const {
    if (m_threadMgr) {
        ITfDocumentMgr* docMgr = nullptr;
        if (SUCCEEDED(m_threadMgr->GetFocus(&docMgr)) && docMgr) {
            ITfContext* ctx = nullptr;
            docMgr->GetTop(&ctx);
            docMgr->Release();
            if (ctx) {
                return ctx;
            }
        }
    }
    if (m_activeContext) {
        m_activeContext->AddRef();
        return m_activeContext;
    }
    return nullptr;
}

bool KeyKeyTextService::shouldShowOwnCandidatePopup() const {
    return m_hostWantsUiElementWindow &&
           !IsSecureMode(m_activateFlags) &&
           !IsNonImmersiveGameUiLessMode(m_activateFlags);
}

bool KeyKeyTextService::isOwnPopupHwnd(HWND hwnd) const {
    if (!hwnd) {
        return false;
    }
    return hwnd == m_candidateWindow.hwnd() ||
           hwnd == m_floatingBarWindow.hwnd() ||
           hwnd == m_inputBufferWindow.hwnd() ||
           hwnd == m_punctuationKeyboardWindow.hwnd() ||
           hwnd == m_notifyWindow.hwnd() ||
           hwnd == m_toolTipWindow.hwnd() ||
           hwnd == m_symbolWindow.hwnd();
}

HWND KeyKeyTextService::resolveActiveOwnerHwnd(ITfContext* preferredContext) const {
    auto isPreferredHostOwner = [this](HWND norm, bool requireVisible) -> bool {
        if (!norm || isOwnPopupHwnd(norm) || IsPopupOwnerDegraded(norm)) {
            return false;
        }
        if ((GetWindowLongPtrW(norm, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
            return false;
        }
        if (requireVisible && !IsWindowVisible(norm)) {
            return false;
        }
        return true;
    };
    auto tryNormalizeHost = [&](HWND raw, bool requireVisible) -> HWND {
        HWND norm = NormalizePopupOwnerHwnd(raw);
        return isPreferredHostOwner(norm, requireVisible) ? norm : nullptr;
    };
    auto tryContext = [&](ITfContext* ctx, bool requireVisible) -> HWND {
        if (!ctx) {
            return nullptr;
        }
        ITfContextView* view = nullptr;
        HWND viewHwnd = nullptr;
        if (SUCCEEDED(ctx->GetActiveView(&view)) && view) {
            view->GetWnd(&viewHwnd);
            view->Release();
        }
        return tryNormalizeHost(viewHwnd, requireVisible);
    };

    ITfContext* focusedCtx = getFocusedContext();
    auto releaseFocusedCtx = [&]() {
        if (focusedCtx) {
            focusedCtx->Release();
            focusedCtx = nullptr;
        }
    };

    // Pass 1: Prefer a visible, non-minimized, non-cloaked, non-tool top-level host window.
    if (HWND owner = tryContext(preferredContext, true)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(m_compositionContext, true)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(m_activeContext, true)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(focusedCtx, true)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryNormalizeHost(GetFocus(), true)) { releaseFocusedCtx(); return owner; }
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    const bool hasGti = GetGUIThreadInfo(GetCurrentThreadId(), &gti) != FALSE;
    if (hasGti) {
        if (HWND owner = tryNormalizeHost(gti.hwndFocus, true)) { releaseFocusedCtx(); return owner; }
        if (HWND owner = tryNormalizeHost(gti.hwndActive, true)) { releaseFocusedCtx(); return owner; }
    }
    if (HWND owner = tryNormalizeHost(GetForegroundWindow(), true)) { releaseFocusedCtx(); return owner; }

    struct ThreadOwnerSearch {
        const KeyKeyTextService* svc;
        HWND found;
    } search{this, nullptr};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM lp) -> BOOL {
        auto* st = reinterpret_cast<ThreadOwnerSearch*>(lp);
        if (!IsWindowVisible(hwnd) || st->svc->isOwnPopupHwnd(hwnd)) {
            return TRUE;
        }
        HWND norm = NormalizePopupOwnerHwnd(hwnd);
        if (norm && !st->svc->isOwnPopupHwnd(norm) && !IsPopupOwnerDegraded(norm) &&
            (GetWindowLongPtrW(norm, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) == 0) {
            st->found = norm;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    if (search.found) {
        releaseFocusedCtx();
        return search.found;
    }

    // Pass 2: Headless/off-screen fallback (no visible host window on this thread, e.g. unit tests) —
    // still rejects minimized, DWM-cloaked, and WS_EX_TOOLWINDOW helpers.
    if (HWND owner = tryContext(preferredContext, false)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(m_compositionContext, false)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(m_activeContext, false)) { releaseFocusedCtx(); return owner; }
    if (HWND owner = tryContext(focusedCtx, false)) { releaseFocusedCtx(); return owner; }
    releaseFocusedCtx();
    if (HWND owner = tryNormalizeHost(GetFocus(), false)) { return owner; }
    if (hasGti) {
        if (HWND owner = tryNormalizeHost(gti.hwndFocus, false)) { return owner; }
        if (HWND owner = tryNormalizeHost(gti.hwndActive, false)) { return owner; }
    }
    return tryNormalizeHost(GetForegroundWindow(), false);
}

bool KeyKeyTextService::ensureUiHostClient() {
    if (m_uiHostClient.callbackHwnd() && IsWindow(m_uiHostClient.callbackHwnd())) {
        return true;
    }
    return m_uiHostClient.ensureCallbackWindow(
        g_hInstance,
        [this](UiHostCallbackType type, LPARAM lp) {
            handleUiHostCallback(type, lp);
        });
}

void KeyKeyTextService::hideAllLocalPopups() {
    m_candidateWindow.hide();
    m_floatingBarWindow.hide();
    m_inputBufferWindow.hide();
    m_punctuationKeyboardWindow.hide();
    m_notifyWindow.hide();
    m_toolTipWindow.hide();
    m_symbolWindow.hide();
}

void KeyKeyTextService::hideLocalPopupsRespectingMenus() {
    const bool keepBar = m_floatingBarWindow.isInPopupMenu() || m_symbolWindow.isInDropdownMenu();
    const bool keepSym = m_symbolWindow.isInDropdownMenu();
    if (!keepBar && !keepSym) {
        hideAllLocalPopups();
        return;
    }
    m_candidateWindow.hide();
    m_inputBufferWindow.hide();
    m_punctuationKeyboardWindow.hide();
    m_notifyWindow.hide();
    m_toolTipWindow.hide();
    if (!keepBar) {
        m_floatingBarWindow.hide();
    }
    if (!keepSym) {
        m_symbolWindow.hide();
    }
}

void KeyKeyTextService::restoreSymbolWindowIfWanted() {
    if (!m_symbolWindowWanted || m_hasThreadFocusLoss || !isSymbolPickerAvailable() || isSymbolWindowVisibleEffective()) {
        return;
    }
    if (shouldDelegateToUiHost(m_symbolWindow.hwnd())) {
        auto app = m_runtime->appearanceSettings();
        m_remoteSymbolCategories = m_runtime->symbolCategories();
        if (m_uiHostClient.sendShowSymbolWindow(
                m_remoteSymbolCategories, fallbackCaretRect(), m_remoteFloatingBarVisible,
                app.themeMode, app.uiLanguage, app.lastSymbolTablePage)) {
            m_remoteSymbolWindowVisible = true;
            syncFloatingBar(false, false);
        }
        return;
    }
    RECT anchor = fallbackCaretRect();
    if (m_floatingBarWindow.hwnd() && m_floatingBarWindow.isVisible()) {
        RECT barRc = {};
        if (GetWindowRect(m_floatingBarWindow.hwnd(), &barRc)) {
            anchor = barRc;
        }
    }
    if (ensureSymbolWindow()) {
        auto app = m_runtime->appearanceSettings();
        m_symbolWindow.show(m_runtime->symbolCategories(), anchor, app.themeMode, app.uiLanguage, app.lastSymbolTablePage);
        syncFloatingBar(false, false);
    }
}

void KeyKeyTextService::hideAllRemotePopups() {
    const bool anyRemote = m_useRemoteUiHost ||
                           m_forceRemoteUiHostForTest ||
                           m_remoteCandidateVisible ||
                           m_remoteFloatingBarVisible ||
                           m_remoteInputBufferVisible ||
                           m_remotePunctKeyboardVisible ||
                           m_remoteSymbolWindowVisible ||
                           m_remoteToolTipVisible;
    bool fbDeferred = false;
    bool symDeferred = false;
    if (anyRemote && m_uiHostClient.callbackHwnd() && IsWindow(m_uiHostClient.callbackHwnd())) {
        m_uiHostClient.sendHideAll(&fbDeferred, &symDeferred);
    }
    m_remoteCandidateVisible = false;
    m_remoteFloatingBarVisible = m_remoteFloatingBarVisible && fbDeferred;
    m_remoteInputBufferVisible = false;
    m_remotePunctKeyboardVisible = false;
    m_remoteSymbolWindowVisible = m_remoteSymbolWindowVisible && symDeferred;
    m_remoteToolTipVisible = false;
}

void KeyKeyTextService::dismissToolTipWindow() {
    m_toolTipWindow.hide();
    if (m_remoteToolTipVisible) {
        m_uiHostClient.sendHideNotify(true);
        m_remoteToolTipVisible = false;
    }
}

bool KeyKeyTextService::shouldDelegateToUiHost(HWND probePopupHwnd) {
    if (m_forceRemoteUiHostForTest) {
        return ensureUiHostClient() && m_uiHostClient.isHostAvailable();
    }
    const bool needRemote = m_useRemoteUiHost ||
        (probePopupHwnd && IsPopupRestrictedOrSelfCloaked(probePopupHwnd, resolveActiveOwnerHwnd())) ||
        (IsCurrentProcessAppContainer() && !CanRenderDirectWriteTextInCurrentProcess());
    if (!needRemote) {
        return false;
    }
    if (!m_uiHostClient.isHostAvailable()) {
        // Retry Medium-IL broker startup (rate-limited inside EnsureHostProcessRunning) and do NOT
        // hide local popups or latch m_useRemoteUiHost before KeyKeyUIHost is actually reachable.
        UiHostClient::EnsureHostProcessRunning(g_hInstance);
        if (!m_uiHostClient.isHostAvailable()) {
            KeyKeyTsfDiagLog(L"UIHost", L"remote broker unavailable; keeping local popup fallback");
            return false;
        }
    }
    if (!ensureUiHostClient()) {
        return false;
    }
    if (!m_useRemoteUiHost) {
        m_useRemoteUiHost = true;
        hideAllLocalPopups();
    }
    return true;
}

KeyKeyPopupMenuSnapshot KeyKeyTextService::capturePopupMenuSnapshot() const {
    KeyKeyPopupMenuSnapshot snap;
    snap.inputMethods = availableInputMethods();
    snap.primaryInputMethod = primaryInputMethod();
    snap.uiLanguage = uiLanguage();
    snap.chineseConverterToggleKey = chineseConverterToggleKey();
    snap.ignoreShiftToggle = m_runtime ? m_runtime->appearanceSettings().ignoreShiftToggle : true;
    snap.capsLockAlphanumericMode = isCapsLockAlphanumericMode();
    snap.alphanumericMode = isAlphanumericMode();
    snap.simplifiedChineseEnabled = isSimplifiedChineseEnabled();
    snap.fullWidthMode = isFullWidthMode();
    snap.symbolPickerAvailable = isSymbolPickerAvailable();
    snap.punctuationKeyboardAvailable = isPunctuationKeyboardAvailable();
    snap.floatingBarEnabled = isFloatingBarEnabled();
    snap.floatingBarMiniMode = isFloatingBarMiniMode();
    return snap;
}

HRESULT KeyKeyTextService::executePopupMenuCommand(UINT wID) {
    if (isSecureMode()) {
        return E_ACCESSDENIED;
    }
    if (wID >= kKeyKeyMenuIdInputMethodBase) {
        size_t idx = wID - kKeyKeyMenuIdInputMethodBase;
        auto ims = availableInputMethods();
        if (idx < ims.size()) {
            selectInputMethodFromLangBar(ims[idx].identifier);
        }
        return S_OK;
    }
    switch (wID) {
        case kKeyKeyMenuIdToggleAlpha:      toggleAlphanumericFromLangBar(); break;
        case kKeyKeyMenuIdToggleFullWidth:  toggleFullWidthFromLangBar(); break;
        case kKeyKeyMenuIdToggleSimplified: toggleSimplifiedFromLangBar(); break;
        case kKeyKeyMenuIdOpenSymbols:
            if (isSymbolPickerAvailable()) {
                openSymbolPopupFromLangBar();
            }
            break;
        case kKeyKeyMenuIdOpenPunctKeyboard:
            if (isPunctuationKeyboardAvailable()) {
                openPunctuationKeyboardFromLangBar();
            }
            break;
        case kKeyKeyMenuIdOpenGeneric:        launchPreferencesApp(L"/generic"); break;
        case kKeyKeyMenuIdOpenPhraseEditor:   launchPreferencesApp(L"/phrases"); break;
        case kKeyKeyMenuIdCheckUpdates:       launchPreferencesApp(L"/update"); break;
        case kKeyKeyMenuIdOpenPreferences:    launchPreferencesApp(L""); break;
        case kKeyKeyMenuIdToggleFloatingBar:  toggleFloatingBarVisibilityFromUi(); break;
        case kKeyKeyMenuIdToggleMiniMode:     toggleFloatingBarMiniModeFromUi(); break;
        default: break;
    }
    return S_OK;
}

KeyKeyPopupMenuSnapshot KeyKeyTextService::buildMenuSnapshotForUiHost() const {
    return capturePopupMenuSnapshot();
}

bool KeyKeyTextService::isCandidatePopupVisibleEffective() const {
    return m_candidateWindow.isVisible() || m_remoteCandidateVisible;
}

bool KeyKeyTextService::isFloatingBarVisibleEffective() const {
    return m_floatingBarWindow.isVisible() || m_remoteFloatingBarVisible;
}

bool KeyKeyTextService::isInputBufferVisibleEffective() const {
    return m_inputBufferWindow.isVisible() || m_remoteInputBufferVisible;
}

bool KeyKeyTextService::isPunctuationKeyboardVisibleEffective() const {
    return m_punctuationKeyboardWindow.isVisible() || m_remotePunctKeyboardVisible;
}

bool KeyKeyTextService::isSymbolWindowVisibleEffective() const {
    return m_symbolWindow.isVisible() || m_remoteSymbolWindowVisible;
}

void KeyKeyTextService::handleUiHostCallback(UiHostCallbackType type, LPARAM lp) {
    if (!m_threadMgr || !m_isProfileActive) {
        return;
    }
    struct SelfRefGuard {
        KeyKeyTextService* ptr;
        explicit SelfRefGuard(KeyKeyTextService* p) : ptr(p) { ptr->AddRef(); }
        ~SelfRefGuard() { ptr->Release(); }
    } selfGuard(this);

    if (type != UiHostCallbackType::HostHidPopups &&
        m_hasThreadFocusLoss &&
        IsCurrentThreadInputForeground()) {
        m_hasThreadFocusLoss = false;
    }

    switch (type) {
        case UiHostCallbackType::CandidateClick: {
            if (!m_session) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->selectCandidateAtPageIndex(static_cast<size_t>(lp));
            applyStepResult(ctx, res, true);
            ctx->Release();
            break;
        }
        case UiHostCallbackType::CandidatePage: {
            if (!m_session) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->changeCandidatePage(lp != 0);
            applyStepResult(ctx, res, true);
            ctx->Release();
            break;
        }
        case UiHostCallbackType::FloatingBarChiEng:
            toggleAlphanumericFromLangBar();
            break;
        case UiHostCallbackType::FloatingBarWidth:
            toggleFullWidthFromLangBar();
            break;
        case UiHostCallbackType::FloatingBarTradSimp:
            toggleSimplifiedFromLangBar();
            break;
        case UiHostCallbackType::FloatingBarSymbols:
            toggleSymbolWindow(nullptr, false);
            break;
        case UiHostCallbackType::FloatingBarPunctKeyboard:
            openPunctuationKeyboardFromLangBar();
            break;
        case UiHostCallbackType::FloatingBarToggleMini:
            toggleFloatingBarMiniModeFromUi();
            break;
        case UiHostCallbackType::FloatingBarPosChanged: {
            const int x = static_cast<int>(static_cast<int16_t>(LOWORD(lp)));
            const int y = static_cast<int>(static_cast<int16_t>(HIWORD(lp)));
            persistFloatingBarPosition(x, y);
            break;
        }
        case UiHostCallbackType::MenuCommand: {
            const UINT cmd = static_cast<UINT>(lp);
            executePopupMenuCommand(cmd);
            break;
        }
        case UiHostCallbackType::PunctSymbolSelected: {
            m_remotePunctKeyboardVisible = false;
            syncFloatingBar(false, false);
            if (!m_session) return;
            wchar_t ch = static_cast<wchar_t>(static_cast<uint16_t>(lp));
            if (ch == 0) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->commitDirectText(std::wstring(1, ch));
            applyStepResult(ctx, res, true);
            ctx->Release();
            break;
        }
        case UiHostCallbackType::SymbolItemSelected: {
            m_symbolKeyboardNavActive = false;
            if (!m_session) return;
            const size_t itemIdx = static_cast<size_t>(LOWORD(lp));
            const size_t catIdx = static_cast<size_t>(HIWORD(lp));
            if (catIdx >= m_remoteSymbolCategories.size() ||
                itemIdx >= m_remoteSymbolCategories[catIdx].items.size()) {
                return;
            }
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->commitDirectText(m_remoteSymbolCategories[catIdx].items[itemIdx]);
            applyStepResult(ctx, res, true);
            ctx->Release();
            break;
        }
        case UiHostCallbackType::SymbolCategoryChanged:
            persistLoaderPlistKey("LastSymbolTablePage", std::to_string(static_cast<size_t>(lp)));
            break;
        case UiHostCallbackType::SymbolEditSnippets:
            launchPreferencesApp(L"/snippets");
            break;
        case UiHostCallbackType::SymbolClosed:
            m_remoteSymbolWindowVisible = false;
            m_symbolWindowWanted = false;
            m_symbolKeyboardNavActive = false;
            syncFloatingBar(false, false);
            break;
        case UiHostCallbackType::PunctClosed:
            m_remotePunctKeyboardVisible = false;
            syncFloatingBar(false, false);
            break;
        case UiHostCallbackType::HostHidPopups:
            m_remoteCandidateVisible = false;
            m_remoteInputBufferVisible = false;
            m_remoteFloatingBarVisible = false;
            m_remoteSymbolWindowVisible = false;
            m_remotePunctKeyboardVisible = false;
            m_remoteToolTipVisible = false;
            m_symbolKeyboardNavActive = false;
            break;
        default:
            break;
    }
}

RECT KeyKeyTextService::fallbackCaretRect() const {
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) &&
        gti.hwndCaret != nullptr &&
        (gti.rcCaret.right > gti.rcCaret.left || gti.rcCaret.bottom > gti.rcCaret.top)) {
        POINT tl = {gti.rcCaret.left, gti.rcCaret.top};
        POINT br = {gti.rcCaret.right, gti.rcCaret.bottom};
        ClientToScreen(gti.hwndCaret, &tl);
        ClientToScreen(gti.hwndCaret, &br);
        return RECT{
            tl.x,
            tl.y,
            (std::max)(br.x, tl.x + 2),
            (std::max)(br.y, tl.y + 16)
        };
    }
    if (m_hasValidCaretRect) {
        return m_lastCaretRect;
    }
    HWND hostHwnd = GetFocus();
    if (!hostHwnd) {
        hostHwnd = resolveActiveOwnerHwnd();
    }
    if (!hostHwnd) {
        hostHwnd = GetForegroundWindow();
    }
    if (hostHwnd) {
        RECT clientRc = {};
        if (GetClientRect(hostHwnd, &clientRc) &&
            (clientRc.right > clientRc.left) &&
            (clientRc.bottom > clientRc.top)) {
            POINT pt = {
                (std::min)(48L, (std::max)(8L, (clientRc.right - clientRc.left) / 4)),
                (std::min)(80L, (std::max)(16L, (clientRc.bottom - clientRc.top) / 3))
            };
            ClientToScreen(hostHwnd, &pt);
            return RECT{pt.x, pt.y, pt.x + 2, pt.y + 24};
        }
    }
    return m_lastCaretRect;
}

// ---------------------------------------------------------------------------
// ITfThreadMgrEventSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnInitDocumentMgr(ITfDocumentMgr* /*pdim*/) { return S_OK; }
STDMETHODIMP KeyKeyTextService::OnUninitDocumentMgr(ITfDocumentMgr* /*pdim*/) { return S_OK; }
STDMETHODIMP KeyKeyTextService::OnPushContext(ITfContext* /*pic*/) { return S_OK; }
STDMETHODIMP KeyKeyTextService::OnPopContext(ITfContext* pic) {
    if (pic && pic == m_layoutSinkContext) {
        unadviseTextLayoutSink();
    }
    if (pic && (pic == m_compositionContext || pic == m_activeContext)) {
        m_hasValidCaretRect = false;
    }
    if (pic && pic == m_compositionContext) {
        if (m_composition != nullptr ||
            (m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
            cleanupCompositionForContextSwitch(pic);
        } else {
            resetInlineCompositionCache();
            setCompositionContext(nullptr);
        }
    } else if (pic && pic == m_pendingCommitContext) {
        ++m_editGeneration;
        m_pendingCommitText.clear();
        m_pendingCommitContext = nullptr;
    }
    if (pic && pic == m_adoptTrailingPreeditContext) {
        clearAdoptTrailingPreedit();
    }
    if (pic && (pic == m_cachedInputScopeContext || pic == m_pendingInputScopeProbeContext || pic == m_activeContext)) {
        invalidateInputScopeCache();
    }
    if (pic && pic == m_activeContext) {
        m_hasValidCaretRect = false;
        m_activeContext->Release();
        m_activeContext = getFocusedContext();
        if (m_activeContext == pic) {
            m_activeContext->Release();
            m_activeContext = nullptr;
        }
        if (m_activeContext) {
            adviseTextLayoutSink(m_activeContext);
        }
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* /*pdimPrevFocus*/) {
    if (m_session) {
        m_session->cancelPendingShiftTap();
        m_session->resetPassThroughContext();
    }
    ITfContext* nextContext = nullptr;
    if (pdimFocus) {
        pdimFocus->GetTop(&nextContext);
    }

    if (nextContext != m_activeContext ||
        (m_compositionContext != nullptr && m_compositionContext != nextContext)) {
        m_hasValidCaretRect = false;
        dismissToolTipWindow();
        const bool promoteFirstKey =
            (nextContext != nullptr) &&
            canPromoteFirstKeyComposition(nextContext, false) &&
            !isContextDisabledOrPassword(nextContext) &&
            isValidCrossContextPromotionTarget(nextContext);
        std::wstring promotePreedit;
        if (promoteFirstKey) {
            promotePreedit = m_firstKeyPromotionText;
            disarmFirstKeyPromotion(true);
            detachCompositionWithoutClearingSession(m_compositionContext ? m_compositionContext : m_activeContext);
        } else {
            disarmFirstKeyPromotion(true);
            if (m_composition != nullptr ||
                (m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
                cleanupCompositionForContextSwitch(m_compositionContext ? m_compositionContext : m_activeContext);
            } else if (m_pendingCommitContext && m_pendingCommitContext != nextContext) {
                ++m_editGeneration;
                m_pendingCommitText.clear();
                m_pendingCommitContext = nullptr;
            }
        }

        unadviseTextLayoutSink();
        invalidateInputScopeCache();
        if (m_activeContext) {
            m_activeContext->Release();
            m_activeContext = nullptr;
        }
        m_activeContext = nextContext;
        if (m_activeContext) {
            m_hasExplicitFocusLoss = false;
            adviseTextLayoutSink(m_activeContext);
            primeCaretRectFromContext(m_activeContext);
            primeInputScopeForContext(m_activeContext);
        }
        if (promoteFirstKey && m_activeContext && m_session && m_session->isComposing()) {
            setAdoptTrailingPreedit(m_activeContext, std::move(promotePreedit), true);
            applyStepResult(m_activeContext, m_session->snapshotState(), true);
        }
    } else if (nextContext) {
        nextContext->Release();
        m_hasExplicitFocusLoss = false;
        // In single-context browsers (Chromium/Electron), moving focus from <input type="password">
        // to a normal <textarea> reuses the same ITfContext*; invalidate cached IS_PASSWORD so the
        // new input control is probed fresh immediately on focus arrival.
        if (m_cachedInputScopeContext == m_activeContext && m_cachedInputScopeIsPassword) {
            invalidateInputScopeCache();
        }
        primeCaretRectFromContext(m_activeContext);
        primeInputScopeForContext(m_activeContext);
    }

    if (!pdimFocus) {
        m_hasExplicitFocusLoss = true;
        ++m_editGeneration;
        invalidateInputScopeCache();
        resetInlineCompositionCache();
        disarmFirstKeyPromotion(true);
        m_pendingCommitText.clear();
        m_pendingCommitContext = nullptr;
        m_usingFloatingInputBuffer = false;
        m_lastInputBufferData = {};
        m_candidateWindow.hide();
        m_inputBufferWindow.hide();
        m_punctuationKeyboardWindow.hide();
        m_toolTipWindow.hide();
        if (!m_symbolWindow.isInDropdownMenu()) {
            m_symbolWindow.hide();
        }
        m_symbolKeyboardNavActive = false;
        const bool sameProcessStillForeground = IsCurrentProcessInputForeground();
        if (!sameProcessStillForeground) {
            if (!m_floatingBarWindow.isInPopupMenu() && !m_symbolWindow.isInDropdownMenu()) {
                m_floatingBarWindow.hide();
            }
            hideAllRemotePopups();
        } else if (m_useRemoteUiHost || m_forceRemoteUiHostForTest) {
            if (m_remoteCandidateVisible) { m_uiHostClient.sendHideCandidate(); m_remoteCandidateVisible = false; }
            if (m_remoteInputBufferVisible) { m_uiHostClient.sendHideInputBuffer(); m_remoteInputBufferVisible = false; }
            if (m_remotePunctKeyboardVisible) { m_uiHostClient.sendHidePunctKeyboard(); m_remotePunctKeyboardVisible = false; }
            m_uiHostClient.sendHideNotify(true);
            m_remoteToolTipVisible = false;
            if (m_remoteSymbolWindowVisible) {
                bool symDeferred = false;
                m_uiHostClient.sendHideSymbolWindow(&symDeferred);
                m_remoteSymbolWindowVisible = m_remoteSymbolWindowVisible && symDeferred;
            }
        }
        endUIElementIfNeeded();
    } else {
        if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
            m_runtime->checkAndReloadConfigIfNeeded(false);
            syncDynamicPreservedKeys();
        }
        if (m_isProfileActive) {
            syncFloatingBar(true, true);
            restoreSymbolWindowIfWanted();
        }
    }
    if (m_langBarButton) {
        m_langBarButton->notifyUpdate();
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfThreadFocusSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnSetThreadFocus() {
    m_hasThreadFocusLoss = false;
    if (!m_threadMgr || !m_isProfileActive || m_hasExplicitFocusLoss) {
        return S_OK;
    }
    const bool hasActiveInput = (m_session && (m_session->isComposing() || m_session->isCandidateVisible()));
    if (m_runtime && !hasActiveInput) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
        syncDynamicPreservedKeys();
    }
    syncFloatingBar(true, true);
    restoreSymbolWindowIfWanted();
    if (m_activeContext) {
        primeInputScopeForContext(m_activeContext);
    }
    if (hasActiveInput) {
        ITfContext* focusedCtx = getFocusedContext();
        if (focusedCtx) {
            const bool matchesTracked =
                (!m_compositionContext || m_compositionContext == focusedCtx) &&
                (!m_activeContext || m_activeContext == focusedCtx);
            if (matchesTracked) {
                primeCaretRectFromContext(focusedCtx);
                const RECT caretRect = m_hasValidCaretRect ? m_lastCaretRect : fallbackCaretRect();
                KeyKeyStepResult snap = m_session->snapshotState();
                if (m_usingFloatingInputBuffer && !snap.composingText.empty()) {
                    updateInputBufferPresentation(snap, caretRect);
                }
                if (snap.candidateVisible && !snap.candidates.empty()) {
                    updateCandidatePresentation(snap, caretRect);
                }
            }
            focusedCtx->Release();
        }
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKillThreadFocus() {
    m_hasThreadFocusLoss = true;
    disarmFirstKeyPromotion(true);
    hideLocalPopupsRespectingMenus();
    hideAllRemotePopups();
    m_symbolKeyboardNavActive = false;
    endUIElementIfNeeded();
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfActiveLanguageProfileNotifySink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnActivated(REFCLSID clsid, REFGUID guidProfile, BOOL fActivated) {
    const bool isOurProfile =
        (IsEqualCLSID(clsid, CLSID_KeyKeyTextService) != FALSE) &&
        (IsEqualGUID(guidProfile, GUID_KeyKeyProfile) != FALSE);
    // Per Microsoft's ITfActiveLanguageProfileNotifySink / SampleIME contract, this sink has no
    // category filter and also delivers language-change notifications (CLSID_NULL / GUID_NULL / TRUE)
    // plus co-active non-keyboard TIP activations (Voice Typing Win+H, Handwriting/Pen) that do NOT
    // deactivate KeyKey. Act strictly on KeyKey's own profile transitions.
    if (!isOurProfile) {
        return S_OK;
    }

    if (!fActivated) {
        m_isProfileActive = false;
        cleanupForDisabledContext(m_compositionContext ? m_compositionContext : m_activeContext);
        hideAllLocalPopups();
        hideAllRemotePopups();
        m_symbolKeyboardNavActive = false;
        endUIElementIfNeeded();
        const bool activeEvict = KeyKeyEngineRuntime::IsEvictionSignaled(nullptr);
        const bool moduleEvicted = activeEvict || KeyKeyEngineRuntime::IsEvictionSignaled(g_hInstance);
        if (activeEvict ||
            (moduleEvicted &&
             (!m_runtime || !KeyKeyEngineRuntime::IsDataDirectoryHealthy(m_runtime->dataDirectory())))) {
            m_candidateWindow.destroy();
            m_floatingBarWindow.destroy();
            m_inputBufferWindow.destroy();
            m_punctuationKeyboardWindow.destroy();
            m_notifyWindow.destroy();
            m_toolTipWindow.destroy();
            m_symbolWindow.destroy();
            KeyKeyEngineRuntime::EvictSharedInstance();
            EvictSharedDirect2DFactories();
            if (m_session) {
                m_savedEvictAlphaMode = m_session->isAlphanumericMode();
                m_savedEvictFullWidthMode = m_session->isFullWidthMode();
                m_hasSavedEvictModes = true;
                m_session->deactivate();
                m_session.reset();
            }
            m_runtime.reset();
        }
        return S_OK;
    }

    m_isProfileActive = true;
    refreshSelfActiveKeyboardProfileFlag();
    if (!m_runtime || !m_session ||
        !KeyKeyEngineRuntime::IsDataDirectoryHealthy(m_runtime->dataDirectory())) {
        const bool hadLiveSession = (m_session != nullptr);
        const bool restoreModes = hadLiveSession || m_hasSavedEvictModes;
        const bool prevAlpha = hadLiveSession
            ? m_session->isAlphanumericMode()
            : (m_hasSavedEvictModes ? m_savedEvictAlphaMode : false);
        const bool prevFull = hadLiveSession
            ? m_session->isFullWidthMode()
            : (m_hasSavedEvictModes ? m_savedEvictFullWidthMode : false);
        auto reboundRt = KeyKeyEngineRuntime::SharedInstance(g_hInstance);
        if (reboundRt && reboundRt->isInitialized()) {
            auto reboundSess = reboundRt->createSession();
            if (reboundSess) {
                if (m_session) {
                    m_session->deactivate();
                    m_session.reset();
                }
                m_runtime = std::move(reboundRt);
                m_session = std::move(reboundSess);
                m_session->activate();
                if (restoreModes) {
                    m_session->setAlphanumericMode(prevAlpha);
                    m_session->setFullWidthMode(prevFull);
                }
                m_hasSavedEvictModes = false;
                m_savedEvictAlphaMode = false;
                m_savedEvictFullWidthMode = false;
            }
        }
    }
    if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
        syncDynamicPreservedKeys();
    }
    // Restore KeyKey's own OPENCLOSE / INPUTMODE_CONVERSION compartment state so a foreign
    // English layout's OPENCLOSE=0 never strands KeyKey in alphanumeric passthrough.
    syncCompartmentsFromSession();
    bool hasFocusedDoc = false;
    if (m_threadMgr) {
        ITfDocumentMgr* focusedDoc = nullptr;
        if (SUCCEEDED(m_threadMgr->GetFocus(&focusedDoc)) && focusedDoc) {
            hasFocusedDoc = true;
            focusedDoc->Release();
        }
    }
    if (hasFocusedDoc || !m_hasExplicitFocusLoss) {
        syncFloatingBar(true, true);
        restoreSymbolWindowIfWanted();
    }
    if (m_langBarButton) {
        m_langBarButton->notifyUpdate();
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfKeyEventSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnSetFocus(BOOL fForeground) {
    if (m_session) {
        m_session->cancelPendingShiftTap();
    }
    if (!fForeground) {
        disarmFirstKeyPromotion(true);
        hideLocalPopupsRespectingMenus();
        hideAllRemotePopups();
        m_symbolKeyboardNavActive = false;
        endUIElementIfNeeded();
    } else {
        // Receiving foreground key-event focus proves the thread has regained interactive
        // focus even if msctf.dll omitted ITfThreadFocusSink::OnSetThreadFocus.
        m_hasThreadFocusLoss = false;
        m_hasExplicitFocusLoss = false;
        if (m_isProfileActive) {
            syncFloatingBar(true, false);
            restoreSymbolWindowIfWanted();
        }
    }
    return S_OK;
}

void KeyKeyTextService::cleanupForDisabledContext(ITfContext* context) {
    disarmFirstKeyPromotion(true);
    if (m_session) {
        m_session->cancelPendingShiftTap();
    }
    const bool hasPendingOrActive =
        m_composition != nullptr ||
        m_usingFloatingInputBuffer ||
        !m_pendingCommitText.empty() ||
        (m_session && (m_session->isComposing() || m_session->isCandidateVisible())) ||
        isCandidatePopupVisibleEffective() ||
        isInputBufferVisibleEffective() ||
        isPunctuationKeyboardVisibleEffective() ||
        isSymbolWindowVisibleEffective();
    if (hasPendingOrActive) {
        cleanupCompositionForContextSwitch(m_compositionContext ? m_compositionContext : context);
    }
}

bool KeyKeyTextService::isContextDisabledOrPassword(ITfContext* context, bool isKeyUp) {
    if (IsKeyboardDisabledCompartment(m_threadMgr)) {
        KeyKeyTsfDiagLog(L"InputScope", L"blocked: threadMgr GUID_COMPARTMENT_KEYBOARD_DISABLED=1");
        return true;
    }
    if (!context) {
        return false;
    }
    if (IsKeyboardDisabledCompartment(context)) {
        KeyKeyTsfDiagLog(L"InputScope", L"blocked: context GUID_COMPARTMENT_KEYBOARD_DISABLED=1");
        return true;
    }

    TF_STATUS status = {};
    if (SUCCEEDED(context->GetStatus(&status)) && (status.dwDynamicFlags & TF_SD_READONLY) != 0) {
        KeyKeyTsfDiagLog(L"InputScope", L"blocked: TF_SD_READONLY");
        return true;
    }

    // In single-context hosts like Chromium (TSFTextStore), <textarea> and <input type="password">
    // share the same ITfContext* and flip GUID_PROP_INPUTSCOPE dynamically. Moving focus into a
    // password input only triggers OnCompositionTerminated for an active inline TSF composition
    // (`m_composition != nullptr`). When `m_usingFloatingInputBuffer` is active (`m_composition == nullptr`),
    // Chromium has no inline composition to cancel, so we probe GUID_PROP_INPUTSCOPE fresh on keydown
    // rather than short-circuiting, while never letting transient sync-lock refusal destroy it.
    const bool ownsActiveInlineComposition =
        (m_composition != nullptr) &&
        (m_compositionContext == context);
    if (ownsActiveInlineComposition &&
        !(m_cachedInputScopeContext == context && m_cachedInputScopeIsPassword)) {
        return false;
    }

    // Per Microsoft's TSF ITfInputScope specification, GUID_PROP_INPUTSCOPE is strictly an
    // application property exposed via GetAppProperty(). Never fall back to GetProperty(), which
    // synthesizes an empty ITfProperty on real msctf.dll for 100% of non-InputScope apps and
    // forces them into the synchronous-read lock gate.
    ITfReadOnlyProperty* scopeProp = nullptr;
    if (FAILED(context->GetAppProperty(kGUID_PROP_INPUTSCOPE, &scopeProp)) || !scopeProp) {
        return false;
    }

    bool isPassword = false;
    bool ranSyncRead = false;
    bool evaluated = false;
    auto* readSess = new (std::nothrow) KeyKeyEditSession([context, scopeProp, &isPassword, &ranSyncRead, &evaluated](TfEditCookie ec) -> HRESULT {
        ranSyncRead = true;
        evaluated = ProbeInputScopePropertyWithCookie(ec, context, scopeProp, isPassword);
        return S_OK;
    });
    HRESULT hrReq = E_OUTOFMEMORY;
    HRESULT hrSession = E_FAIL;
    if (readSess) {
        hrReq = context->RequestEditSession(m_clientId, readSess, TF_ES_SYNC | TF_ES_READ, &hrSession);
        readSess->Release();
    }

    if (SUCCEEDED(hrReq) && SUCCEEDED(hrSession) && ranSyncRead) {
        if (evaluated) {
            setCachedInputScopeContext(context, isPassword);
            if (m_pendingInputScopeProbeContext == context) {
                setPendingInputScopeProbeContext(nullptr);
            }
            scopeProp->Release();
            if (isPassword) {
                KeyKeyTsfDiagLog(L"InputScope", L"blocked: sync IS_PASSWORD");
            }
            return isPassword;
        }
        // Synchronous read ran cleanly, but the context had no active selection range yet.
        // Do not misclassify an empty selection as a denied sync lock or spam async probes.
        scopeProp->Release();
        return (m_cachedInputScopeContext == context) ? m_cachedInputScopeIsPassword : false;
    }

    // Synchronous read was denied or deferred: queue at most one in-flight async read per
    // context to refresh the cache.
    bool asyncReqPermanentlyBlocked = false;
    if (m_threadMgr && m_pendingInputScopeProbeContext != context) {
        const uint64_t probeGen = m_inputScopeGeneration;
        setPendingInputScopeProbeContext(context);
        context->AddRef();
        scopeProp->AddRef();
        AddRef();
        std::shared_ptr<ITfContext> ctxHolder(context, [](ITfContext* p) { if (p) p->Release(); });
        std::shared_ptr<ITfReadOnlyProperty> propHolder(scopeProp, [](ITfReadOnlyProperty* p) { if (p) p->Release(); });
        std::shared_ptr<KeyKeyTextService> selfHolder(this, [](KeyKeyTextService* p) { if (p) p->Release(); });
        // RAII guard ensures that if msctf.dll drops a queued TF_ES_ASYNCDONTCARE session
        // without calling DoEditSession, m_pendingInputScopeProbeContext is still released
        // cleanly so subsequent focus/keystrokes can re-probe.
        struct PendingInputScopeProbeGuard {
            std::shared_ptr<KeyKeyTextService> self;
            std::shared_ptr<ITfContext> ctx;
            uint64_t gen;
            PendingInputScopeProbeGuard(std::shared_ptr<KeyKeyTextService> s,
                                        std::shared_ptr<ITfContext> c,
                                        uint64_t g)
                : self(std::move(s)), ctx(std::move(c)), gen(g) {}
            PendingInputScopeProbeGuard(const PendingInputScopeProbeGuard&) = delete;
            PendingInputScopeProbeGuard& operator=(const PendingInputScopeProbeGuard&) = delete;
            ~PendingInputScopeProbeGuard() {
                if (self && ctx &&
                    self->m_inputScopeGeneration == gen &&
                    self->m_pendingInputScopeProbeContext == ctx.get()) {
                    self->setPendingInputScopeProbeContext(nullptr);
                }
            }
        };
        auto pendingGuard = std::make_shared<PendingInputScopeProbeGuard>(selfHolder, ctxHolder, probeGen);
        auto* asyncSess = new (std::nothrow) KeyKeyEditSession([selfHolder, ctxHolder, propHolder, pendingGuard, probeGen](TfEditCookie ec) -> HRESULT {
            if (selfHolder->m_inputScopeGeneration == probeGen &&
                selfHolder->m_pendingInputScopeProbeContext == ctxHolder.get()) {
                selfHolder->setPendingInputScopeProbeContext(nullptr);
            }
            // Gate read-only InputScope cache refresh on m_inputScopeGeneration (incremented on
            // OnSetFocus(nullptr)/OnPopContext/context switches) rather than transient focus-loss
            // flags, because caching IS_DEFAULT/IS_PASSWORD shows no UI.
            if (!selfHolder->m_threadMgr ||
                selfHolder->m_inputScopeGeneration != probeGen ||
                (selfHolder->m_activeContext && selfHolder->m_activeContext != ctxHolder.get())) {
                return S_OK;
            }
            bool asyncPwd = false;
            if (ProbeInputScopePropertyWithCookie(ec, ctxHolder.get(), propHolder.get(), asyncPwd)) {
                selfHolder->setCachedInputScopeContext(ctxHolder.get(), asyncPwd);
                if (asyncPwd) {
                    KeyKeyTsfDiagLog(L"InputScope", L"async IS_PASSWORD detected; cleaning active composition");
                    selfHolder->cleanupForDisabledContext(ctxHolder.get());
                }
            } else if (selfHolder->m_cachedInputScopeContext != ctxHolder.get()) {
                // Async read ran cleanly with a valid edit cookie, but the context had no active
                // selection range yet (matching sync-path empty-selection handling above). Cache
                // non-password without clobbering any previously verified IS_PASSWORD verdict.
                selfHolder->setCachedInputScopeContext(ctxHolder.get(), false);
            }
            return S_OK;
        });
        if (asyncSess) {
            HRESULT hrAsync = S_OK;
            HRESULT hrReqAsync = context->RequestEditSession(m_clientId, asyncSess, TF_ES_ASYNCDONTCARE | TF_ES_READ, &hrAsync);
            asyncSess->Release();
            if (FAILED(hrReqAsync) || FAILED(hrAsync)) {
                if (m_inputScopeGeneration == probeGen && m_pendingInputScopeProbeContext == context) {
                    setPendingInputScopeProbeContext(nullptr);
                }
                const HRESULT hrFail = FAILED(hrReqAsync) ? hrReqAsync : hrAsync;
                if (hrFail == TF_E_DISCONNECTED || hrFail == TF_E_READONLY) {
                    asyncReqPermanentlyBlocked = true;
                }
                KeyKeyTsfDiagLog(L"InputScope", L"async RequestEditSession failed hr=0x%08X", static_cast<unsigned>(hrFail));
            }
        } else {
            if (m_inputScopeGeneration == probeGen && m_pendingInputScopeProbeContext == context) {
                setPendingInputScopeProbeContext(nullptr);
            }
        }
    }
    scopeProp->Release();
    if (asyncReqPermanentlyBlocked) {
        return true;
    }
    if (m_cachedInputScopeContext == context) {
        return m_cachedInputScopeIsPassword;
    }
    // Never drop Chinese keystrokes to raw English on a transient TF_E_SYNCHRONOUS denial
    // for an unconfirmed context: native password/readonly controls are caught synchronously
    // above, confirmed IS_PASSWORD remains fail-closed above, and the queued asyncSess remains
    // armed to cache IS_PASSWORD and call cleanupForDisabledContext immediately if detected.
    KeyKeyTsfDiagLog(L"InputScope", L"sync read denied hrReq=0x%08X hrSess=0x%08X; failing open while async probe stays armed",
                     static_cast<unsigned>(hrReq), static_cast<unsigned>(hrSession));
    return false;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session || !m_isProfileActive) {
        return S_OK;
    }
    // Live keydown delivery proves the thread has foreground keyboard focus even if
    // msctf.dll skipped ITfThreadFocusSink::OnSetThreadFocus on window reactivation.
    m_hasThreadFocusLoss = false;
    m_hasExplicitFocusLoss = false;
    if (pic) {
        ensureActiveContext(pic);
    }
    ITfContext* effCtx = pic ? pic : m_activeContext;
    if (isContextDisabledOrPassword(effCtx)) {
        cleanupForDisabledContext(effCtx);
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    const bool ctrlDown = (keyState[VK_CONTROL] & 0x80) != 0;
    const bool altDown = (keyState[VK_MENU] & 0x80) != 0;
    const bool winDown = ((keyState[VK_LWIN] & 0x80) != 0) || ((keyState[VK_RWIN] & 0x80) != 0);
    if (isPunctuationKeyboardVisibleEffective() && !ctrlDown && !altDown && !winDown) {
        if (wParam == VK_ESCAPE) {
            m_session->cancelPendingShiftTap();
            *pfEaten = TRUE;
            return S_OK;
        }
        std::wstring mapped;
        if (PunctuationKeyboardWindow::lookupSymbolForVirtualKey(static_cast<UINT>(wParam), mapped)) {
            m_session->cancelPendingShiftTap();
            *pfEaten = TRUE;
            return S_OK;
        }
    }
    if (isSymbolWindowVisibleEffective() && m_symbolKeyboardNavActive &&
        !m_session->isComposing() && !m_session->isCandidateVisible()) {
        if (SymbolWindow::isNavigationKey(static_cast<UINT>(wParam), ctrlDown, altDown, winDown)) {
            m_session->cancelPendingShiftTap();
            *pfEaten = TRUE;
            return S_OK;
        }
        if (wParam != VK_SHIFT && wParam != VK_LSHIFT && wParam != VK_RSHIFT &&
            wParam != VK_CONTROL && wParam != VK_LCONTROL && wParam != VK_RCONTROL &&
            wParam != VK_MENU && wParam != VK_LMENU && wParam != VK_RMENU) {
            m_symbolKeyboardNavActive = false;
        }
    }
    if (wParam == VK_OEM_COMMA && ctrlDown && altDown && !winDown && !isPunctuationKeyboardAvailable()) {
        m_session->cancelPendingShiftTap();
        dismissToolTipWindow();
        *pfEaten = FALSE;
        return S_OK;
    }
    if (wParam == VK_OEM_PERIOD && ctrlDown && altDown && !winDown && !isSymbolPickerAvailable()) {
        m_session->cancelPendingShiftTap();
        dismissToolTipWindow();
        *pfEaten = FALSE;
        return S_OK;
    }
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, false, true);
    if (wParam == VK_CAPITAL &&
        !res.handled &&
        m_runtime &&
        m_runtime->appearanceSettings().capsLockAlphanumeric) {
        // Returning *pfEaten = FALSE lets Windows toggle the hardware Caps Lock LED, so TSF hosts
        // skip OnKeyDown; commit/clear active composition residue AND sync compartments/tray/bar here.
        dismissToolTipWindow();
        KeyKeyStepResult capRes = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, false, false);
        if (capRes.stateChanged || !capRes.committedText.empty()) {
            applyStepResult(effCtx, capRes);
        } else {
            syncCompartmentsFromSession();
        }
    } else if (!res.handled && res.stateChanged) {
        // Dismiss transient AssociatedPhrase popup on pass-through keys (*pfEaten = FALSE),
        // since TSF hosts skip OnKeyDown when OnTestKeyDown returns FALSE.
        if (!IsPureModifierVirtualKey(static_cast<UINT>(wParam))) {
            dismissToolTipWindow();
            m_session->notePassThroughKey(static_cast<UINT>(wParam), keyState);
        }
        applyStepResult(effCtx, res);
    } else if (!res.handled && !IsPureModifierVirtualKey(static_cast<UINT>(wParam))) {
        // Pass-through keystroke (*pfEaten = FALSE, so TSF skips OnKeyDown): dismiss any active
        // reverse-lookup tooltip and observe pass-through digits for contextual half-width punctuation.
        dismissToolTipWindow();
        m_session->notePassThroughKey(static_cast<UINT>(wParam), keyState);
    }
    syncDynamicPreservedKeys();
    *pfEaten = res.handled ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session || !m_isProfileActive) {
        return S_OK;
    }
    ITfContext* effCtx = pic ? pic : m_activeContext;
    if (isContextDisabledOrPassword(effCtx, true)) {
        cleanupForDisabledContext(effCtx);
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    if (wParam == VK_CAPITAL && m_runtime && m_runtime->appearanceSettings().capsLockAlphanumeric) {
        syncCompartmentsFromSession();
    }
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, true, true);
    *pfEaten = res.handled ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session || !m_isProfileActive) {
        return S_OK;
    }
    m_hasThreadFocusLoss = false;
    m_hasExplicitFocusLoss = false;
    if (pic) {
        ensureActiveContext(pic);
    }
    ITfContext* effCtx = pic ? pic : m_activeContext;
    if (isContextDisabledOrPassword(effCtx)) {
        cleanupForDisabledContext(effCtx);
        return S_OK;
    }
    if (!isFloatingBarVisibleEffective() && isFloatingBarEnabled()) {
        syncFloatingBar(true, false);
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    const bool shiftDown = (keyState[VK_SHIFT] & 0x80) != 0;
    const bool ctrlDown = (keyState[VK_CONTROL] & 0x80) != 0;
    const bool altDown = (keyState[VK_MENU] & 0x80) != 0;
    const bool winDown = ((keyState[VK_LWIN] & 0x80) != 0) || ((keyState[VK_RWIN] & 0x80) != 0);
    if (isPunctuationKeyboardVisibleEffective() && !ctrlDown && !altDown && !winDown) {
        if (wParam == VK_ESCAPE) {
            m_session->cancelPendingShiftTap();
            dismissToolTipWindow();
            m_punctuationKeyboardWindow.hide();
            if (m_remotePunctKeyboardVisible) {
                m_uiHostClient.sendHidePunctKeyboard();
                m_remotePunctKeyboardVisible = false;
            }
            syncFloatingBar(false, false);
            *pfEaten = TRUE;
            return S_OK;
        }
        std::wstring mapped;
        if (PunctuationKeyboardWindow::lookupSymbolForVirtualKey(static_cast<UINT>(wParam), mapped)) {
            m_session->cancelPendingShiftTap();
            dismissToolTipWindow();
            m_punctuationKeyboardWindow.hide();
            if (m_remotePunctKeyboardVisible) {
                m_uiHostClient.sendHidePunctKeyboard();
                m_remotePunctKeyboardVisible = false;
            }
            syncFloatingBar(false, false);
            *pfEaten = TRUE;
            if (effCtx) {
                KeyKeyStepResult symRes = m_session->commitDirectText(mapped);
                applyStepResult(effCtx, symRes, true);
            }
            return S_OK;
        }
    }
    if (isSymbolWindowVisibleEffective() && m_symbolKeyboardNavActive &&
        !m_session->isComposing() && !m_session->isCandidateVisible()) {
        if (SymbolWindow::isNavigationKey(static_cast<UINT>(wParam), ctrlDown, altDown, winDown)) {
            m_session->cancelPendingShiftTap();
            dismissToolTipWindow();
            if (m_remoteSymbolWindowVisible) {
                m_uiHostClient.sendSymbolNavKey(static_cast<UINT>(wParam), shiftDown, altDown);
                if (wParam == VK_ESCAPE) {
                    m_remoteSymbolWindowVisible = false;
                    m_symbolWindowWanted = false;
                    m_symbolKeyboardNavActive = false;
                    syncFloatingBar(false, false);
                }
                *pfEaten = TRUE;
                return S_OK;
            }
            std::wstring chosenSym;
            m_symbolWindow.handleNavigationKey(static_cast<UINT>(wParam), shiftDown, chosenSym, altDown);
            if (!m_symbolWindow.isVisible()) {
                m_symbolWindowWanted = false;
                m_symbolKeyboardNavActive = false;
                syncFloatingBar(false, false);
            }
            *pfEaten = TRUE;
            if (!chosenSym.empty() && effCtx) {
                KeyKeyStepResult symRes = m_session->commitDirectText(chosenSym);
                applyStepResult(effCtx, symRes, true);
            }
            return S_OK;
        }
        if (wParam != VK_SHIFT && wParam != VK_LSHIFT && wParam != VK_RSHIFT &&
            wParam != VK_CONTROL && wParam != VK_LCONTROL && wParam != VK_RCONTROL &&
            wParam != VK_MENU && wParam != VK_LMENU && wParam != VK_RMENU) {
            m_symbolKeyboardNavActive = false;
        }
    }
    if (wParam == VK_OEM_COMMA && ctrlDown && altDown && !winDown && !isPunctuationKeyboardAvailable()) {
        m_session->cancelPendingShiftTap();
        dismissToolTipWindow();
        *pfEaten = FALSE;
        return S_OK;
    }
    if (wParam == VK_OEM_PERIOD && ctrlDown && altDown && !winDown && !isSymbolPickerAvailable()) {
        m_session->cancelPendingShiftTap();
        dismissToolTipWindow();
        *pfEaten = FALSE;
        return S_OK;
    }
    const bool wasComposingBeforeKey = m_session->isComposing() || m_session->isCandidateVisible();
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, false, false);
    if (!wasComposingBeforeKey &&
        res.handled &&
        res.committedText.empty() &&
        !res.composingText.empty() &&
        m_session->isComposing()) {
        m_firstKeyPromotionArmed = true;
        m_firstKeyPromotionTick = GetTickCount64();
        m_firstKeyPromotionOriginContext = effCtx;
        m_firstKeyPromotionOriginRootHwnd = QueryContextRootHwnd(effCtx);
        TF_STATUS originStatus = {};
        m_firstKeyPromotionOriginTransitory =
            (effCtx != nullptr) &&
            SUCCEEDED(effCtx->GetStatus(&originStatus)) &&
            ((originStatus.dwStaticFlags & TF_SS_TRANSITORY) != 0);
        m_firstKeyPromotionOriginTerminated = false;
        m_firstKeyPromotionText = res.composingText;
        if (m_adoptTrailingPreeditContext != effCtx) {
            clearAdoptTrailingPreedit();
        }
    } else if (res.handled || res.stateChanged || !res.committedText.empty()) {
        // Disarm promotion window after keystroke 1 while preserving any pending same-context
        // trailing-preedit adoption for applyStepResult below to consume.
        disarmFirstKeyPromotion(effCtx == nullptr);
    } else if (!m_session->isComposing()) {
        disarmFirstKeyPromotion(true);
    }
    syncDynamicPreservedKeys();
    *pfEaten = res.handled ? TRUE : FALSE;
    if (!IsPureModifierVirtualKey(static_cast<UINT>(wParam))) {
        dismissToolTipWindow();
    }
    if (res.handled || res.stateChanged || !res.committedText.empty() ||
        res.openSymbolWindow || res.openPunctuationKeyboard) {
        applyStepResult(effCtx, res);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session || !m_isProfileActive) {
        return S_OK;
    }
    if (pic) {
        ensureActiveContext(pic);
    }
    ITfContext* effCtx = pic ? pic : m_activeContext;
    if (isContextDisabledOrPassword(effCtx, true)) {
        cleanupForDisabledContext(effCtx);
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, true, false);
    *pfEaten = res.handled ? TRUE : FALSE;
    if (res.handled || res.stateChanged || !res.committedText.empty()) {
        disarmFirstKeyPromotion(effCtx == nullptr);
        syncDynamicPreservedKeys();
        dismissToolTipWindow();
        applyStepResult(effCtx, res);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session || !m_isProfileActive) {
        return S_OK;
    }
    m_hasThreadFocusLoss = false;
    m_hasExplicitFocusLoss = false;
    if (pic) {
        ensureActiveContext(pic);
    }
    ITfContext* effCtx = pic ? pic : m_activeContext;
    if (isContextDisabledOrPassword(effCtx)) {
        cleanupForDisabledContext(effCtx);
        return S_OK;
    }
    if (!isFloatingBarVisibleEffective() && isFloatingBarEnabled()) {
        syncFloatingBar(true, false);
    }
    // Preserved keys (e.g., Shift+Space) bypass OnTestKeyDown; cancel any armed Shift tap so
    // releasing Shift afterward never fires a spurious Chinese/English mode toggle.
    m_session->cancelPendingShiftTap();
    if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_FullWidth)) {
        if (m_session->isComposing() || m_session->isCandidateVisible()) {
            *pfEaten = TRUE;
            return S_OK;
        }
        dismissToolTipWindow();
        KeyKeyStepResult res = m_session->toggleFullWidthModeWithToast();
        applyStepResult(effCtx, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_CycleIM)) {
        if (m_runtime && !(m_session->isComposing() || m_session->isCandidateVisible())) {
            m_runtime->checkAndReloadConfigIfNeeded(false);
            syncDynamicPreservedKeys();
        }
        if (m_runtime && !m_runtime->appearanceSettings().toggleInputMethodWithCtrlBackslash) {
            *pfEaten = FALSE;
            return S_OK;
        }
        dismissToolTipWindow();
        KeyKeyStepResult res = m_session->cycleInputMethodWithToast();
        applyStepResult(effCtx, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_Symbol)) {
        if (!isPunctuationKeyboardAvailable()) {
            *pfEaten = FALSE;
            return S_OK;
        }
        dismissToolTipWindow();
        if (isPunctuationKeyboardVisibleEffective()) {
            m_punctuationKeyboardWindow.hide();
            if (m_remotePunctKeyboardVisible) {
                m_uiHostClient.sendHidePunctKeyboard();
                m_remotePunctKeyboardVisible = false;
            }
            syncFloatingBar(false, false);
            *pfEaten = TRUE;
            return S_OK;
        }
        if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
            m_runtime->checkAndReloadConfigIfNeeded(false);
            syncDynamicPreservedKeys();
        }
        KeyKeyStepResult res;
        m_session->dismissAssociatedPhrasesIfAny(&res);
        res.handled = true;
        res.openPunctuationKeyboard = true;
        applyStepResult(effCtx, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_SymbolTable)) {
        if (!isSymbolPickerAvailable()) {
            *pfEaten = FALSE;
            return S_OK;
        }
        dismissToolTipWindow();
        if (isSymbolWindowVisibleEffective()) {
            m_symbolWindow.hide();
            if (m_remoteSymbolWindowVisible) {
                m_uiHostClient.sendHideSymbolWindow();
                m_remoteSymbolWindowVisible = false;
            }
            m_symbolWindowWanted = false;
            m_symbolKeyboardNavActive = false;
            syncFloatingBar(false, false);
            *pfEaten = TRUE;
            return S_OK;
        }
        if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
            m_runtime->checkAndReloadConfigIfNeeded(false);
            syncDynamicPreservedKeys();
        }
        KeyKeyStepResult res;
        m_session->dismissAssociatedPhrasesIfAny(&res);
        res.handled = true;
        res.openSymbolWindow = true;
        applyStepResult(effCtx, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_SimpToggle)) {
        const UINT prevVk = m_simpToggleVk;
        if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
            m_runtime->checkAndReloadConfigIfNeeded(false);
            syncDynamicPreservedKeys();
        }
        if (m_simpToggleVk == 0 || m_simpToggleVk != prevVk) {
            // The shortcut was disabled or changed in Preferences; do not hijack or toggle on the stale shortcut.
            *pfEaten = FALSE;
            return S_OK;
        }
        dismissToolTipWindow();
        KeyKeyStepResult res = m_session->toggleSimplifiedChineseWithToast();
        applyStepResult(effCtx, res);
        *pfEaten = TRUE;
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfCompositionSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) {
    const bool isCurrent = (pComposition == nullptr || pComposition == m_composition);
    if (pComposition) {
        ITfRange* range = nullptr;
        if (SUCCEEDED(pComposition->GetRange(&range)) && range) {
            ITfContext* rangeCtx = nullptr;
            if (SUCCEEDED(range->GetContext(&rangeCtx)) && rangeCtx) {
                clearDisplayAttributes(ecWrite, rangeCtx, range);
                rangeCtx->Release();
            } else if (isCurrent && m_activeContext) {
                clearDisplayAttributes(ecWrite, m_activeContext, range);
            }
            range->Release();
        }
    }
    if (!isCurrent) {
        return S_OK;
    }
    const bool promoteFirstKey = canPromoteFirstKeyComposition(nullptr, true);
    ++m_editGeneration;
    m_pendingCommitText.clear();
    m_pendingCommitContext = nullptr;
    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    setCompositionContext(nullptr);
    resetInlineCompositionCache();
    m_usingFloatingInputBuffer = false;
    m_lastInputBufferData = {};
    if (promoteFirstKey) {
        // Excel grid -> in-cell edit promotion can terminate keystroke 1's composition before
        // switching ITfContext (or within the same context): preserve engine preedit and remember
        // the 1st-keystroke text so applyCompositionEdit adopts it in place without duplication.
        m_firstKeyPromotionOriginTerminated = true;
        setAdoptTrailingPreedit(
            m_firstKeyPromotionOriginContext ? m_firstKeyPromotionOriginContext : m_activeContext,
            m_firstKeyPromotionText,
            false);
    } else {
        disarmFirstKeyPromotion(true);
        if (m_session) {
            m_session->clearComposition();
        }
    }
    m_inputBufferWindow.hide();
    m_candidateWindow.hide();
    if (m_remoteInputBufferVisible) { m_uiHostClient.sendHideInputBuffer(); m_remoteInputBufferVisible = false; }
    if (m_remoteCandidateVisible) { m_uiHostClient.sendHideCandidate(); m_remoteCandidateVisible = false; }
    endUIElementIfNeeded();
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfTextLayoutSink, ITfTextEditSink & ITfCompartmentEventSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnEndEdit(ITfContext* pic, TfEditCookie ecReadOnly, ITfEditRecord* pEditRecord) {
    // Exclude this text service's own TSF write sessions using the canonical ITfContext::InWriteSession
    // check (covering both synchronous and async queued DoEditSession callbacks), falling back to
    // m_inOwnEditSession for minimal mock contexts that return E_NOTIMPL.
    if (pic && m_clientId != TF_CLIENTID_NULL) {
        BOOL inOwnWrite = FALSE;
        if (SUCCEEDED(pic->InWriteSession(m_clientId, &inOwnWrite)) && inOwnWrite) {
            return S_OK;
        }
    }
    // Cancel any armed Shift tap when an external selection/edit occurs (e.g., Shift + Mouse Click
    // text selection within 300ms) so releasing Shift afterward never flips Chinese/English mode.
    // Also refresh GUID_PROP_INPUTSCOPE zero-lock using msctf.dll's own ecReadOnly cookie on
    // single-context hosts (Chromium/Electron) so both IS_PASSWORD -> IS_DEFAULT and
    // IS_DEFAULT -> IS_PASSWORD transitions update immediately without RequestEditSession, while
    // never discarding an already-confirmed IS_PASSWORD verdict across intra-password edits.
    if (!m_inOwnEditSession) {
        BOOL selChanged = FALSE;
        if (!pEditRecord || (SUCCEEDED(pEditRecord->GetSelectionStatus(&selChanged)) && selChanged)) {
            if (m_session) {
                m_session->cancelPendingShiftTap();
            }
            if (pic && (!m_activeContext || m_activeContext == pic)) {
                ITfReadOnlyProperty* scopeProp = nullptr;
                if (SUCCEEDED(pic->GetAppProperty(kGUID_PROP_INPUTSCOPE, &scopeProp)) && scopeProp) {
                    bool endEditPwd = false;
                    if (ProbeInputScopePropertyWithCookie(ecReadOnly, pic, scopeProp, endEditPwd)) {
                        ++m_inputScopeGeneration;
                        setPendingInputScopeProbeContext(nullptr);
                        setCachedInputScopeContext(pic, endEditPwd);
                        scopeProp->Release();
                        if (endEditPwd) {
                            cleanupForDisabledContext(pic);
                        }
                    } else {
                        scopeProp->Release();
                        // Selection range could not be evaluated on ecReadOnly (e.g. empty selection
                        // or TF_INVALID_COOKIE). Never clear an already-confirmed IS_PASSWORD verdict;
                        // trigger a non-destructive refresh probe that updates the cache only when a
                        // selection read succeeds.
                        if (m_threadMgr && !m_hasExplicitFocusLoss && m_pendingInputScopeProbeContext != pic) {
                            (void)isContextDisabledOrPassword(pic, false);
                        }
                    }
                }
            }
        }
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnLayoutChange(ITfContext* pic, TfLayoutCode lcode, ITfContextView* /*pView*/) {
    if (lcode != TF_LC_CHANGE || !pic || !m_threadMgr || m_hasExplicitFocusLoss || m_hasThreadFocusLoss) {
        return S_OK;
    }
    if (!m_composition && !m_usingFloatingInputBuffer && !m_candidateSessionActive) {
        return S_OK;
    }
    if (m_activeContext && m_activeContext != pic) {
        return S_OK;
    }
    if (m_compositionContext && m_compositionContext != pic) {
        return S_OK;
    }

    pic->AddRef();
    AddRef();
    std::shared_ptr<ITfContext> ctxHolder(pic, [](ITfContext* p) {
        if (p) p->Release();
    });
    std::shared_ptr<KeyKeyTextService> selfHolder(this, [](KeyKeyTextService* p) {
        if (p) p->Release();
    });

    auto* readSession = new (std::nothrow) KeyKeyEditSession([selfHolder, ctxHolder](TfEditCookie ec) -> HRESULT {
        if (!selfHolder->m_threadMgr || selfHolder->m_hasExplicitFocusLoss || selfHolder->m_hasThreadFocusLoss) {
            return S_OK;
        }
        if (!selfHolder->m_composition && !selfHolder->m_usingFloatingInputBuffer && !selfHolder->m_candidateSessionActive) {
            return S_OK;
        }
        if (selfHolder->m_activeContext && selfHolder->m_activeContext != ctxHolder.get()) {
            return S_OK;
        }
        if (selfHolder->m_compositionContext && selfHolder->m_compositionContext != ctxHolder.get()) {
            return S_OK;
        }
        RECT rcExt = {};
        bool measured = false;
        if (selfHolder->m_composition) {
            ITfRange* compRange = nullptr;
            if (SUCCEEDED(selfHolder->m_composition->GetRange(&compRange)) && compRange) {
                measured = selfHolder->queryCompositionCaretRect(
                    ec, ctxHolder.get(), compRange, selfHolder->m_lastCursorIndex, rcExt);
                compRange->Release();
            }
        } else {
            measured = selfHolder->querySelectionCaretRect(ec, ctxHolder.get(), rcExt);
        }

        if (measured) {
            selfHolder->m_lastCaretRect = rcExt;
            selfHolder->m_hasValidCaretRect = true;
            RECT candAnchor = rcExt;
            if (selfHolder->m_usingFloatingInputBuffer &&
                selfHolder->isInputBufferVisibleEffective() &&
                !selfHolder->m_lastInputBufferData.composingText.empty() &&
                !IsSecureMode(selfHolder->m_activateFlags) &&
                !IsNonImmersiveGameUiLessMode(selfHolder->m_activateFlags)) {
                if (selfHolder->shouldDelegateToUiHost(selfHolder->m_inputBufferWindow.hwnd())) {
                    if (selfHolder->m_uiHostClient.sendUpdateInputBuffer(selfHolder->m_lastInputBufferData, rcExt)) {
                        selfHolder->m_remoteInputBufferVisible = true;
                    }
                } else if (selfHolder->ensureInputBufferWindow()) {
                    selfHolder->m_inputBufferWindow.updateAndShow(selfHolder->m_lastInputBufferData, rcExt);
                    candAnchor = selfHolder->m_inputBufferWindow.cursorAnchorRect();
                }
            }
            if (selfHolder->m_candidateSessionActive &&
                selfHolder->shouldShowOwnCandidatePopup() &&
                !selfHolder->m_lastCandidateWindowData.candidates.empty()) {
                if (selfHolder->shouldDelegateToUiHost(selfHolder->m_candidateWindow.hwnd())) {
                    if (selfHolder->m_uiHostClient.sendUpdateCandidate(
                            selfHolder->m_lastCandidateWindowData, candAnchor,
                            selfHolder->m_usingFloatingInputBuffer && selfHolder->m_remoteInputBufferVisible)) {
                        selfHolder->m_remoteCandidateVisible = true;
                    }
                } else if (selfHolder->ensureCandidateWindow()) {
                    selfHolder->m_candidateWindow.updateAndShow(selfHolder->m_lastCandidateWindowData, candAnchor);
                }
            }
        }
        return S_OK;
    });
    if (readSession) {
        HRESULT hrSession = S_OK;
        pic->RequestEditSession(m_clientId, readSession, TF_ES_ASYNCDONTCARE | TF_ES_READ, &hrSession);
        readSession->Release();
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnChange(REFGUID rguid) {
    if (m_updatingCompartments || !m_threadMgr || !m_session || !m_isProfileActive) {
        return S_OK;
    }
    const bool isOpenClose = IsEqualGUID(rguid, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE) != FALSE;
    const bool isConversion = IsEqualGUID(rguid, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION) != FALSE;
    if (!isOpenClose && !isConversion) {
        return S_OK;
    }

    ITfCompartmentMgr* compMgr = nullptr;
    if (FAILED(m_threadMgr->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) || !compMgr) {
        return S_OK;
    }
    ITfCompartment* comp = nullptr;
    VARIANT var;
    VariantInit(&var);
    bool gotValue = false;
    if (SUCCEEDED(compMgr->GetCompartment(rguid, &comp)) && comp) {
        gotValue = (SUCCEEDED(comp->GetValue(&var)) && var.vt == VT_I4);
        comp->Release();
    }
    compMgr->Release();

    if (!gotValue) {
        VariantClear(&var);
        return S_OK;
    }

    const LONG val = var.lVal;
    VariantClear(&var);

    bool wantAlpha = m_session->isAlphanumericMode();
    bool wantFull = m_session->isFullWidthMode();
    if (isOpenClose) {
        wantAlpha = (val == 0);
    } else {
        wantAlpha = ((val & TF_CONVERSIONMODE_NATIVE) == 0);
        wantFull = ((val & TF_CONVERSIONMODE_FULLSHAPE) != 0);
    }

    if (wantAlpha == m_session->isAlphanumericMode() && wantFull == m_session->isFullWidthMode()) {
        return S_OK;
    }

    if (wantAlpha && !m_session->isAlphanumericMode() && m_sawSelfActiveKeyboardProfile) {
        bool queried = false;
        if (!isKeyKeyActiveKeyboardProfile(&queried) && queried) {
            KeyKeyTsfDiagLog(
                L"OnChange",
                L"ignored foreign-layout compartment flip (val=%ld, isOpenClose=%d) before OnActivated(FALSE)",
                val,
                isOpenClose ? 1 : 0);
            return S_OK;
        }
    }
    KeyKeyTsfDiagLog(
        L"OnChange",
        L"syncing external compartment (isOpenClose=%d, val=%ld -> alpha=%d, full=%d)",
        isOpenClose ? 1 : 0,
        val,
        wantAlpha ? 1 : 0,
        wantFull ? 1 : 0);

    if (wantAlpha && !m_session->isAlphanumericMode() &&
        (m_session->isComposing() || m_session->isCandidateVisible() || m_composition != nullptr)) {
        ITfContext* ctx = nullptr;
        if (m_compositionContext) {
            ctx = m_compositionContext;
            ctx->AddRef();
        } else if (m_activeContext) {
            ctx = m_activeContext;
            ctx->AddRef();
        } else {
            ctx = getFocusedContext();
        }
        KeyKeyStepResult res = m_session->toggleAlphanumericModeWithToast();
        res.statusToastTitle.clear();
        res.statusToastBody.clear();
        m_session->setFullWidthMode(wantFull);
        syncCompartmentsFromSession();
        applyStepResult(ctx, res, true);
        if (ctx) {
            ctx->Release();
        }
    } else {
        m_session->cancelPendingShiftTap();
        const bool needsClear =
            wantAlpha &&
            (m_session->isComposing() || m_session->isCandidateVisible() || m_composition != nullptr);
        if (needsClear) {
            m_session->clearComposition();
        }
        m_session->setAlphanumericMode(wantAlpha);
        m_session->setFullWidthMode(wantFull);
        syncCompartmentsFromSession();
        if (needsClear) {
            ITfContext* ctx = nullptr;
            if (m_compositionContext) {
                ctx = m_compositionContext;
                ctx->AddRef();
            } else if (m_activeContext) {
                ctx = m_activeContext;
                ctx->AddRef();
            } else {
                ctx = getFocusedContext();
            }
            KeyKeyStepResult clearRes;
            clearRes.stateChanged = true;
            applyStepResult(ctx, clearRes, true);
            if (ctx) {
                ctx->Release();
            }
        }
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// Composition & UI Update Pipeline
// ---------------------------------------------------------------------------

void KeyKeyTextService::presentAuxiliaryPopups(const KeyKeyStepResult& step, const RECT& anchorRect) {
    if (!IsSecureMode(m_activateFlags) && !IsNonImmersiveGameUiLessMode(m_activateFlags) && !m_hasThreadFocusLoss) {
        std::string theme = m_runtime ? m_runtime->appearanceSettings().themeMode : "Auto";
        if (step.openPunctuationKeyboard && isPunctuationKeyboardAvailable()) {
            togglePunctuationKeyboard(anchorRect);
        }
        if (step.openSymbolWindow && isSymbolPickerAvailable()) {
            toggleSymbolWindow(nullptr);
        }
        if (!step.statusToastBody.empty()) {
            if (shouldDelegateToUiHost(m_notifyWindow.hwnd())) {
                m_notifyWindow.hide();
                m_uiHostClient.sendShowNotify(false, step.statusToastTitle, step.statusToastBody, anchorRect, false, theme);
            } else if (ensureNotifyWindow()) {
                if (shouldDelegateToUiHost(m_notifyWindow.hwnd())) {
                    m_notifyWindow.hide();
                    m_uiHostClient.sendShowNotify(false, step.statusToastTitle, step.statusToastBody, anchorRect, false, theme);
                } else {
                    m_notifyWindow.showToast(step.statusToastTitle, step.statusToastBody, anchorRect, false, theme);
                    if (shouldDelegateToUiHost(m_notifyWindow.hwnd())) {
                        m_notifyWindow.hide();
                        m_uiHostClient.sendShowNotify(false, step.statusToastTitle, step.statusToastBody, anchorRect, false, theme);
                    }
                }
            }
        }
        RECT tipAnchor = (m_usingFloatingInputBuffer && m_inputBufferWindow.isVisible())
            ? m_inputBufferWindow.cursorAnchorRect()
            : anchorRect;
        if (!step.toolTipText.empty() && !isCandidatePopupVisibleEffective() && !isSymbolWindowVisibleEffective()) {
            if (shouldDelegateToUiHost(m_toolTipWindow.hwnd())) {
                m_toolTipWindow.hide();
                m_remoteToolTipVisible = m_uiHostClient.sendShowNotify(true, L"", step.toolTipText, tipAnchor, true, theme);
            } else if (ensureToolTipWindow()) {
                if (shouldDelegateToUiHost(m_toolTipWindow.hwnd())) {
                    m_toolTipWindow.hide();
                    m_remoteToolTipVisible = m_uiHostClient.sendShowNotify(true, L"", step.toolTipText, tipAnchor, true, theme);
                } else {
                    m_remoteToolTipVisible = false;
                    m_toolTipWindow.showToolTip(step.toolTipText, tipAnchor, theme);
                    if (shouldDelegateToUiHost(m_toolTipWindow.hwnd())) {
                        m_toolTipWindow.hide();
                        m_remoteToolTipVisible = m_uiHostClient.sendShowNotify(true, L"", step.toolTipText, tipAnchor, true, theme);
                    }
                }
            }
        } else if (isCandidatePopupVisibleEffective() || isSymbolWindowVisibleEffective() || !step.composingText.empty()) {
            dismissToolTipWindow();
        }
    }
    syncCompartmentsFromSession();
}

HRESULT KeyKeyTextService::applyStepResult(ITfContext* context, const KeyKeyStepResult& result, bool allowAsyncFallback) {
    if (result.beep && (!m_runtime || m_runtime->appearanceSettings().playSoundOnTypingError)) {
        MessageBeep(MB_OK);
    }

    const bool engineStillComposing = m_session && (m_session->isComposing() || m_session->isCandidateVisible());
    const bool preserveActiveComposition =
        result.committedText.empty() &&
        m_pendingCommitText.empty() &&
        result.composingText.empty() &&
        !result.candidateVisible &&
        engineStillComposing;

    if (preserveActiveComposition && (m_composition != nullptr || m_usingFloatingInputBuffer)) {
        presentAuxiliaryPopups(result, m_hasValidCaretRect ? m_lastCaretRect : fallbackCaretRect());
        m_lastEditHr = S_OK;
        return S_OK;
    }

    KeyKeyStepResult effectiveResult = result;
    if (preserveActiveComposition && m_session) {
        KeyKeyStepResult snap = m_session->snapshotState();
        snap.handled = result.handled;
        snap.stateChanged = result.stateChanged;
        snap.beep = result.beep;
        snap.openSymbolWindow = result.openSymbolWindow;
        snap.openPunctuationKeyboard = result.openPunctuationKeyboard;
        snap.openPreferences = result.openPreferences;
        if (!result.statusToastBody.empty() || !result.statusToastTitle.empty()) {
            snap.statusToastTitle = result.statusToastTitle;
            snap.statusToastBody = result.statusToastBody;
        }
        if (!result.toolTipText.empty()) {
            snap.toolTipText = result.toolTipText;
        }
        effectiveResult = std::move(snap);
    }

    if (context) {
        if (m_layoutSinkContext != context) {
            adviseTextLayoutSink(context);
        }
        if (m_pendingCommitContext && m_pendingCommitContext != context) {
            m_pendingCommitText.clear();
            m_pendingCommitContext = nullptr;
        }
        if (!effectiveResult.committedText.empty()) {
            m_pendingCommitText += effectiveResult.committedText;
            m_pendingCommitContext = context;
        }
    }

    RECT caretRect = fallbackCaretRect();
    const bool preferFloatingInput =
        !IsSecureMode(m_activateFlags) &&
        !IsNonImmersiveGameUiLessMode(m_activateFlags) &&
        m_threadMgr != nullptr &&
        m_runtime != nullptr &&
        m_runtime->appearanceSettings().useFloatingInputBuffer;
    const bool inlineCompositionUnchanged =
        context != nullptr &&
        m_composition != nullptr &&
        !m_usingFloatingInputBuffer &&
        !preferFloatingInput &&
        m_compositionContext == context &&
        m_pendingCommitText.empty() &&
        effectiveResult.committedText.empty() &&
        !effectiveResult.composingText.empty() &&
        effectiveResult.composingText == m_lastInlineComposingText &&
        effectiveResult.cursorIndex == m_lastCursorIndex &&
        effectiveResult.solidHighlightRanges == m_lastInlineHighlightRanges;
    const bool floatingCompositionPagingOnly =
        context != nullptr &&
        m_usingFloatingInputBuffer &&
        m_composition == nullptr &&
        m_compositionContext == context &&
        m_pendingCommitText.empty() &&
        effectiveResult.committedText.empty() &&
        !effectiveResult.composingText.empty() &&
        effectiveResult.composingText == m_lastFloatingComposingText &&
        effectiveResult.cursorIndex == m_lastCursorIndex &&
        m_hasValidCaretRect;

    if (inlineCompositionUnchanged || floatingCompositionPagingOnly) {
        if (inlineCompositionUnchanged && !m_hasValidCaretRect) {
            auto* readSession = new (std::nothrow) KeyKeyEditSession([this, context](TfEditCookie ec) -> HRESULT {
                if (m_composition != nullptr && m_compositionContext == context) {
                    ITfRange* compRange = nullptr;
                    if (SUCCEEDED(m_composition->GetRange(&compRange)) && compRange) {
                        RECT queried = {};
                        if (queryCompositionCaretRect(ec, context, compRange, m_lastCursorIndex, queried)) {
                            m_lastCaretRect = queried;
                            m_hasValidCaretRect = true;
                        }
                        compRange->Release();
                    }
                }
                return S_OK;
            });
            if (readSession) {
                HRESULT hrSession = E_FAIL;
                context->RequestEditSession(m_clientId, readSession, TF_ES_SYNC | TF_ES_READ, &hrSession);
                readSession->Release();
            }
        }
        const RECT displayRect = m_hasValidCaretRect ? m_lastCaretRect : caretRect;
        ++m_editGeneration;
        updateCandidatePresentation(effectiveResult, displayRect);
        presentAuxiliaryPopups(effectiveResult, displayRect);
        m_lastEditHr = S_OK;
        return S_OK;
    }

    const bool needsEdit = context &&
        (!m_pendingCommitText.empty() ||
         !effectiveResult.committedText.empty() ||
         !effectiveResult.composingText.empty() ||
         !m_adoptTrailingPreedit.empty() ||
         m_composition != nullptr ||
         m_usingFloatingInputBuffer);

    if (!needsEdit) {
        if (context && m_pendingAsyncEditCount == 0) {
            ++m_editGeneration;
        }
        updateCandidatePresentation(effectiveResult, caretRect);
        presentAuxiliaryPopups(effectiveResult, caretRect);
        m_lastEditHr = S_OK;
        return S_OK;
    }

    struct EditAttemptState {
        bool executed = false;
        bool asyncPhase = false;
        bool caretRectMeasured = false;
        bool compositionRejected = false;
        bool countedAsync = false;
        RECT caretRect = {};
        std::shared_ptr<KeyKeyTextService> selfForAsyncCount;
        void releaseAsyncCount() {
            if (countedAsync && selfForAsyncCount) {
                if (selfForAsyncCount->m_pendingAsyncEditCount > 0) {
                    --selfForAsyncCount->m_pendingAsyncEditCount;
                }
                countedAsync = false;
                selfForAsyncCount.reset();
            }
        }
        ~EditAttemptState() {
            releaseAsyncCount();
        }
    };

    const uint64_t stepGen = ++m_editGeneration;
    auto state = std::make_shared<EditAttemptState>();
    state->caretRect = caretRect;

    context->AddRef();
    AddRef();
    std::shared_ptr<ITfContext> ctxHolder(context, [](ITfContext* p) {
        if (p) p->Release();
    });
    std::shared_ptr<KeyKeyTextService> selfHolder(this, [](KeyKeyTextService* p) {
        if (p) p->Release();
    });
    KeyKeyStepResult resultCopy = effectiveResult;

    auto runCallback = [selfHolder, ctxHolder, resultCopy, state, stepGen](TfEditCookie ec) -> HRESULT {
        state->releaseAsyncCount();
        if (!selfHolder->m_threadMgr || selfHolder->m_hasExplicitFocusLoss) {
            return TF_E_DISCONNECTED;
        }
        if (selfHolder->m_activeContext && selfHolder->m_activeContext != ctxHolder.get()) {
            if (selfHolder->m_pendingCommitContext == ctxHolder.get()) {
                selfHolder->m_pendingCommitText.clear();
                selfHolder->m_pendingCommitContext = nullptr;
            }
            return S_OK;
        }
        if (stepGen != selfHolder->m_editGeneration) {
            return S_OK;
        }
        state->executed = true;
        HRESULT hr = selfHolder->applyCompositionEdit(
            ec, ctxHolder.get(), resultCopy, state->caretRect, state->caretRectMeasured, state->compositionRejected);
        if (state->asyncPhase) {
            if (state->compositionRejected || FAILED(hr)) {
                if (state->compositionRejected || !selfHolder->m_composition) {
                    selfHolder->m_usingFloatingInputBuffer = false;
                    selfHolder->m_lastInputBufferData = {};
                    selfHolder->m_inputBufferWindow.hide();
                    selfHolder->m_candidateWindow.hide();
                    if (selfHolder->m_remoteInputBufferVisible) { selfHolder->m_uiHostClient.sendHideInputBuffer(); selfHolder->m_remoteInputBufferVisible = false; }
                    if (selfHolder->m_remoteCandidateVisible) { selfHolder->m_uiHostClient.sendHideCandidate(); selfHolder->m_remoteCandidateVisible = false; }
                    selfHolder->endUIElementIfNeeded();
                } else if (!selfHolder->m_hasThreadFocusLoss &&
                           resultCopy.candidateVisible &&
                           !resultCopy.candidates.empty()) {
                    const RECT fallbackRc = selfHolder->m_hasValidCaretRect ? selfHolder->m_lastCaretRect : state->caretRect;
                    selfHolder->updateCandidatePresentation(resultCopy, fallbackRc);
                }
                selfHolder->m_lastEditHr = FAILED(hr) ? hr : E_FAIL;
                if (!selfHolder->m_hasThreadFocusLoss) {
                    selfHolder->presentAuxiliaryPopups(resultCopy, state->caretRect);
                }
                return selfHolder->m_lastEditHr;
            }
            if (state->caretRectMeasured) {
                selfHolder->m_lastCaretRect = state->caretRect;
                selfHolder->m_hasValidCaretRect = true;
            }
            const RECT displayRect = state->caretRectMeasured
                ? state->caretRect
                : (selfHolder->m_hasValidCaretRect ? selfHolder->m_lastCaretRect : state->caretRect);
            if (!selfHolder->m_hasThreadFocusLoss) {
                selfHolder->updateCandidatePresentation(resultCopy, displayRect);
                selfHolder->presentAuxiliaryPopups(resultCopy, displayRect);
            } else {
                selfHolder->m_inputBufferWindow.hide();
                selfHolder->m_candidateWindow.hide();
                if (selfHolder->m_remoteInputBufferVisible) { selfHolder->m_uiHostClient.sendHideInputBuffer(); selfHolder->m_remoteInputBufferVisible = false; }
                if (selfHolder->m_remoteCandidateVisible) { selfHolder->m_uiHostClient.sendHideCandidate(); selfHolder->m_remoteCandidateVisible = false; }
            }
            selfHolder->m_lastEditHr = S_OK;
        }
        return hr;
    };

    HRESULT hrEditOutcome = E_FAIL;
    auto* session = new (std::nothrow) KeyKeyEditSession(runCallback);
    if (!session) {
        hrEditOutcome = E_OUTOFMEMORY;
    } else {
        HRESULT hrSession = S_OK;
        HRESULT hrReq = context->RequestEditSession(m_clientId, session, TF_ES_SYNC | TF_ES_READWRITE, &hrSession);
        session->Release();

        if (m_hasExplicitFocusLoss || (m_activeContext && m_activeContext != context)) {
            return S_OK;
        }

        if (state->executed) {
            HRESULT hrEffective = FAILED(hrReq) ? hrReq : hrSession;
            if (state->compositionRejected) {
                disarmFirstKeyPromotion(true);
                m_usingFloatingInputBuffer = false;
                m_lastInputBufferData = {};
                m_inputBufferWindow.hide();
                m_candidateWindow.hide();
                if (m_remoteInputBufferVisible) {
                    m_uiHostClient.sendHideInputBuffer();
                    m_remoteInputBufferVisible = false;
                }
                if (m_remoteCandidateVisible) {
                    m_uiHostClient.sendHideCandidate();
                    m_remoteCandidateVisible = false;
                }
                endUIElementIfNeeded();
                hrEditOutcome = FAILED(hrEffective) ? hrEffective : E_FAIL;
            } else if (FAILED(hrEffective)) {
                if (!m_composition) {
                    m_usingFloatingInputBuffer = false;
                    m_lastInputBufferData = {};
                    m_inputBufferWindow.hide();
                    m_candidateWindow.hide();
                    if (m_remoteInputBufferVisible) {
                        m_uiHostClient.sendHideInputBuffer();
                        m_remoteInputBufferVisible = false;
                    }
                    if (m_remoteCandidateVisible) {
                        m_uiHostClient.sendHideCandidate();
                        m_remoteCandidateVisible = false;
                    }
                    endUIElementIfNeeded();
                } else if (effectiveResult.candidateVisible && !effectiveResult.candidates.empty()) {
                    const RECT displayRect = m_hasValidCaretRect ? m_lastCaretRect : caretRect;
                    updateCandidatePresentation(effectiveResult, displayRect);
                }
                hrEditOutcome = hrEffective;
            } else {
                if (state->caretRectMeasured) {
                    caretRect = state->caretRect;
                    m_lastCaretRect = caretRect;
                    m_hasValidCaretRect = true;
                } else if (m_hasValidCaretRect) {
                    caretRect = m_lastCaretRect;
                }
                updateCandidatePresentation(effectiveResult, caretRect);
                hrEditOutcome = S_OK;
            }
        } else if (hrReq == TF_S_ASYNC || (SUCCEEDED(hrReq) && hrSession == TF_S_ASYNC)) {
            state->asyncPhase = true;
            state->countedAsync = true;
            state->selfForAsyncCount = selfHolder;
            ++m_pendingAsyncEditCount;
            hrEditOutcome = TF_S_ASYNC;
            KeyKeyTsfDiagLog(L"EditSession", L"deferred sync edit returned TF_S_ASYNC (pending=%d)", m_pendingAsyncEditCount);
        } else {
            const HRESULT hrSyncFail = FAILED(hrReq) ? hrReq : (FAILED(hrSession) ? hrSession : E_FAIL);
            const bool permanentlyUnwritable =
                !allowAsyncFallback ||
                !m_threadMgr ||
                hrSyncFail == TF_E_DISCONNECTED ||
                hrSyncFail == TF_E_READONLY;
            bool asyncExecuted = false;

            if (!permanentlyUnwritable) {
                auto asyncState = std::make_shared<EditAttemptState>();
                asyncState->caretRect = caretRect;
                asyncState->asyncPhase = false;
                auto* asyncSession = new (std::nothrow) KeyKeyEditSession(
                    [selfHolder, ctxHolder, resultCopy, asyncState, stepGen](TfEditCookie ec) -> HRESULT {
                        asyncState->releaseAsyncCount();
                        if (!selfHolder->m_threadMgr || selfHolder->m_hasExplicitFocusLoss) {
                            return TF_E_DISCONNECTED;
                        }
                        if (selfHolder->m_activeContext && selfHolder->m_activeContext != ctxHolder.get()) {
                            if (selfHolder->m_pendingCommitContext == ctxHolder.get()) {
                                selfHolder->m_pendingCommitText.clear();
                                selfHolder->m_pendingCommitContext = nullptr;
                            }
                            return S_OK;
                        }
                        if (stepGen != selfHolder->m_editGeneration) {
                            return S_OK;
                        }
                        asyncState->executed = true;
                        HRESULT hr = selfHolder->applyCompositionEdit(
                            ec, ctxHolder.get(), resultCopy, asyncState->caretRect,
                            asyncState->caretRectMeasured, asyncState->compositionRejected);
                        if (asyncState->compositionRejected || FAILED(hr)) {
                            if (asyncState->compositionRejected || !selfHolder->m_composition) {
                                selfHolder->m_usingFloatingInputBuffer = false;
                                selfHolder->m_lastInputBufferData = {};
                                selfHolder->m_inputBufferWindow.hide();
                                selfHolder->m_candidateWindow.hide();
                                if (selfHolder->m_remoteInputBufferVisible) { selfHolder->m_uiHostClient.sendHideInputBuffer(); selfHolder->m_remoteInputBufferVisible = false; }
                                if (selfHolder->m_remoteCandidateVisible) { selfHolder->m_uiHostClient.sendHideCandidate(); selfHolder->m_remoteCandidateVisible = false; }
                                selfHolder->endUIElementIfNeeded();
                            } else if (!selfHolder->m_hasThreadFocusLoss &&
                                       resultCopy.candidateVisible &&
                                       !resultCopy.candidates.empty()) {
                                const RECT fallbackRc = selfHolder->m_hasValidCaretRect ? selfHolder->m_lastCaretRect : asyncState->caretRect;
                                selfHolder->updateCandidatePresentation(resultCopy, fallbackRc);
                            }
                            selfHolder->m_lastEditHr = FAILED(hr) ? hr : E_FAIL;
                            if (asyncState->asyncPhase && !selfHolder->m_hasThreadFocusLoss) {
                                selfHolder->presentAuxiliaryPopups(resultCopy, asyncState->caretRect);
                            }
                            return selfHolder->m_lastEditHr;
                        }
                        if (asyncState->caretRectMeasured) {
                            selfHolder->m_lastCaretRect = asyncState->caretRect;
                            selfHolder->m_hasValidCaretRect = true;
                        }
                        const RECT displayRect = asyncState->caretRectMeasured
                            ? asyncState->caretRect
                            : (selfHolder->m_hasValidCaretRect ? selfHolder->m_lastCaretRect : asyncState->caretRect);
                        if (!selfHolder->m_hasThreadFocusLoss) {
                            selfHolder->updateCandidatePresentation(resultCopy, displayRect);
                        } else {
                            selfHolder->m_inputBufferWindow.hide();
                            selfHolder->m_candidateWindow.hide();
                            if (selfHolder->m_remoteInputBufferVisible) { selfHolder->m_uiHostClient.sendHideInputBuffer(); selfHolder->m_remoteInputBufferVisible = false; }
                            if (selfHolder->m_remoteCandidateVisible) { selfHolder->m_uiHostClient.sendHideCandidate(); selfHolder->m_remoteCandidateVisible = false; }
                        }
                        selfHolder->m_lastEditHr = S_OK;
                        if (asyncState->asyncPhase && !selfHolder->m_hasThreadFocusLoss) {
                            selfHolder->presentAuxiliaryPopups(resultCopy, displayRect);
                        }
                        return S_OK;
                    });
                if (!asyncSession) {
                    hrEditOutcome = E_OUTOFMEMORY;
                } else {
                    asyncState->countedAsync = true;
                    asyncState->selfForAsyncCount = selfHolder;
                    ++m_pendingAsyncEditCount;
                    HRESULT hrAsync = S_OK;
                    HRESULT hrReqAsync = context->RequestEditSession(
                        m_clientId, asyncSession, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hrAsync);
                    asyncSession->Release();
                    asyncExecuted = asyncState->executed;

                    if (asyncExecuted) {
                        asyncState->releaseAsyncCount();
                        caretRect = m_hasValidCaretRect ? m_lastCaretRect : caretRect;
                        hrEditOutcome = FAILED(hrReqAsync) ? hrReqAsync : m_lastEditHr;
                    } else if (SUCCEEDED(hrReqAsync) && (hrAsync == TF_S_ASYNC || SUCCEEDED(hrAsync))) {
                        asyncState->asyncPhase = true;
                        hrEditOutcome = TF_S_ASYNC;
                        KeyKeyTsfDiagLog(L"EditSession", L"queued TF_ES_ASYNCDONTCARE fallback (pending=%d)", m_pendingAsyncEditCount);
                    } else {
                        asyncState->releaseAsyncCount();
                        hrEditOutcome = FAILED(hrReqAsync) ? hrReqAsync : hrAsync;
                    }
                }
            } else {
                hrEditOutcome = hrSyncFail;
            }

            if (FAILED(hrEditOutcome) && !state->executed && !asyncExecuted) {
                // Permanently rejected without executing an edit session: reconcile pending commit, engine, and UI.
                disarmFirstKeyPromotion(true);
                m_pendingCommitText.clear();
                m_pendingCommitContext = nullptr;
                resetInlineCompositionCache();
                m_usingFloatingInputBuffer = false;
                m_lastInputBufferData = {};
                if (m_session && !m_composition) {
                    m_session->clearComposition();
                }
                m_inputBufferWindow.hide();
                m_candidateWindow.hide();
                if (m_remoteInputBufferVisible) { m_uiHostClient.sendHideInputBuffer(); m_remoteInputBufferVisible = false; }
                if (m_remoteCandidateVisible) { m_uiHostClient.sendHideCandidate(); m_remoteCandidateVisible = false; }
                endUIElementIfNeeded();
            }
        }
    }

    if (hrEditOutcome != TF_S_ASYNC) {
        presentAuxiliaryPopups(effectiveResult, caretRect);
    }
    m_lastEditHr = hrEditOutcome;
    return hrEditOutcome;
}

HRESULT KeyKeyTextService::applyCompositionEdit(TfEditCookie ec,
                                                ITfContext* context,
                                                const KeyKeyStepResult& result,
                                                RECT& outCaretRect,
                                                bool& outCaretRectMeasured,
                                                bool& outCompositionRejected) {
    struct OwnEditGuard {
        bool& flag;
        bool prev;
        explicit OwnEditGuard(bool& f) : flag(f), prev(f) { flag = true; }
        ~OwnEditGuard() { flag = prev; }
    } ownEditGuard(m_inOwnEditSession);

    outCaretRectMeasured = false;
    outCompositionRejected = false;

    // Defense-in-depth: never invoke a composition handle belonging to a foreign ITfContext.
    if (m_composition && m_compositionContext && m_compositionContext != context) {
        m_composition->Release();
        m_composition = nullptr;
        setCompositionContext(nullptr);
        resetInlineCompositionCache();
    }

    if (!m_adoptTrailingPreedit.empty() &&
        m_adoptTrailingPreeditContext != nullptr &&
        m_adoptTrailingPreeditContext != context) {
        clearAdoptTrailingPreedit();
    }
    const auto hasPendingAdoptForContext = [&]() -> bool {
        return !m_composition &&
               !m_adoptTrailingPreedit.empty() &&
               (m_adoptTrailingPreeditContext == nullptr || m_adoptTrailingPreeditContext == context);
    };

    // 1. Insert committed text (either replacing existing composition or inserting at selection).
    if (!m_pendingCommitText.empty()) {
        if (m_composition) {
            ITfRange* range = nullptr;
            HRESULT hrRange = m_composition->GetRange(&range);
            if (FAILED(hrRange) || !range) {
                if (range) range->Release();
                return FAILED(hrRange) ? hrRange : E_FAIL;
            }
            HRESULT hrSet = range->SetText(
                ec, 0, m_pendingCommitText.c_str(), static_cast<LONG>(m_pendingCommitText.size()));
            if (FAILED(hrSet)) {
                range->Release();
                return hrSet;
            }
            // Text write succeeded: clear pending commit immediately so it is never replayed.
            m_pendingCommitText.clear();
            m_pendingCommitContext = nullptr;

            clearDisplayAttributes(ec, context, range);
            range->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION sel = {};
            sel.range = range;
            sel.style.ase = TF_AE_NONE;
            sel.style.fInterimChar = FALSE;
            context->SetSelection(ec, 1, &sel);
            range->Release();

            ITfComposition* comp = m_composition;
            m_composition = nullptr;
            setCompositionContext(nullptr);
            resetInlineCompositionCache();
            if (comp) {
                comp->EndComposition(ec);
                comp->Release();
            }
        } else {
            ITfInsertAtSelection* insertAtSel = nullptr;
            HRESULT hrQi = context->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insertAtSel));
            if (FAILED(hrQi) || !insertAtSel) {
                if (insertAtSel) insertAtSel->Release();
                return FAILED(hrQi) ? hrQi : E_NOINTERFACE;
            }
            bool replacedAdopted = false;
            if (hasPendingAdoptForContext()) {
                ITfRange* queryRange = nullptr;
                if (SUCCEEDED(insertAtSel->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &queryRange)) && queryRange) {
                    ITfRange* adopted = FindTrailingPreeditRange(ec, queryRange, m_adoptTrailingPreedit, m_adoptRequireContextStart);
                    queryRange->Release();
                    if (adopted) {
                        HRESULT hrSet = adopted->SetText(
                            ec, 0, m_pendingCommitText.c_str(), static_cast<LONG>(m_pendingCommitText.size()));
                        if (FAILED(hrSet)) {
                            adopted->Release();
                            insertAtSel->Release();
                            return hrSet;
                        }
                        m_pendingCommitText.clear();
                        m_pendingCommitContext = nullptr;
                        clearAdoptTrailingPreedit();
                        adopted->Collapse(ec, TF_ANCHOR_END);
                        TF_SELECTION sel = {};
                        sel.range = adopted;
                        sel.style.ase = TF_AE_NONE;
                        sel.style.fInterimChar = FALSE;
                        context->SetSelection(ec, 1, &sel);
                        adopted->Release();
                        replacedAdopted = true;
                    }
                }
            }
            if (replacedAdopted) {
                insertAtSel->Release();
            } else {
                ITfRange* inserted = nullptr;
                HRESULT hrIns = insertAtSel->InsertTextAtSelection(
                    ec, 0, m_pendingCommitText.c_str(),
                    static_cast<LONG>(m_pendingCommitText.size()), &inserted);
                insertAtSel->Release();
                if (FAILED(hrIns)) {
                    if (inserted) inserted->Release();
                    return hrIns;
                }
                // Text write succeeded: clear pending commit and adoption text immediately so
                // neither is replayed or erased by Step 2.
                m_pendingCommitText.clear();
                m_pendingCommitContext = nullptr;
                clearAdoptTrailingPreedit();

                if (inserted) {
                    inserted->Collapse(ec, TF_ANCHOR_END);
                    TF_SELECTION sel = {};
                    sel.range = inserted;
                    sel.style.ase = TF_AE_NONE;
                    sel.style.fInterimChar = FALSE;
                    context->SetSelection(ec, 1, &sel);
                    inserted->Release();
                }
            }
        }
    }

    // 2. Update or end inline composition (or floating InputBufferWindow when requested / on StartComposition fallback).
    if (result.composingText.empty()) {
        if (m_composition) {
            ITfRange* range = nullptr;
            HRESULT hrRange = m_composition->GetRange(&range);
            if (FAILED(hrRange) || !range) {
                if (range) range->Release();
                return FAILED(hrRange) ? hrRange : E_FAIL;
            }
            HRESULT hrSet = range->SetText(ec, 0, L"", 0);
            if (FAILED(hrSet)) {
                range->Release();
                return hrSet;
            }
            clearDisplayAttributes(ec, context, range);
            range->Release();
            ITfComposition* comp = m_composition;
            m_composition = nullptr;
            setCompositionContext(nullptr);
            if (comp) {
                comp->EndComposition(ec);
                comp->Release();
            }
        } else if (hasPendingAdoptForContext()) {
            ITfInsertAtSelection* insertAtSel = nullptr;
            if (SUCCEEDED(context->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insertAtSel))) && insertAtSel) {
                ITfRange* queryRange = nullptr;
                if (SUCCEEDED(insertAtSel->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &queryRange)) && queryRange) {
                    ITfRange* adopted = FindTrailingPreeditRange(ec, queryRange, m_adoptTrailingPreedit, m_adoptRequireContextStart);
                    queryRange->Release();
                    if (adopted) {
                        HRESULT hrDel = adopted->SetText(ec, 0, L"", 0);
                        if (FAILED(hrDel)) {
                            adopted->Release();
                            insertAtSel->Release();
                            return hrDel;
                        }
                        adopted->Collapse(ec, TF_ANCHOR_START);
                        TF_SELECTION sel = {};
                        sel.range = adopted;
                        sel.style.ase = TF_AE_NONE;
                        sel.style.fInterimChar = FALSE;
                        context->SetSelection(ec, 1, &sel);
                        adopted->Release();
                    }
                    clearAdoptTrailingPreedit();
                }
                insertAtSel->Release();
            }
        }
        if (m_usingFloatingInputBuffer) {
            m_usingFloatingInputBuffer = false;
            setCompositionContext(nullptr);
        }
        resetInlineCompositionCache();
        outCaretRectMeasured = querySelectionCaretRect(ec, context, outCaretRect);
    } else {
        const bool canShowFloating =
            !IsSecureMode(m_activateFlags) &&
            !IsNonImmersiveGameUiLessMode(m_activateFlags) &&
            m_threadMgr != nullptr;
        const bool preferFloating =
            canShowFloating &&
            m_runtime != nullptr &&
            m_runtime->appearanceSettings().useFloatingInputBuffer;

        const bool wantsFloating =
            preferFloating || (m_usingFloatingInputBuffer && canShowFloating);
        if (wantsFloating && ensureInputBufferWindow()) {
            if (m_composition) {
                ITfRange* range = nullptr;
                HRESULT hrInline = m_composition->GetRange(&range);
                if (SUCCEEDED(hrInline) && range) {
                    hrInline = range->SetText(ec, 0, L"", 0);
                    if (SUCCEEDED(hrInline)) {
                        clearDisplayAttributes(ec, context, range);
                    }
                    range->Release();
                } else if (SUCCEEDED(hrInline)) {
                    hrInline = E_FAIL;
                }
                if (SUCCEEDED(hrInline)) {
                    ITfComposition* comp = m_composition;
                    m_composition = nullptr;
                    if (comp) {
                        hrInline = comp->EndComposition(ec);
                        comp->Release();
                    }
                }
                if (FAILED(hrInline)) {
                    m_usingFloatingInputBuffer = false;
                    setCompositionContext(nullptr);
                    return hrInline;
                }
            }
            m_usingFloatingInputBuffer = true;
            setCompositionContext(context);
            if (!m_adoptTrailingPreedit.empty()) {
                m_adoptTrailingPreeditContext = context;
            }
            m_lastInlineComposingText.clear();
            m_lastInlineHighlightRanges.clear();
            m_lastFloatingComposingText = result.composingText;
            m_lastCursorIndex = result.cursorIndex;
            outCaretRectMeasured = querySelectionCaretRect(ec, context, outCaretRect);
            return S_OK;
        }
        if (m_usingFloatingInputBuffer) {
            m_usingFloatingInputBuffer = false;
            setCompositionContext(nullptr);
            m_inputBufferWindow.hide();
            m_lastInputBufferData = {};
        }

        if (!m_composition) {
            ITfContextComposition* ctxComp = nullptr;
            ITfInsertAtSelection* insertAtSel = nullptr;
            ITfComposition* startedComp = nullptr;
            HRESULT hrStart = E_FAIL;
            if (SUCCEEDED(context->QueryInterface(IID_ITfContextComposition, reinterpret_cast<void**>(&ctxComp))) && ctxComp &&
                SUCCEEDED(context->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insertAtSel))) && insertAtSel) {
                ITfRange* insertRange = nullptr;
                hrStart = insertAtSel->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &insertRange);
                if (SUCCEEDED(hrStart) && insertRange) {
                    if (hasPendingAdoptForContext()) {
                        ITfRange* adopted = FindTrailingPreeditRange(
                            ec, insertRange, m_adoptTrailingPreedit, m_adoptRequireContextStart);
                        if (adopted) {
                            insertRange->Release();
                            insertRange = adopted;
                        }
                    }
                    hrStart = ctxComp->StartComposition(ec, insertRange, static_cast<ITfCompositionSink*>(this), &startedComp);
                    insertRange->Release();
                } else if (SUCCEEDED(hrStart)) {
                    hrStart = E_FAIL;
                }
            }
            if (insertAtSel) insertAtSel->Release();
            if (ctxComp) ctxComp->Release();

            // Guard against re-entrant OnStartComposition -> OnSetFocus / focus loss:
            // never clobber a newly promoted m_composition or leak startedComp.
            if (m_hasExplicitFocusLoss ||
                (m_activeContext && m_activeContext != context) ||
                m_composition != nullptr) {
                if (startedComp) {
                    startedComp->EndComposition(ec);
                    startedComp->Release();
                }
                return S_OK;
            }

            if (FAILED(hrStart) || !startedComp) {
                if (startedComp) {
                    startedComp->Release();
                }
                if (canShowFloating && ensureInputBufferWindow()) {
                    // Host rejected inline StartComposition: preserve engine state and any pending
                    // trailing-preedit adoption so floating-buffer commit/cancel reconciles it cleanly.
                    m_usingFloatingInputBuffer = true;
                    setCompositionContext(context);
                    if (!m_adoptTrailingPreedit.empty()) {
                        m_adoptTrailingPreeditContext = context;
                    }
                    m_lastInlineComposingText.clear();
                    m_lastInlineHighlightRanges.clear();
                    m_lastFloatingComposingText = result.composingText;
                    m_lastCursorIndex = result.cursorIndex;
                    outCaretRectMeasured = querySelectionCaretRect(ec, context, outCaretRect);
                    return S_OK;
                }
                setCompositionContext(nullptr);
                resetInlineCompositionCache();
                clearAdoptTrailingPreedit();
                if (m_session) {
                    m_session->clearComposition();
                }
                outCompositionRejected = true;
                return FAILED(hrStart) ? hrStart : TF_E_COMPOSITION_REJECTED;
            }
            m_composition = startedComp;
            setCompositionContext(context);
            clearAdoptTrailingPreedit();
        }

        ITfRange* compRange = nullptr;
        HRESULT hrRange = m_composition->GetRange(&compRange);
        if (FAILED(hrRange) || !compRange) {
            if (compRange) compRange->Release();
            return FAILED(hrRange) ? hrRange : E_FAIL;
        }
        HRESULT hrSet = compRange->SetText(
            ec, 0, result.composingText.c_str(), static_cast<LONG>(result.composingText.size()));
        if (FAILED(hrSet)) {
            resetInlineCompositionCache();
            compRange->Release();
            return hrSet;
        }
        if (!m_composition || m_compositionContext != context) {
            compRange->Release();
            return S_OK;
        }
        applyDisplayAttributes(ec, context, compRange, result);
        m_lastInlineComposingText = result.composingText;
        m_lastInlineHighlightRanges = result.solidHighlightRanges;
        m_lastFloatingComposingText.clear();
        m_lastCursorIndex = result.cursorIndex;

        // Position caret at exact UTF-16 cursor index within composition.
        ITfRange* caretRange = nullptr;
        if (SUCCEEDED(compRange->Clone(&caretRange)) && caretRange) {
            TF_HALTCOND haltEnd = {};
            haltEnd.pHaltRange = compRange;
            haltEnd.aHaltPos = TF_ANCHOR_END;
            haltEnd.dwFlags = 0;
            caretRange->Collapse(ec, TF_ANCHOR_START);
            LONG shifted = 0;
            caretRange->ShiftStart(ec, static_cast<LONG>(result.cursorIndex), &shifted, &haltEnd);
            caretRange->Collapse(ec, TF_ANCHOR_START);

            TF_SELECTION sel = {};
            sel.range = caretRange;
            sel.style.ase = TF_AE_NONE;
            sel.style.fInterimChar = FALSE;
            context->SetSelection(ec, 1, &sel);
            caretRange->Release();
        }

        // Query exact cursor-range screen coordinates (falling back to compRange; preserves last rect on TS_E_NOLAYOUT).
        outCaretRectMeasured = queryCompositionCaretRect(ec, context, compRange, result.cursorIndex, outCaretRect);
        compRange->Release();
    }
    return S_OK;
}

void KeyKeyTextService::ApplyDisplayAttributesToRange(
    TfEditCookie ec,
    ITfContext* context,
    ITfRange* compRange,
    TfGuidAtom inputAttrAtom,
    TfGuidAtom targetAttrAtom,
    const std::vector<std::pair<size_t, size_t>>& solidHighlightRanges) {
    if (!context || !compRange || inputAttrAtom == TF_INVALID_GUIDATOM) {
        return;
    }
    ITfProperty* attrProp = nullptr;
    if (FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &attrProp)) || !attrProp) {
        return;
    }

    // Dotted underline across entire composing buffer.
    VARIANT varInput;
    VariantInit(&varInput);
    varInput.vt = VT_I4;
    varInput.lVal = static_cast<LONG>(inputAttrAtom);
    attrProp->SetValue(ec, compRange, &varInput);

    // Solid underline over active target clause or reading syllable, halted at compRange end.
    if (targetAttrAtom != TF_INVALID_GUIDATOM) {
        VARIANT varTarget;
        VariantInit(&varTarget);
        varTarget.vt = VT_I4;
        varTarget.lVal = static_cast<LONG>(targetAttrAtom);

        TF_HALTCOND haltEnd = {};
        haltEnd.pHaltRange = compRange;
        haltEnd.aHaltPos = TF_ANCHOR_END;
        haltEnd.dwFlags = 0;

        for (const auto& span : solidHighlightRanges) {
            if (span.second == 0) continue;
            ITfRange* sub = nullptr;
            if (SUCCEEDED(compRange->Clone(&sub)) && sub) {
                sub->Collapse(ec, TF_ANCHOR_START);
                LONG shiftedStart = 0;
                sub->ShiftStart(ec, static_cast<LONG>(span.first), &shiftedStart, &haltEnd);
                LONG shiftedEnd = 0;
                sub->ShiftEnd(ec, static_cast<LONG>(span.second), &shiftedEnd, &haltEnd);
                if (shiftedEnd > 0) {
                    attrProp->SetValue(ec, sub, &varTarget);
                }
                sub->Release();
            }
        }
    }

    attrProp->Release();
}

void KeyKeyTextService::applyDisplayAttributes(TfEditCookie ec,
                                               ITfContext* context,
                                               ITfRange* compRange,
                                               const KeyKeyStepResult& result) {
    ApplyDisplayAttributesToRange(
        ec, context, compRange, m_inputAttrAtom, m_targetAttrAtom, result.solidHighlightRanges);
}

void KeyKeyTextService::clearDisplayAttributes(TfEditCookie ec, ITfContext* context, ITfRange* range) {
    if (!context || !range) {
        return;
    }
    ITfProperty* attrProp = nullptr;
    if (SUCCEEDED(context->GetProperty(GUID_PROP_ATTRIBUTE, &attrProp)) && attrProp) {
        attrProp->Clear(ec, range);
        attrProp->Release();
    }
}

void KeyKeyTextService::ensureUIElementCreated() {
    if (!m_uiElement) {
        m_uiElement = new (std::nothrow) KeyKeyCandidateUIElement();
        if (m_uiElement) {
            m_uiElement->setShowCallback([this](bool wantShow) {
                onUiElementShowChanged(wantShow);
            });
            m_uiElement->setBehaviorCallbacks(
                [this](UINT globalIndex) {
                    if (!m_session || !m_session->isCandidateVisible()) return;
                    ITfContext* ctx = getFocusedContext();
                    KeyKeyStepResult res = m_session->highlightCandidateAtGlobalIndex(static_cast<size_t>(globalIndex));
                    applyStepResult(ctx, res, true);
                    if (ctx) ctx->Release();
                },
                [this]() {
                    if (!m_session || !m_session->isCandidateVisible()) return;
                    ITfContext* ctx = getFocusedContext();
                    KeyKeyStepResult res = m_session->selectCandidateAtPageIndex(
                        m_lastCandidateWindowData.highlightedIndex);
                    applyStepResult(ctx, res, true);
                    if (ctx) ctx->Release();
                },
                [this]() {
                    if (!m_session || !m_session->isCandidateVisible()) return;
                    ITfContext* ctx = getFocusedContext();
                    KeyKeyStepResult res = m_session->cancelCandidates();
                    applyStepResult(ctx, res, true);
                    if (ctx) ctx->Release();
                });
        }
    }
}

void KeyKeyTextService::onUiElementShowChanged(bool wantShow) {
    m_hostWantsUiElementWindow = wantShow;
    bool actuallyShown = false;
    if (!wantShow) {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
    } else if (m_candidateSessionActive &&
               !m_lastCandidateWindowData.candidates.empty() &&
               shouldShowOwnCandidatePopup() &&
               !m_hasThreadFocusLoss) {
        RECT anchor = (m_usingFloatingInputBuffer && m_inputBufferWindow.isVisible())
            ? m_inputBufferWindow.cursorAnchorRect()
            : (m_hasValidCaretRect ? m_lastCaretRect : fallbackCaretRect());
        if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
            m_candidateWindow.hide();
            actuallyShown = m_uiHostClient.sendUpdateCandidate(
                m_lastCandidateWindowData, anchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
            m_remoteCandidateVisible = actuallyShown;
        } else if (ensureCandidateWindow()) {
            if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
                m_candidateWindow.hide();
                actuallyShown = m_uiHostClient.sendUpdateCandidate(
                    m_lastCandidateWindowData, anchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
                m_remoteCandidateVisible = actuallyShown;
            } else {
                m_candidateWindow.updateAndShow(m_lastCandidateWindowData, anchor);
                if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
                    m_candidateWindow.hide();
                    actuallyShown = m_uiHostClient.sendUpdateCandidate(
                        m_lastCandidateWindowData, anchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
                    m_remoteCandidateVisible = actuallyShown;
                } else {
                    actuallyShown = true;
                }
            }
        }
    } else {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
    }
    if (m_uiElement) {
        m_uiElement->setShownState(actuallyShown);
    }
}

bool KeyKeyTextService::ensureCandidateWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    const bool hadHwnd = (m_candidateWindow.hwnd() && IsWindow(m_candidateWindow.hwnd()));
    if (!m_candidateWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd())) {
        return false;
    }
    if (hadHwnd) {
        return true;
    }
    m_candidateWindow.setCallbacks(
        [this](size_t pageLocalIdx) {
            if (!m_session) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->selectCandidateAtPageIndex(pageLocalIdx);
            applyStepResult(ctx, res, true);
            ctx->Release();
        },
        [this](bool nextPage) {
            if (!m_session) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->changeCandidatePage(nextPage);
            applyStepResult(ctx, res, true);
            ctx->Release();
        });
    return true;
}

bool KeyKeyTextService::ensureInputBufferWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    return m_inputBufferWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd());
}

bool KeyKeyTextService::ensurePunctuationKeyboardWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    const bool hadHwnd = (m_punctuationKeyboardWindow.hwnd() && IsWindow(m_punctuationKeyboardWindow.hwnd()));
    if (!m_punctuationKeyboardWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd())) {
        return false;
    }
    if (hadHwnd) {
        return true;
    }
    m_punctuationKeyboardWindow.setOnSymbolSelected([this](const std::wstring& sym) {
        syncFloatingBar(false, false);
        if (!m_session) return;
        ITfContext* ctx = getFocusedContext();
        if (!ctx) return;
        KeyKeyStepResult res = m_session->commitDirectText(sym);
        applyStepResult(ctx, res, true);
        ctx->Release();
    });
    m_punctuationKeyboardWindow.setOnCloseRequested([this]() {
        syncFloatingBar(false, false);
    });
    return true;
}

bool KeyKeyTextService::ensureNotifyWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    return m_notifyWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd());
}

bool KeyKeyTextService::ensureToolTipWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    return m_toolTipWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd());
}

bool KeyKeyTextService::ensureSymbolWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    const bool hadHwnd = (m_symbolWindow.hwnd() && IsWindow(m_symbolWindow.hwnd()));
    if (!m_symbolWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd())) {
        return false;
    }
    if (hadHwnd) {
        return true;
    }
    m_symbolWindow.setOnSymbolSelected([this](const std::wstring& sym) {
        m_symbolKeyboardNavActive = false;
        if (!m_session) return;
        ITfContext* ctx = getFocusedContext();
        if (!ctx) return;
        KeyKeyStepResult res = m_session->commitDirectText(sym);
        applyStepResult(ctx, res, true);
        ctx->Release();
    });
    m_symbolWindow.setOnCategoryChanged([this](size_t categoryIndex) {
        persistLoaderPlistKey("LastSymbolTablePage", std::to_string(categoryIndex));
    });
    m_symbolWindow.setOnEditSnippets([this]() {
        launchPreferencesApp(L"/snippets");
    });
    m_symbolWindow.setOnCloseRequested([this]() {
        m_symbolWindowWanted = false;
        m_symbolKeyboardNavActive = false;
        syncFloatingBar(false, false);
    });
    m_symbolWindow.setDropdownMenuRunner([this](HMENU hMenu, POINT screenAnchor) -> UINT {
        return showPopupMenuFromSymbolWindow(hMenu, screenAnchor);
    });
    return true;
}

bool KeyKeyTextService::ensureFloatingBarWindow() {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    const bool hadHwnd = (m_floatingBarWindow.hwnd() && IsWindow(m_floatingBarWindow.hwnd()));
    if (!m_floatingBarWindow.ensureCreated(g_hInstance, resolveActiveOwnerHwnd())) {
        return false;
    }
    if (hadHwnd) {
        return true;
    }
    FloatingBarCallbacks fbCallbacks;
    fbCallbacks.onInputMethodClick = [this](POINT anchor, bool openAbove) {
        if (isSecureMode()) return;
        HMENU hMenu = BuildKeyKeyInputMethodPopupMenu(capturePopupMenuSnapshot());
        showPopupMenuFromFloatingBar(hMenu, anchor, openAbove);
    };
    fbCallbacks.onChiEngClick = [this]() {
        toggleAlphanumericFromLangBar();
    };
    fbCallbacks.onWidthClick = [this]() {
        toggleFullWidthFromLangBar();
    };
    fbCallbacks.onTradSimpClick = [this]() {
        toggleSimplifiedFromLangBar();
    };
    fbCallbacks.onSymbolsClick = [this](RECT barRect) {
        toggleSymbolWindow(&barRect, false);
    };
    fbCallbacks.onPunctKeyboardClick = [this]() {
        openPunctuationKeyboardFromLangBar();
    };
    fbCallbacks.onSettingsClick = [this](POINT anchor, bool openAbove) {
        if (isSecureMode()) return;
        HMENU hMenu = BuildKeyKeyWin32PopupMenu(capturePopupMenuSnapshot(), true, false);
        showPopupMenuFromFloatingBar(hMenu, anchor, openAbove);
    };
    fbCallbacks.onRightClick = [this](POINT anchor, bool openAbove) {
        if (isSecureMode()) return;
        HMENU hMenu = BuildKeyKeyWin32PopupMenu(capturePopupMenuSnapshot(), true, false);
        showPopupMenuFromFloatingBar(hMenu, anchor, openAbove);
    };
    fbCallbacks.onToggleMiniMode = [this]() {
        toggleFloatingBarMiniModeFromUi();
    };
    fbCallbacks.onDraggingDelta = [this](int dx, int dy) {
        if (m_symbolWindow.isVisible() && m_symbolWindow.isDockedToBar()) {
            m_symbolWindow.moveByDelta(dx, dy);
        }
    };
    fbCallbacks.onPositionChanged = [this](int x, int y) {
        persistFloatingBarPosition(x, y);
    };
    m_floatingBarWindow.setCallbacks(std::move(fbCallbacks));
    return true;
}

void KeyKeyTextService::updateInputBufferPresentation(const KeyKeyStepResult& result, const RECT& caretRect) {
    if (!m_usingFloatingInputBuffer ||
        result.composingText.empty() ||
        m_hasThreadFocusLoss ||
        IsSecureMode(m_activateFlags) ||
        IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        m_inputBufferWindow.hide();
        if (m_remoteInputBufferVisible) {
            m_uiHostClient.sendHideInputBuffer();
            m_remoteInputBufferVisible = false;
        }
        m_lastInputBufferData = {};
        return;
    }
    InputBufferWindowData buf;
    buf.composingText = result.composingText;
    buf.cursorIndex = result.cursorIndex;
    buf.readingRangeUtf16 = result.readingRangeUtf16;
    buf.solidHighlightRanges = result.solidHighlightRanges;
    if (m_runtime) {
        auto appearance = m_runtime->appearanceSettings();
        buf.fontSizePt = appearance.candidateFontSize;
        buf.themeMode = appearance.themeMode;
    }
    m_lastInputBufferData = buf;
    if (shouldDelegateToUiHost(m_inputBufferWindow.hwnd())) {
        m_inputBufferWindow.hide();
        m_remoteInputBufferVisible = m_uiHostClient.sendUpdateInputBuffer(buf, caretRect);
        return;
    }
    if (!ensureInputBufferWindow()) {
        m_inputBufferWindow.hide();
        m_lastInputBufferData = {};
        return;
    }
    if (shouldDelegateToUiHost(m_inputBufferWindow.hwnd())) {
        m_inputBufferWindow.hide();
        m_remoteInputBufferVisible = m_uiHostClient.sendUpdateInputBuffer(buf, caretRect);
        return;
    }
    m_inputBufferWindow.updateAndShow(buf, caretRect);
    if (shouldDelegateToUiHost(m_inputBufferWindow.hwnd())) {
        m_inputBufferWindow.hide();
        m_remoteInputBufferVisible = m_uiHostClient.sendUpdateInputBuffer(buf, caretRect);
    }
}

void KeyKeyTextService::updateCandidatePresentation(const KeyKeyStepResult& result, const RECT& caretRect) {
    updateInputBufferPresentation(result, caretRect);

    if (!result.candidateVisible || result.candidates.empty() || m_hasThreadFocusLoss) {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
        endUIElementIfNeeded();
        return;
    }

    RECT effectiveAnchor = (m_usingFloatingInputBuffer && m_inputBufferWindow.isVisible())
        ? m_inputBufferWindow.cursorAnchorRect()
        : caretRect;

    CandidateWindowData data;
    data.candidates = result.candidates;
    data.selectionKeys = result.selectionKeys;
    data.highlightedIndex = result.highlightedCandidateIndex;
    data.currentPage = result.currentPage;
    data.pageCount = result.pageCount;
    data.horizontal = result.candidateHorizontal;
    data.inControl = result.candidateInControl;
    data.headerText = result.candidateHeader;
    data.candidateAnnotations = result.candidateAnnotations;
    if (m_runtime) {
        auto appearance = m_runtime->appearanceSettings();
        data.fontSizePt = appearance.candidateFontSize;
        data.themeMode = appearance.themeMode;
        data.highlightColor = appearance.highlightColor;
        data.backgroundColor = appearance.backgroundColor;
        data.textColor = appearance.textColor;
    }
    m_lastCandidateWindowData = data;

    // Negotiate UIElement visibility with TSF host (supports fullscreen UILess games).
    ensureUIElementCreated();
    if (m_uiElement) {
        ITfDocumentMgr* docMgr = nullptr;
        if (m_threadMgr) {
            m_threadMgr->GetFocus(&docMgr);
        }
        m_uiElement->setDocumentMgr(docMgr);
        if (docMgr) {
            docMgr->Release();
        }
        m_uiElement->updateCandidates(
            result.allCandidates,
            static_cast<UINT>(result.currentPage),
            static_cast<UINT>(result.candidatesPerPage),
            static_cast<UINT>(result.highlightedCandidateIndex));

        if (!m_candidateSessionActive) {
            m_candidateSessionActive = true;
            m_hostWantsUiElementWindow = true;
            m_uiElement->setShownState(true);
            if (m_threadMgr) {
                ITfUIElementMgr* uiMgr = nullptr;
                if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfUIElementMgr, reinterpret_cast<void**>(&uiMgr))) && uiMgr) {
                    BOOL showWindow = TRUE;
                    if (SUCCEEDED(uiMgr->BeginUIElement(static_cast<ITfUIElement*>(m_uiElement), &showWindow, &m_uiElementId))) {
                        m_uiElementActive = true;
                        BOOL elemShown = TRUE;
                        m_uiElement->IsShown(&elemShown);
                        m_hostWantsUiElementWindow = (showWindow != FALSE) && (elemShown != FALSE);
                        if (!m_hostWantsUiElementWindow) {
                            KeyKeyTsfDiagLog(
                                L"UIElement",
                                L"host suppressed own CandidateWindow (showWindow=%d, elemShown=%d)",
                                showWindow != FALSE ? 1 : 0,
                                elemShown != FALSE ? 1 : 0);
                        }
                    }
                    uiMgr->Release();
                }
            }
            const bool showOwnPopupInit = shouldShowOwnCandidatePopup();
            m_uiElement->setShownState(showOwnPopupInit);
        } else if (m_uiElementActive && m_threadMgr) {
            ITfUIElementMgr* uiMgr = nullptr;
            if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfUIElementMgr, reinterpret_cast<void**>(&uiMgr))) && uiMgr) {
                uiMgr->UpdateUIElement(m_uiElementId);
                uiMgr->Release();
            }
        }
    }

    const bool showOwnPopup = shouldShowOwnCandidatePopup();
    if (m_uiElement) {
        m_uiElement->setShownState(showOwnPopup);
    }
    if (showOwnPopup) {
        if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
            m_candidateWindow.hide();
            m_remoteCandidateVisible = m_uiHostClient.sendUpdateCandidate(
                m_lastCandidateWindowData, effectiveAnchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
        } else if (ensureCandidateWindow()) {
            if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
                m_candidateWindow.hide();
                m_remoteCandidateVisible = m_uiHostClient.sendUpdateCandidate(
                    m_lastCandidateWindowData, effectiveAnchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
            } else {
                m_candidateWindow.updateAndShow(m_lastCandidateWindowData, effectiveAnchor);
                if (shouldDelegateToUiHost(m_candidateWindow.hwnd())) {
                    m_candidateWindow.hide();
                    m_remoteCandidateVisible = m_uiHostClient.sendUpdateCandidate(
                        m_lastCandidateWindowData, effectiveAnchor, m_usingFloatingInputBuffer && m_remoteInputBufferVisible);
                }
            }
        }
    } else {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
    }
}

void KeyKeyTextService::toggleSymbolWindow(const RECT* explicitAnchor, bool activateKeyboardNav) {
    if (!isSymbolPickerAvailable()) {
        return;
    }
    if (isSymbolWindowVisibleEffective()) {
        m_symbolWindow.hide();
        if (m_remoteSymbolWindowVisible) {
            m_uiHostClient.sendHideSymbolWindow();
            m_remoteSymbolWindowVisible = false;
        }
        m_symbolWindowWanted = false;
        m_symbolKeyboardNavActive = false;
        syncFloatingBar(false, false);
        return;
    }
    dismissToolTipWindow();
    if (m_session && m_session->dismissAssociatedPhrasesIfAny()) {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
        endUIElementIfNeeded();
    }
    if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
        syncDynamicPreservedKeys();
    }
    RECT anchor = fallbackCaretRect();
    if (explicitAnchor) {
        anchor = *explicitAnchor;
    } else if (m_floatingBarWindow.hwnd() && m_floatingBarWindow.isVisible()) {
        RECT barRc = {};
        if (GetWindowRect(m_floatingBarWindow.hwnd(), &barRc)) {
            anchor = barRc;
        }
    }
    auto app = m_runtime->appearanceSettings();
    auto cats = m_runtime->symbolCategories();
    if (shouldDelegateToUiHost(m_symbolWindow.hwnd())) {
        m_symbolWindow.hide();
        m_remoteSymbolCategories = std::move(cats);
        if (m_uiHostClient.sendShowSymbolWindow(
                m_remoteSymbolCategories, anchor, explicitAnchor == nullptr && m_remoteFloatingBarVisible,
                app.themeMode, app.uiLanguage, app.lastSymbolTablePage)) {
            m_remoteSymbolWindowVisible = true;
            m_symbolWindowWanted = true;
            m_symbolKeyboardNavActive = activateKeyboardNav;
            syncFloatingBar(false, false);
        }
        return;
    }
    if (!ensureSymbolWindow()) {
        return;
    }
    if (shouldDelegateToUiHost(m_symbolWindow.hwnd())) {
        m_symbolWindow.hide();
        m_remoteSymbolCategories = std::move(cats);
        if (m_uiHostClient.sendShowSymbolWindow(
                m_remoteSymbolCategories, anchor, explicitAnchor == nullptr && m_remoteFloatingBarVisible,
                app.themeMode, app.uiLanguage, app.lastSymbolTablePage)) {
            m_remoteSymbolWindowVisible = true;
            m_symbolWindowWanted = true;
            m_symbolKeyboardNavActive = activateKeyboardNav;
            syncFloatingBar(false, false);
        }
        return;
    }
    m_symbolWindowWanted = true;
    m_symbolKeyboardNavActive = activateKeyboardNav;
    m_symbolWindow.show(cats, anchor, app.themeMode, app.uiLanguage, app.lastSymbolTablePage);
    if (shouldDelegateToUiHost(m_symbolWindow.hwnd())) {
        m_symbolWindow.hide();
        m_remoteSymbolCategories = std::move(cats);
        m_remoteSymbolWindowVisible = m_uiHostClient.sendShowSymbolWindow(
            m_remoteSymbolCategories, anchor, explicitAnchor == nullptr && m_remoteFloatingBarVisible,
            app.themeMode, app.uiLanguage, app.lastSymbolTablePage);
    }
    syncFloatingBar(false, false);
}

void KeyKeyTextService::togglePunctuationKeyboard(const RECT& caretRect) {
    if (!isPunctuationKeyboardAvailable()) {
        return;
    }
    if (isPunctuationKeyboardVisibleEffective()) {
        m_punctuationKeyboardWindow.hide();
        if (m_remotePunctKeyboardVisible) {
            m_uiHostClient.sendHidePunctKeyboard();
            m_remotePunctKeyboardVisible = false;
        }
        syncFloatingBar(false, false);
        return;
    }
    dismissToolTipWindow();
    if (m_session && m_session->dismissAssociatedPhrasesIfAny()) {
        m_candidateWindow.hide();
        if (m_remoteCandidateVisible) {
            m_uiHostClient.sendHideCandidate();
            m_remoteCandidateVisible = false;
        }
        endUIElementIfNeeded();
    }
    auto app = m_runtime->appearanceSettings();
    if (shouldDelegateToUiHost(m_punctuationKeyboardWindow.hwnd())) {
        m_punctuationKeyboardWindow.hide();
        m_remotePunctKeyboardVisible = m_uiHostClient.sendShowPunctKeyboard(
            caretRect, app.keyboardFollowCursor, app.themeMode, app.uiLanguage);
        syncFloatingBar(false, false);
        return;
    }
    if (!ensurePunctuationKeyboardWindow()) {
        return;
    }
    if (shouldDelegateToUiHost(m_punctuationKeyboardWindow.hwnd())) {
        m_punctuationKeyboardWindow.hide();
        m_remotePunctKeyboardVisible = m_uiHostClient.sendShowPunctKeyboard(
            caretRect, app.keyboardFollowCursor, app.themeMode, app.uiLanguage);
        syncFloatingBar(false, false);
        return;
    }
    m_punctuationKeyboardWindow.show(caretRect, app.keyboardFollowCursor, app.themeMode, app.uiLanguage);
    if (shouldDelegateToUiHost(m_punctuationKeyboardWindow.hwnd())) {
        m_punctuationKeyboardWindow.hide();
        m_remotePunctKeyboardVisible = m_uiHostClient.sendShowPunctKeyboard(
            caretRect, app.keyboardFollowCursor, app.themeMode, app.uiLanguage);
    }
    syncFloatingBar(false, false);
}

void KeyKeyTextService::endUIElementIfNeeded() {
    if (m_uiElementActive && m_threadMgr && m_uiElementId != TF_INVALID_UIELEMENTID) {
        ITfUIElementMgr* uiMgr = nullptr;
        if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfUIElementMgr, reinterpret_cast<void**>(&uiMgr))) && uiMgr) {
            uiMgr->EndUIElement(m_uiElementId);
            uiMgr->Release();
        }
    }
    m_uiElementActive = false;
    m_candidateSessionActive = false;
    m_uiElementId = TF_INVALID_UIELEMENTID;
    m_hostWantsUiElementWindow = true;
    m_lastCandidateWindowData = {};
    if (m_uiElement) {
        m_uiElement->setShownState(false);
    }
}

// ---------------------------------------------------------------------------
// ITfDisplayAttributeProvider
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) {
        return E_INVALIDARG;
    }
    *ppEnum = new (std::nothrow) KeyKeyEnumDisplayAttributeInfo();
    return (*ppEnum != nullptr) ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyTextService::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) {
    if (!ppInfo) {
        return E_INVALIDARG;
    }
    *ppInfo = nullptr;
    if (IsEqualGUID(guid, GUID_KeyKeyDisplayAttrInput)) {
        *ppInfo = new (std::nothrow) KeyKeyDisplayAttributeInfo(
            GUID_KeyKeyDisplayAttrInput,
            L"KeyKey Composing Input",
            KeyKeyDisplayAttributeInfo::InputDefaultAttribute());
        return (*ppInfo != nullptr) ? S_OK : E_OUTOFMEMORY;
    }
    if (IsEqualGUID(guid, GUID_KeyKeyDisplayAttrTarget)) {
        *ppInfo = new (std::nothrow) KeyKeyDisplayAttributeInfo(
            GUID_KeyKeyDisplayAttrTarget,
            L"KeyKey Active Target Clause",
            KeyKeyDisplayAttributeInfo::TargetDefaultAttribute());
        return (*ppInfo != nullptr) ? S_OK : E_OUTOFMEMORY;
    }
    return E_INVALIDARG;
}

// ---------------------------------------------------------------------------
// ITfFnConfigure
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::GetDisplayName(BSTR* pbstrName) {
    if (!pbstrName) {
        return E_INVALIDARG;
    }
    std::string lang = uiLanguage();
    const wchar_t* displayName = L"KeyKey \u504F\u597D\u8A2D\u5B9A";
    if (KeyKeyEngineRuntime::IsEnglishUiLocaleTag(lang)) {
        displayName = L"KeyKey Preferences";
    } else if (KeyKeyEngineRuntime::IsSimplifiedChineseUiLocaleTag(lang)) {
        displayName = L"KeyKey \u504F\u597D\u8BBE\u7F6E";
    }
    *pbstrName = SysAllocString(displayName);
    return *pbstrName ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyTextService::Show(HWND /*hwndParent*/, LANGID /*langid*/, REFGUID /*rguidProfile*/) {
    return launchPreferencesApp(L"");
}

// ---------------------------------------------------------------------------
// LangBar Helpers
// ---------------------------------------------------------------------------

std::wstring KeyKeyTextService::currentModeBadgeGlyph() const {
    if (m_session && m_session->isAlphanumericMode()) {
        return L"\u82F1";
    }
    if (!m_runtime) {
        return L"\u7CB5";
    }
    std::string im = m_runtime->primaryInputMethod();
    if (im == "SmartCantonese") {
        return L"\u7CB5";
    }
    if (im == "BlendedMixed") {
        return L"\u6DF7";
    }
    if (im == "Generic-Relaxhk-cin") {
        return L"\u9B06";
    }
    if (im == "Generic-NewYale-cin") {
        return L"\u8036";
    }
    if (im.find("simplex") != std::string::npos) {
        return L"\u901F";
    }
    if (im.find("stroke5") != std::string::npos) {
        return L"\u7B46";
    }
    if (im == "HanyuPinyin") {
        return L"\u62FC";
    }
    if (im.find("cj") != std::string::npos) {
        return L"\u5009";
    }
    if (im.find("Mandarin") != std::string::npos) {
        return L"\u6CE8";
    }
    std::wstring locName = m_runtime->primaryInputMethodLocalizedName();
    for (wchar_t ch : locName) {
        if ((ch >= 0x3400 && ch <= 0x9FFF) || (ch >= 0xF900 && ch <= 0xFAFF)) {
            return std::wstring(1, ch);
        }
    }
    return L"\u4E2D";
}

std::wstring KeyKeyTextService::currentModeTooltip() const {
    std::wstring name = m_runtime ? m_runtime->primaryInputMethodLocalizedName() : L"KeyKey";
    if (m_session && m_session->isAlphanumericMode()) {
        std::string lang = uiLanguage();
        if (KeyKeyEngineRuntime::IsEnglishUiLocaleTag(lang)) {
            return L"KeyKey - English Mode";
        }
        return L"KeyKey - \u82F1\u6587\u6A21\u5F0F";
    }
    return L"KeyKey - " + name;
}

std::vector<KeyKeyInputMethodInfo> KeyKeyTextService::availableInputMethods() const {
    if (m_runtime && !(m_session && (m_session->isComposing() || m_session->isCandidateVisible()))) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
    }
    return m_runtime ? m_runtime->availableInputMethods() : std::vector<KeyKeyInputMethodInfo>{};
}

std::string KeyKeyTextService::primaryInputMethod() const {
    return m_runtime ? m_runtime->primaryInputMethod() : "";
}

std::string KeyKeyTextService::uiLanguage() const {
    return m_runtime ? m_runtime->appearanceSettings().uiLanguage : "zh-HK";
}

std::string KeyKeyTextService::chineseConverterToggleKey() const {
    if (!m_runtime) {
        return "";
    }
    return m_runtime->appearanceSettings().chineseConverterToggleKey;
}

bool KeyKeyTextService::isAlphanumericMode() const {
    return m_session && m_session->isAlphanumericMode();
}

bool KeyKeyTextService::isFullWidthMode() const {
    return m_session && m_session->isFullWidthMode();
}

bool KeyKeyTextService::isSimplifiedChineseEnabled() const {
    return m_runtime && m_runtime->isSimplifiedChineseEnabled();
}

bool KeyKeyTextService::isSymbolPickerAvailable() const {
    return !IsSecureMode(m_activateFlags) &&
           !IsNonImmersiveGameUiLessMode(m_activateFlags) &&
           m_runtime != nullptr &&
           m_threadMgr != nullptr &&
           (!m_symbolWindow.hwnd() || IsWindow(m_symbolWindow.hwnd()) != FALSE);
}

bool KeyKeyTextService::isPunctuationKeyboardAvailable() const {
    return !IsSecureMode(m_activateFlags) &&
           !IsNonImmersiveGameUiLessMode(m_activateFlags) &&
           m_runtime != nullptr &&
           m_threadMgr != nullptr &&
           (!m_punctuationKeyboardWindow.hwnd() || IsWindow(m_punctuationKeyboardWindow.hwnd()) != FALSE);
}

bool KeyKeyTextService::isCapsLockAlphanumericMode() const {
    return m_runtime && m_runtime->appearanceSettings().capsLockAlphanumeric;
}

bool KeyKeyTextService::isFloatingBarEnabled() const {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags)) {
        return false;
    }
    return !m_runtime || m_runtime->appearanceSettings().showFloatingBar;
}

bool KeyKeyTextService::isFloatingBarMiniMode() const {
    return m_runtime && m_runtime->appearanceSettings().floatingBarMiniMode;
}

FloatingBarState KeyKeyTextService::buildFloatingBarState() const {
    FloatingBarState st;
    st.imDisplayName = m_runtime ? m_runtime->primaryInputMethodLocalizedName() : L"KeyKey";
    st.badgeGlyph = currentModeBadgeGlyph();
    st.isAlphanumeric = isAlphanumericMode();
    st.isFullWidth = isFullWidthMode();
    st.isSimplified = isSimplifiedChineseEnabled();
    st.symbolAvailable = isSymbolPickerAvailable();
    st.symbolWindowOpen = isSymbolWindowVisibleEffective();
    st.punctKeyboardAvailable = isPunctuationKeyboardAvailable();
    st.punctKeyboardOpen = isPunctuationKeyboardVisibleEffective();
    st.hideChiEngButton = isCapsLockAlphanumericMode();
    if (m_runtime) {
        auto app = m_runtime->appearanceSettings();
        st.transparentStatusBar = app.transparentStatusBar;
        st.miniMode = app.floatingBarMiniMode;
        st.themeMode = app.themeMode;
        st.uiLanguage = app.uiLanguage;
    }
    return st;
}

void KeyKeyTextService::syncFloatingBar(bool allowShow, bool deferredForWinSpace, bool forceAsyncReveal) {
    if (IsSecureMode(m_activateFlags) || IsNonImmersiveGameUiLessMode(m_activateFlags) || m_hasThreadFocusLoss) {
        m_floatingBarWindow.hide();
        if (m_remoteFloatingBarVisible) {
            m_uiHostClient.sendHideFloatingBar();
            m_remoteFloatingBarVisible = false;
        }
        return;
    }
    if (!isFloatingBarEnabled()) {
        m_floatingBarWindow.hide();
        if (m_remoteFloatingBarVisible ||
            ((m_useRemoteUiHost || m_forceRemoteUiHostForTest) &&
             m_uiHostClient.callbackHwnd() && IsWindow(m_uiHostClient.callbackHwnd()))) {
            m_uiHostClient.sendHideFloatingBar();
            m_remoteFloatingBarVisible = false;
        }
        return;
    }
    const bool wasVisible = isFloatingBarVisibleEffective();
    if (!wasVisible && !allowShow) {
        return;
    }
    auto app = m_runtime ? m_runtime->appearanceSettings() : KeyKeyAppearanceSettings{};
    FloatingBarState st = buildFloatingBarState();
    if (shouldDelegateToUiHost(m_floatingBarWindow.hwnd())) {
        m_floatingBarWindow.hide();
        const bool updateOnly = m_remoteFloatingBarVisible && !allowShow;
        if (forceAsyncReveal && !m_remoteFloatingBarVisible) {
            return;
        }
        if (!updateOnly && deferredForWinSpace && !IsCurrentProcessInputForeground()) {
            return;
        }
        if (m_uiHostClient.sendShowFloatingBar(
                st, app.floatingBarPosX, app.floatingBarPosY, updateOnly, buildMenuSnapshotForUiHost())) {
            m_remoteFloatingBarVisible = true;
        }
        return;
    }
    if (!ensureFloatingBarWindow()) {
        return;
    }
    if (shouldDelegateToUiHost(m_floatingBarWindow.hwnd())) {
        m_floatingBarWindow.hide();
        const bool updateOnly = m_remoteFloatingBarVisible && !allowShow;
        if (forceAsyncReveal && !m_remoteFloatingBarVisible) {
            return;
        }
        if (!updateOnly && deferredForWinSpace && !IsCurrentProcessInputForeground()) {
            return;
        }
        if (m_uiHostClient.sendShowFloatingBar(
                st, app.floatingBarPosX, app.floatingBarPosY, updateOnly, buildMenuSnapshotForUiHost())) {
            m_remoteFloatingBarVisible = true;
        }
        return;
    }
    if (m_floatingBarWindow.isVisible()) {
        m_floatingBarWindow.updateState(st, app.floatingBarPosX, app.floatingBarPosY);
    } else if (wasVisible) {
        // Re-show immediately when owner/band rebind recreated the floating bar HWND while visible.
        m_floatingBarWindow.show(st, app.floatingBarPosX, app.floatingBarPosY);
    } else if (allowShow) {
        if (forceAsyncReveal) {
            m_floatingBarWindow.scheduleDeferredShow(st, app.floatingBarPosX, app.floatingBarPosY, 16);
        } else if (deferredForWinSpace) {
            m_floatingBarWindow.scheduleShowWhenForeground(st, app.floatingBarPosX, app.floatingBarPosY);
        } else {
            m_floatingBarWindow.show(st, app.floatingBarPosX, app.floatingBarPosY);
        }
    }
    if (!forceAsyncReveal && shouldDelegateToUiHost(m_floatingBarWindow.hwnd())) {
        m_floatingBarWindow.hide();
        if (m_uiHostClient.sendShowFloatingBar(
                st, app.floatingBarPosX, app.floatingBarPosY, false, buildMenuSnapshotForUiHost())) {
            m_remoteFloatingBarVisible = true;
        }
    }
}

void KeyKeyTextService::persistLoaderPlistKey(const std::string& key, const std::string& value) {
    if (!m_runtime) {
        return;
    }
    std::wstring plistPath = m_runtime->userDirectory() + L"\\com.keykeywin.KeyKey.plist";
    KeyKeyPlistWriter writer(KeyKeyEngineRuntime::WideToUtf8(plistPath), true);
    writer.setString(key, value);
    if (writer.write()) {
        KeyKeyEngineRuntime::SignalConfigReloadForUserDir(m_runtime->userDirectory());
        m_runtime->checkAndReloadConfigIfNeeded(true);
    }
}

void KeyKeyTextService::persistFloatingBarPosition(int x, int y) {
    if (!m_runtime) {
        return;
    }
    const std::wstring plistPath = m_runtime->userDirectory() + L"\\com.keykeywin.KeyKey.plist";
    KeyKeyPlistWriter writer(KeyKeyEngineRuntime::WideToUtf8(plistPath), true);
    auto tryParsePersistedCoord = [](const std::string& raw, int& outVal) -> bool {
        if (raw.empty()) {
            return false;
        }
        char* endPtr = nullptr;
        errno = 0;
        long val = std::strtol(raw.c_str(), &endPtr, 10);
        if (errno != 0 || endPtr == raw.c_str() || *endPtr != '\0' ||
            val < INT_MIN || val > INT_MAX) {
            return false;
        }
        outVal = static_cast<int>(val);
        return true;
    };
    int persistedX = 0;
    int persistedY = 0;
    if (tryParsePersistedCoord(writer.getString("FloatingBarPosX"), persistedX) &&
        tryParsePersistedCoord(writer.getString("FloatingBarPosY"), persistedY) &&
        persistedX == x && persistedY == y) {
        m_runtime->checkAndReloadConfigIfNeeded(false);
        return;
    }
    writer.setString("FloatingBarPosX", std::to_string(x));
    writer.setString("FloatingBarPosY", std::to_string(y));
    if (writer.write()) {
        KeyKeyEngineRuntime::SignalConfigReloadForUserDir(m_runtime->userDirectory());
        m_runtime->checkAndReloadConfigIfNeeded(true);
    }
}

void KeyKeyTextService::toggleFloatingBarVisibilityFromUi() {
    const bool nextShow = !isFloatingBarEnabled();
    persistLoaderPlistKey("ShouldShowFloatingBar", nextShow ? "true" : "false");
    if (nextShow) {
        syncFloatingBar(true, false);
    } else {
        m_floatingBarWindow.hide();
        if (m_remoteFloatingBarVisible ||
            ((m_useRemoteUiHost || m_forceRemoteUiHostForTest) &&
             m_uiHostClient.callbackHwnd() && IsWindow(m_uiHostClient.callbackHwnd()))) {
            m_uiHostClient.sendHideFloatingBar();
            m_remoteFloatingBarVisible = false;
        }
    }
    if (m_langBarButton) {
        m_langBarButton->notifyUpdate();
    }
}

void KeyKeyTextService::toggleFloatingBarMiniModeFromUi() {
    const bool nextMini = !isFloatingBarMiniMode();
    persistLoaderPlistKey("FloatingBarMiniMode", nextMini ? "true" : "false");
    syncFloatingBar(false, false);
}

void KeyKeyTextService::showPopupMenuFromFloatingBar(HMENU hMenu, POINT screenAnchor, bool openAbove) {
    if (!hMenu) {
        return;
    }
    if (isSecureMode() || !m_threadMgr) {
        DestroyMenu(hMenu);
        return;
    }
    struct PopupGuard {
        FloatingBarWindow& bar;
        KeyKeyTextService* svc;
        PopupGuard(FloatingBarWindow& b, KeyKeyTextService* s) : bar(b), svc(s) {
            bar.setInPopupMenu(true);
            svc->AddRef();
        }
        ~PopupGuard() {
            bar.setInPopupMenu(false);
            svc->Release();
        }
    } guard(m_floatingBarWindow, this);

    HINSTANCE hInst = g_hInstance ? g_hInstance : GetModuleHandleW(nullptr);
    UINT flags = (openAbove ? TPM_BOTTOMALIGN : TPM_TOPALIGN) |
                 TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY;
    UINT cmd = RunKeyKeyModalPopupMenu(
        hInst, hMenu, flags, screenAnchor, true, &IsKeyKeyPreferencesLaunchMenuId, resolveActiveOwnerHwnd());

    if (m_hasThreadFocusLoss && IsCurrentThreadInputForeground()) {
        m_hasThreadFocusLoss = false;
    }
    if (cmd != 0 && m_threadMgr && m_isProfileActive) {
        executePopupMenuCommand(cmd);
    }
    if (m_hasThreadFocusLoss && !IsCurrentThreadInputForeground()) {
        m_floatingBarWindow.hide();
        m_symbolWindow.hide();
    }
}

UINT KeyKeyTextService::showPopupMenuFromSymbolWindow(HMENU hMenu, POINT screenAnchor) {
    if (!hMenu) {
        return 0;
    }
    if (isSecureMode() || !m_threadMgr) {
        DestroyMenu(hMenu);
        return 0;
    }
    struct SymbolMenuGuard {
        SymbolWindow& sym;
        FloatingBarWindow& bar;
        KeyKeyTextService* svc;
        SymbolMenuGuard(SymbolWindow& sw, FloatingBarWindow& fb, KeyKeyTextService* s)
            : sym(sw), bar(fb), svc(s) {
            sym.setInDropdownMenu(true);
            bar.setInPopupMenu(true);
            svc->AddRef();
        }
        ~SymbolMenuGuard() {
            sym.setInDropdownMenu(false);
            bar.setInPopupMenu(false);
            svc->Release();
        }
    } guard(m_symbolWindow, m_floatingBarWindow, this);

    HINSTANCE hInst = g_hInstance ? g_hInstance : GetModuleHandleW(nullptr);
    UINT cmd = RunKeyKeyModalPopupMenu(
        hInst,
        hMenu,
        TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTBUTTON,
        screenAnchor,
        true,
        nullptr,
        resolveActiveOwnerHwnd());

    if (IsCurrentThreadInputForeground()) {
        m_hasThreadFocusLoss = false;
        if (m_hasExplicitFocusLoss && m_threadMgr) {
            ITfDocumentMgr* focusedDoc = nullptr;
            if (SUCCEEDED(m_threadMgr->GetFocus(&focusedDoc)) && focusedDoc) {
                m_hasExplicitFocusLoss = false;
                if (!m_activeContext) {
                    ITfContext* restoredCtx = nullptr;
                    if (SUCCEEDED(focusedDoc->GetTop(&restoredCtx)) && restoredCtx) {
                        m_activeContext = restoredCtx;
                        adviseTextLayoutSink(m_activeContext);
                    }
                }
                focusedDoc->Release();
            }
        }
    } else if (m_hasThreadFocusLoss || m_hasExplicitFocusLoss) {
        m_floatingBarWindow.hide();
        m_symbolWindow.hide();
        return 0;
    }
    return (m_threadMgr && m_isProfileActive) ? cmd : 0;
}

void KeyKeyTextService::toggleAlphanumericFromLangBar() {
    if (!m_session) return;
    dismissToolTipWindow();
    ITfContext* ctx = m_compositionContext;
    if (ctx) {
        ctx->AddRef();
    } else {
        ctx = getFocusedContext();
    }
    KeyKeyStepResult res = m_session->toggleAlphanumericModeWithToast();
    applyStepResult(ctx, res, true);
    if (ctx) ctx->Release();
    syncFloatingBar(false, false);
}

void KeyKeyTextService::toggleFullWidthFromLangBar() {
    if (!m_session) return;
    dismissToolTipWindow();
    ITfContext* ctx = m_compositionContext;
    if (ctx) {
        ctx->AddRef();
    } else {
        ctx = getFocusedContext();
    }
    KeyKeyStepResult res = m_session->toggleFullWidthModeWithToast();
    applyStepResult(ctx, res, true);
    if (ctx) ctx->Release();
    syncFloatingBar(false, false);
}

void KeyKeyTextService::toggleSimplifiedFromLangBar() {
    if (!m_session) return;
    dismissToolTipWindow();
    ITfContext* ctx = m_compositionContext;
    if (ctx) {
        ctx->AddRef();
    } else {
        ctx = getFocusedContext();
    }
    KeyKeyStepResult res = m_session->toggleSimplifiedChineseWithToast();
    applyStepResult(ctx, res, true);
    if (ctx) ctx->Release();
    syncFloatingBar(false, false);
}

void KeyKeyTextService::selectInputMethodFromLangBar(const std::string& identifier) {
    if (!m_runtime || !m_session) return;
    dismissToolTipWindow();
    ITfContext* ctx = m_compositionContext;
    if (ctx) {
        ctx->AddRef();
    } else {
        ctx = getFocusedContext();
    }
    KeyKeyStepResult res = m_session->selectInputMethodWithToast(identifier);
    applyStepResult(ctx, res, true);
    if (ctx) ctx->Release();
    syncFloatingBar(false, false);
}

void KeyKeyTextService::openSymbolPopupFromLangBar() {
    dismissToolTipWindow();
    toggleSymbolWindow(nullptr);
}

void KeyKeyTextService::openPunctuationKeyboardFromLangBar() {
    dismissToolTipWindow();
    togglePunctuationKeyboard(m_hasValidCaretRect ? m_lastCaretRect : fallbackCaretRect());
}

HRESULT KeyKeyTextService::launchPreferencesApp(const std::wstring& arguments) {
    if (IsSecureMode(m_activateFlags)) {
        return E_ACCESSDENIED;
    }
    if (IsCurrentProcessAppContainer() || m_useRemoteUiHost || m_forceRemoteUiHostForTest) {
        UiHostPrefTarget target = UiHostPrefTarget::General;
        bool validTarget = true;
        if (arguments.empty()) {
            target = UiHostPrefTarget::General;
        } else if (_wcsicmp(arguments.c_str(), L"/phrases") == 0) {
            target = UiHostPrefTarget::Phrases;
        } else if (_wcsicmp(arguments.c_str(), L"/generic") == 0) {
            target = UiHostPrefTarget::Generic;
        } else if (_wcsicmp(arguments.c_str(), L"/snippets") == 0) {
            target = UiHostPrefTarget::Snippets;
        } else if (_wcsicmp(arguments.c_str(), L"/update") == 0) {
            target = UiHostPrefTarget::Update;
        } else {
            validTarget = false;
        }
        if (validTarget && ensureUiHostClient() && m_uiHostClient.sendLaunchPreferences(target)) {
            return S_OK;
        }
    }
    std::wstring exePath = GetSiblingExePath(g_hInstance, L"KeyKeyPreferences.exe");
    if (exePath.empty() || GetFileAttributesW(exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return HRESULT_FROM_WIN32(err != ERROR_SUCCESS ? err : ERROR_FILE_NOT_FOUND);
    }
    std::wstring exeDir;
    size_t slashPos = exePath.find_last_of(L"\\/");
    if (slashPos != std::wstring::npos && slashPos > 0) {
        exeDir = (slashPos == 2 && exePath[1] == L':')
            ? exePath.substr(0, 3)
            : exePath.substr(0, slashPos);
    }
    DWORD launchErr = ERROR_SUCCESS;
    if (LaunchOrActivateKeyKeyPreferences(exePath, arguments, exeDir, &launchErr)) {
        return S_OK;
    }
    return HRESULT_FROM_WIN32(launchErr != ERROR_SUCCESS ? launchErr : ERROR_GEN_FAILURE);
}

} // namespace KeyKeyWin
