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
#include "UIElement.h"

#include <oleauto.h>
#include <shellapi.h>

#include <algorithm>
#include <new>

namespace KeyKeyWin {

namespace {

bool IsSecureMode(DWORD flags) {
    return (flags & TF_TMF_SECUREMODE) != 0;
}

bool IsUiElementOnlyMode(DWORD flags) {
    return (flags & TF_TMF_UIELEMENTENABLEDONLY) != 0;
}

std::wstring GetSiblingExePath(HINSTANCE hInst, const wchar_t* exeName) {
    wchar_t modPath[MAX_PATH] = {};
    if (GetModuleFileNameW(hInst, modPath, MAX_PATH) == 0) {
        return exeName;
    }
    std::wstring path(modPath);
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
    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }
    if (m_uiElement) {
        m_uiElement->Release();
        m_uiElement = nullptr;
    }
    if (m_langBarButton) {
        m_langBarButton->detachOwner();
        m_langBarButton->Release();
        m_langBarButton = nullptr;
    }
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
    } else if (IsEqualIID(riid, IID_ITfKeyEventSink)) {
        *ppvObj = static_cast<ITfKeyEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
        *ppvObj = static_cast<ITfCompositionSink*>(this);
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
    m_threadMgr = ptim;
    m_threadMgr->AddRef();
    m_clientId = tid;
    m_activateFlags = dwFlags;

    m_runtime = KeyKeyEngineRuntime::SharedInstance(g_hInstance);
    if (m_runtime && m_runtime->isInitialized()) {
        m_session = m_runtime->createSession();
        if (m_session) {
            m_session->activate();
        }
    }

    initDisplayAttributeAtoms();

    if (!initThreadMgrEventSink()) {
        Deactivate();
        return E_FAIL;
    }
    if (!initKeyEventSink()) {
        Deactivate();
        return E_FAIL;
    }
    registerPreservedKeys();
    initLangBarItem();

    if (!IsSecureMode(m_activateFlags) && !IsUiElementOnlyMode(m_activateFlags)) {
        m_candidateWindow.ensureCreated(g_hInstance);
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

        m_notifyWindow.ensureCreated(g_hInstance);
        m_symbolWindow.ensureCreated(g_hInstance);
        m_symbolWindow.setOnSymbolSelected([this](const std::wstring& sym) {
            if (!m_session) return;
            ITfContext* ctx = getFocusedContext();
            if (!ctx) return;
            KeyKeyStepResult res = m_session->commitDirectText(sym);
            applyStepResult(ctx, res, true);
            ctx->Release();
        });
    }

    syncOpenCloseCompartment();
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::Deactivate() {
    endUIElementIfNeeded();
    m_candidateWindow.destroy();
    m_notifyWindow.destroy();
    m_symbolWindow.destroy();

    uninitLangBarItem();
    unregisterPreservedKeys();
    uninitKeyEventSink();
    uninitThreadMgrEventSink();

    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }

    // Critical invariant: destroy EngineSession in Deactivate so SmartMandarin flushes learned bigrams to disk.
    if (m_session) {
        m_session->deactivate();
        m_session.reset();
    }

    if (m_threadMgr) {
        m_threadMgr->Release();
        m_threadMgr = nullptr;
    }
    m_clientId = TF_CLIENTID_NULL;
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

    TF_PRESERVEDKEY pkCycle = {VK_OEM_5, TF_MOD_CONTROL};
    keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_CycleIM, &pkCycle, L"Cycle Input Method", 18);

    TF_PRESERVEDKEY pkSymbol = {VK_OEM_COMMA, TF_MOD_CONTROL | TF_MOD_ALT};
    keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_Symbol, &pkSymbol, L"Symbol Picker", 13);

    m_simpToggleVk = 'S';
    if (m_runtime) {
        std::string toggleKey = m_runtime->appearanceSettings().chineseConverterToggleKey;
        if (!toggleKey.empty()) {
            char ch = toggleKey[0];
            if (ch >= 'a' && ch <= 'z') {
                ch = static_cast<char>(ch - 'a' + 'A');
            }
            if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
                m_simpToggleVk = static_cast<UINT>(static_cast<unsigned char>(ch));
            }
        }
    }
    TF_PRESERVEDKEY pkSimp = {m_simpToggleVk, TF_MOD_CONTROL | TF_MOD_ALT};
    keyMgr->PreserveKey(m_clientId, GUID_KeyKeyPreservedKey_SimpToggle, &pkSimp, L"Simplified Output", 17);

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
    TF_PRESERVEDKEY pkCycle = {VK_OEM_5, TF_MOD_CONTROL};
    keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_CycleIM, &pkCycle);
    TF_PRESERVEDKEY pkSymbol = {VK_OEM_COMMA, TF_MOD_CONTROL | TF_MOD_ALT};
    keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_Symbol, &pkSymbol);
    TF_PRESERVEDKEY pkSimp = {m_simpToggleVk, TF_MOD_CONTROL | TF_MOD_ALT};
    keyMgr->UnpreserveKey(GUID_KeyKeyPreservedKey_SimpToggle, &pkSimp);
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

void KeyKeyTextService::syncOpenCloseCompartment() {
    if (!m_threadMgr || !m_session) {
        return;
    }
    ITfCompartmentMgr* compMgr = nullptr;
    if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&compMgr))) && compMgr) {
        ITfCompartment* comp = nullptr;
        if (SUCCEEDED(compMgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp)) && comp) {
            VARIANT var;
            VariantInit(&var);
            var.vt = VT_I4;
            var.lVal = m_session->isAlphanumericMode() ? 0 : 1;
            comp->SetValue(m_clientId, &var);
            comp->Release();
        }
        compMgr->Release();
    }
    if (m_langBarButton) {
        m_langBarButton->notifyUpdate();
    }
}

ITfContext* KeyKeyTextService::getFocusedContext() const {
    if (!m_threadMgr) {
        return nullptr;
    }
    ITfDocumentMgr* docMgr = nullptr;
    if (FAILED(m_threadMgr->GetFocus(&docMgr)) || !docMgr) {
        return nullptr;
    }
    ITfContext* ctx = nullptr;
    docMgr->GetTop(&ctx);
    docMgr->Release();
    return ctx;
}

RECT KeyKeyTextService::fallbackCaretRect() const {
    POINT pt = {};
    if (GetCaretPos(&pt)) {
        HWND focusHwnd = GetFocus();
        if (focusHwnd) {
            ClientToScreen(focusHwnd, &pt);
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
STDMETHODIMP KeyKeyTextService::OnPopContext(ITfContext* /*pic*/) { return S_OK; }

STDMETHODIMP KeyKeyTextService::OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* /*pdimPrevFocus*/) {
    if (m_activeContext) {
        m_activeContext->Release();
        m_activeContext = nullptr;
    }
    if (pdimFocus) {
        pdimFocus->GetTop(&m_activeContext);
    } else {
        m_candidateWindow.hide();
        m_symbolWindow.hide();
        endUIElementIfNeeded();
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
    if (!fForeground) {
        m_candidateWindow.hide();
        m_symbolWindow.hide();
        endUIElementIfNeeded();
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyDown(ITfContext* /*pic*/, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session) {
        return S_OK;
    }
    if (m_symbolWindow.isVisible() && wParam == VK_ESCAPE) {
        m_session->cancelPendingShiftTap();
        *pfEaten = TRUE;
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, false, true);
    *pfEaten = res.handled ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnTestKeyUp(ITfContext* /*pic*/, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session) {
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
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
    if (!m_session) {
        return S_OK;
    }
    if (m_symbolWindow.isVisible() && wParam == VK_ESCAPE) {
        m_symbolWindow.hide();
        *pfEaten = TRUE;
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, false, false);
    *pfEaten = res.handled ? TRUE : FALSE;
    if (res.handled || res.stateChanged || !res.committedText.empty() || res.openSymbolWindow) {
        applyStepResult(pic, res);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session) {
        return S_OK;
    }
    BYTE keyState[256] = {};
    GetKeyboardState(keyState);
    UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
    KeyKeyStepResult res = m_session->handleVirtualKey(static_cast<UINT>(wParam), scanCode, keyState, true, false);
    *pfEaten = res.handled ? TRUE : FALSE;
    if (res.handled || res.stateChanged || !res.committedText.empty()) {
        applyStepResult(pic, res);
    }
    return S_OK;
}

STDMETHODIMP KeyKeyTextService::OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) {
    if (!pfEaten) {
        return E_INVALIDARG;
    }
    *pfEaten = FALSE;
    if (!m_session) {
        return S_OK;
    }
    // Preserved keys (e.g., Shift+Space) bypass OnTestKeyDown; cancel any armed Shift tap so
    // releasing Shift afterward never fires a spurious Chinese/English mode toggle.
    m_session->cancelPendingShiftTap();
    if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_FullWidth)) {
        KeyKeyStepResult res = m_session->toggleFullWidthModeWithToast();
        applyStepResult(pic, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_CycleIM)) {
        KeyKeyStepResult res = m_session->cycleInputMethodWithToast();
        applyStepResult(pic, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_Symbol)) {
        KeyKeyStepResult res;
        res.handled = true;
        res.openSymbolWindow = true;
        applyStepResult(pic, res);
        *pfEaten = TRUE;
    } else if (IsEqualGUID(rguid, GUID_KeyKeyPreservedKey_SimpToggle)) {
        KeyKeyStepResult res = m_session->toggleSimplifiedChineseWithToast();
        applyStepResult(pic, res);
        *pfEaten = TRUE;
    }
    return S_OK;
}

// ---------------------------------------------------------------------------
// ITfCompositionSink
// ---------------------------------------------------------------------------

STDMETHODIMP KeyKeyTextService::OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) {
    if (pComposition) {
        ITfRange* range = nullptr;
        if (SUCCEEDED(pComposition->GetRange(&range)) && range) {
            ITfContext* rangeCtx = nullptr;
            if (SUCCEEDED(range->GetContext(&rangeCtx)) && rangeCtx) {
                clearDisplayAttributes(ecWrite, rangeCtx, range);
                rangeCtx->Release();
            } else if (m_activeContext) {
                clearDisplayAttributes(ecWrite, m_activeContext, range);
            }
            range->Release();
        }
    }
    if (m_composition) {
        m_composition->Release();
        m_composition = nullptr;
    }
    if (m_session) {
        m_session->clearComposition();
    }
    m_candidateWindow.hide();
    endUIElementIfNeeded();
    return S_OK;
}

// ---------------------------------------------------------------------------
// Composition & UI Update Pipeline
// ---------------------------------------------------------------------------

void KeyKeyTextService::applyStepResult(ITfContext* context, const KeyKeyStepResult& result, bool allowAsyncFallback) {
    if (result.beep) {
        MessageBeep(MB_OK);
    }

    RECT caretRect = fallbackCaretRect();
    if (context && (!result.committedText.empty() || !result.composingText.empty() || m_composition != nullptr)) {
        auto* session = new (std::nothrow) KeyKeyEditSession([this, context, &result, &caretRect](TfEditCookie ec) -> HRESULT {
            return applyCompositionEdit(ec, context, result, caretRect);
        });
        if (session) {
            HRESULT hrSession = S_OK;
            HRESULT hrReq = context->RequestEditSession(m_clientId, session, TF_ES_SYNC | TF_ES_READWRITE, &hrSession);
            session->Release();
            if (allowAsyncFallback && (hrReq == TF_E_SYNCHRONOUS || hrSession == TF_E_SYNCHRONOUS)) {
                context->AddRef();
                AddRef();
                std::shared_ptr<ITfContext> ctxHolder(context, [](ITfContext* p) {
                    if (p) p->Release();
                });
                std::shared_ptr<KeyKeyTextService> selfHolder(this, [](KeyKeyTextService* p) {
                    if (p) p->Release();
                });
                KeyKeyStepResult resultCopy = result;
                auto* asyncSession = new (std::nothrow) KeyKeyEditSession([selfHolder, ctxHolder, resultCopy](TfEditCookie ec) -> HRESULT {
                    if (!selfHolder->m_threadMgr) {
                        return S_OK;
                    }
                    RECT asyncCaret = selfHolder->fallbackCaretRect();
                    HRESULT hr = selfHolder->applyCompositionEdit(ec, ctxHolder.get(), resultCopy, asyncCaret);
                    selfHolder->m_lastCaretRect = asyncCaret;
                    selfHolder->updateCandidatePresentation(resultCopy, asyncCaret);
                    return hr;
                });
                if (asyncSession) {
                    HRESULT hrAsync = S_OK;
                    context->RequestEditSession(m_clientId, asyncSession, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hrAsync);
                    asyncSession->Release();
                }
            }
        }
    }

    m_lastCaretRect = caretRect;
    updateCandidatePresentation(result, caretRect);

    if (!IsSecureMode(m_activateFlags) && !IsUiElementOnlyMode(m_activateFlags)) {
        std::string theme = m_runtime ? m_runtime->appearanceSettings().themeMode : "Auto";
        if (result.openSymbolWindow && m_runtime) {
            m_symbolWindow.show(m_runtime->symbolCategories(), caretRect, theme);
        }
        if (!result.statusToastBody.empty()) {
            m_notifyWindow.showToast(result.statusToastTitle, result.statusToastBody, caretRect, false, theme);
        } else if (!result.toolTipText.empty()) {
            m_notifyWindow.showToast(L"", result.toolTipText, caretRect, true, theme);
        }
    }

    syncOpenCloseCompartment();
}

HRESULT KeyKeyTextService::applyCompositionEdit(TfEditCookie ec,
                                                ITfContext* context,
                                                const KeyKeyStepResult& result,
                                                RECT& outCaretRect) {
    // 1. Insert committed text (either replacing existing composition or inserting at selection).
    if (!result.committedText.empty()) {
        if (m_composition) {
            ITfRange* range = nullptr;
            if (SUCCEEDED(m_composition->GetRange(&range)) && range) {
                clearDisplayAttributes(ec, context, range);
                range->SetText(ec, 0, result.committedText.c_str(), static_cast<LONG>(result.committedText.size()));
                range->Collapse(ec, TF_ANCHOR_END);
                TF_SELECTION sel = {};
                sel.range = range;
                sel.style.ase = TF_AE_NONE;
                sel.style.fInterimChar = FALSE;
                context->SetSelection(ec, 1, &sel);
                range->Release();
            }
            m_composition->EndComposition(ec);
            m_composition->Release();
            m_composition = nullptr;
        } else {
            ITfInsertAtSelection* insertAtSel = nullptr;
            if (SUCCEEDED(context->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insertAtSel))) && insertAtSel) {
                ITfRange* inserted = nullptr;
                if (SUCCEEDED(insertAtSel->InsertTextAtSelection(
                        ec, 0, result.committedText.c_str(),
                        static_cast<LONG>(result.committedText.size()), &inserted)) && inserted) {
                    inserted->Collapse(ec, TF_ANCHOR_END);
                    TF_SELECTION sel = {};
                    sel.range = inserted;
                    sel.style.ase = TF_AE_NONE;
                    sel.style.fInterimChar = FALSE;
                    context->SetSelection(ec, 1, &sel);
                    inserted->Release();
                }
                insertAtSel->Release();
            }
        }
    }

    // 2. Update or end inline composition.
    if (result.composingText.empty()) {
        if (m_composition) {
            ITfRange* range = nullptr;
            if (SUCCEEDED(m_composition->GetRange(&range)) && range) {
                clearDisplayAttributes(ec, context, range);
                range->SetText(ec, 0, L"", 0);
                range->Release();
            }
            m_composition->EndComposition(ec);
            m_composition->Release();
            m_composition = nullptr;
        }
    } else {
        if (!m_composition) {
            ITfContextComposition* ctxComp = nullptr;
            ITfInsertAtSelection* insertAtSel = nullptr;
            if (SUCCEEDED(context->QueryInterface(IID_ITfContextComposition, reinterpret_cast<void**>(&ctxComp))) &&
                SUCCEEDED(context->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insertAtSel)))) {
                ITfRange* insertRange = nullptr;
                if (SUCCEEDED(insertAtSel->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &insertRange)) && insertRange) {
                    ctxComp->StartComposition(ec, insertRange, static_cast<ITfCompositionSink*>(this), &m_composition);
                    insertRange->Release();
                }
            }
            if (insertAtSel) insertAtSel->Release();
            if (ctxComp) ctxComp->Release();
        }

        if (m_composition) {
            ITfRange* compRange = nullptr;
            if (SUCCEEDED(m_composition->GetRange(&compRange)) && compRange) {
                compRange->SetText(ec, 0, result.composingText.c_str(), static_cast<LONG>(result.composingText.size()));
                applyDisplayAttributes(ec, context, compRange, result);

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

                    // Query active caret screen coordinates via ITfContextView::GetTextExt.
                    ITfContextView* view = nullptr;
                    if (SUCCEEDED(context->GetActiveView(&view)) && view) {
                        RECT rcExt = {};
                        BOOL clipped = FALSE;
                        if (SUCCEEDED(view->GetTextExt(ec, compRange, &rcExt, &clipped)) &&
                            (rcExt.right > rcExt.left || rcExt.bottom > rcExt.top)) {
                            outCaretRect = rcExt;
                        }
                        view->Release();
                    }
                    caretRange->Release();
                }
                compRange->Release();
            }
        }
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

void KeyKeyTextService::updateCandidatePresentation(const KeyKeyStepResult& result, const RECT& caretRect) {
    if (!result.candidateVisible || result.candidates.empty()) {
        m_candidateWindow.hide();
        endUIElementIfNeeded();
        return;
    }

    // Negotiate UIElement visibility with TSF host (supports fullscreen UILess games).
    if (!m_uiElement) {
        m_uiElement = new (std::nothrow) KeyKeyCandidateUIElement();
    }
    if (m_uiElement) {
        ITfDocumentMgr* docMgr = nullptr;
        if (m_threadMgr) {
            m_threadMgr->GetFocus(&docMgr);
        }
        m_uiElement->setDocumentMgr(docMgr);
        if (docMgr) {
            docMgr->Release();
        }
        m_uiElement->updateState(
            result.allCandidates,
            static_cast<UINT>(result.currentPage),
            static_cast<UINT>(result.candidatesPerPage),
            static_cast<UINT>(result.highlightedCandidateIndex),
            true);

        if (m_threadMgr) {
            ITfUIElementMgr* uiMgr = nullptr;
            if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfUIElementMgr, reinterpret_cast<void**>(&uiMgr))) && uiMgr) {
                if (!m_uiElementActive) {
                    BOOL showWindow = TRUE;
                    if (SUCCEEDED(uiMgr->BeginUIElement(static_cast<ITfUIElement*>(m_uiElement), &showWindow, &m_uiElementId))) {
                        m_uiElementActive = true;
                        m_hostWantsUiElementWindow = (showWindow != FALSE);
                    }
                } else {
                    uiMgr->UpdateUIElement(m_uiElementId);
                }
                uiMgr->Release();
            }
        }
    }

    if (m_hostWantsUiElementWindow && !IsSecureMode(m_activateFlags) && !IsUiElementOnlyMode(m_activateFlags)) {
        CandidateWindowData data;
        data.candidates = result.candidates;
        data.selectionKeys = result.selectionKeys;
        data.highlightedIndex = result.highlightedCandidateIndex;
        data.currentPage = result.currentPage;
        data.pageCount = result.pageCount;
        data.horizontal = result.candidateHorizontal;
        if (m_runtime) {
            auto appearance = m_runtime->appearanceSettings();
            data.fontSizePt = appearance.candidateFontSize;
            data.themeMode = appearance.themeMode;
        }
        m_candidateWindow.updateAndShow(data, caretRect);
    } else {
        m_candidateWindow.hide();
    }
}

void KeyKeyTextService::endUIElementIfNeeded() {
    if (!m_uiElementActive) {
        return;
    }
    if (m_threadMgr && m_uiElementId != TF_INVALID_UIELEMENTID) {
        ITfUIElementMgr* uiMgr = nullptr;
        if (SUCCEEDED(m_threadMgr->QueryInterface(IID_ITfUIElementMgr, reinterpret_cast<void**>(&uiMgr))) && uiMgr) {
            uiMgr->EndUIElement(m_uiElementId);
            uiMgr->Release();
        }
    }
    m_uiElementActive = false;
    m_uiElementId = TF_INVALID_UIELEMENTID;
    m_hostWantsUiElementWindow = true;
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
    *pbstrName = SysAllocString(L"Yahoo! KeyKey \u504F\u597D\u8A2D\u5B9A");
    return *pbstrName ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP KeyKeyTextService::Show(HWND /*hwndParent*/, LANGID /*langid*/, REFGUID /*rguidProfile*/) {
    launchPreferencesApp(L"");
    return S_OK;
}

// ---------------------------------------------------------------------------
// LangBar Helpers
// ---------------------------------------------------------------------------

std::wstring KeyKeyTextService::currentModeBadgeGlyph() const {
    if (m_session && m_session->isAlphanumericMode()) {
        return L"\u82F1";
    }
    if (!m_runtime) {
        return L"\u6CE8";
    }
    std::string im = m_runtime->primaryInputMethod();
    if (im.find("cj") != std::string::npos) {
        return L"\u5009";
    }
    if (im.find("simplex") != std::string::npos) {
        return L"\u7C21";
    }
    if (im.find("Mandarin") != std::string::npos) {
        return L"\u6CE8";
    }
    return L"\u4E2D";
}

std::wstring KeyKeyTextService::currentModeTooltip() const {
    std::wstring name = m_runtime ? m_runtime->primaryInputMethodLocalizedName() : L"Yahoo! KeyKey";
    if (m_session && m_session->isAlphanumericMode()) {
        return L"Yahoo! KeyKey - \u82F1\u6587\u6A21\u5F0F";
    }
    return L"Yahoo! KeyKey - " + name;
}

std::vector<KeyKeyInputMethodInfo> KeyKeyTextService::availableInputMethods() const {
    return m_runtime ? m_runtime->availableInputMethods() : std::vector<KeyKeyInputMethodInfo>{};
}

std::string KeyKeyTextService::primaryInputMethod() const {
    return m_runtime ? m_runtime->primaryInputMethod() : "";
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

void KeyKeyTextService::toggleAlphanumericFromLangBar() {
    if (!m_session) return;
    ITfContext* ctx = getFocusedContext();
    KeyKeyStepResult res = m_session->toggleAlphanumericModeWithToast();
    applyStepResult(ctx, res);
    if (ctx) ctx->Release();
}

void KeyKeyTextService::toggleFullWidthFromLangBar() {
    if (!m_session) return;
    ITfContext* ctx = getFocusedContext();
    KeyKeyStepResult res = m_session->toggleFullWidthModeWithToast();
    applyStepResult(ctx, res);
    if (ctx) ctx->Release();
}

void KeyKeyTextService::toggleSimplifiedFromLangBar() {
    if (!m_session) return;
    ITfContext* ctx = getFocusedContext();
    KeyKeyStepResult res = m_session->toggleSimplifiedChineseWithToast();
    applyStepResult(ctx, res);
    if (ctx) ctx->Release();
}

void KeyKeyTextService::selectInputMethodFromLangBar(const std::string& identifier) {
    if (!m_runtime || !m_session) return;
    ITfContext* ctx = getFocusedContext();
    KeyKeyStepResult res = m_session->selectInputMethodWithToast(identifier);
    applyStepResult(ctx, res, true);
    if (ctx) ctx->Release();
}

void KeyKeyTextService::openSymbolPopupFromLangBar() {
    if (!m_runtime) return;
    std::string theme = m_runtime->appearanceSettings().themeMode;
    m_symbolWindow.show(m_runtime->symbolCategories(), fallbackCaretRect(), theme);
}

void KeyKeyTextService::launchPreferencesApp(const std::wstring& arguments) {
    if (IsSecureMode(m_activateFlags)) {
        return;
    }
    std::wstring exePath = GetSiblingExePath(g_hInstance, L"KeyKeyPreferences.exe");
    ShellExecuteW(nullptr, L"open", exePath.c_str(),
                  arguments.empty() ? nullptr : arguments.c_str(),
                  nullptr, SW_SHOWNORMAL);
}

} // namespace KeyKeyWin
