//
// TextService.h
// Core Windows 11 TSF Text Input Processor implementing ITfTextInputProcessorEx and sinks.
//

#pragma once

#include "../Core/KeyKeyEngine.h"
#include "CandidateWindow.h"
#include "NotifyWindow.h"
#include "SymbolWindow.h"

#include <msctf.h>
#include <ctffunc.h>

#include <memory>
#include <string>
#include <vector>

namespace KeyKeyWin {

class KeyKeyLangBarButton;
class KeyKeyCandidateUIElement;

class KeyKeyTextService final
    : public ITfTextInputProcessorEx
    , public ITfThreadMgrEventSink
    , public ITfKeyEventSink
    , public ITfCompositionSink
    , public ITfDisplayAttributeProvider
    , public ITfFnConfigure {
public:
    KeyKeyTextService();
    ~KeyKeyTextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx
    STDMETHODIMP ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfThreadMgrEventSink
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr* pdim) override;
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr* pdim) override;
    STDMETHODIMP OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) override;
    STDMETHODIMP OnPushContext(ITfContext* pic) override;
    STDMETHODIMP OnPopContext(ITfContext* pic) override;

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fForeground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) override;

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) override;
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) override;

    // ITfFunction / ITfFnConfigure
    STDMETHODIMP GetDisplayName(BSTR* pbstrName) override;
    STDMETHODIMP Show(HWND hwndParent, LANGID langid, REFGUID rguidProfile) override;

    // Helpers invoked by KeyKeyLangBarButton
    std::wstring currentModeBadgeGlyph() const;
    std::wstring currentModeTooltip() const;
    std::vector<KeyKeyInputMethodInfo> availableInputMethods() const;
    std::string primaryInputMethod() const;
    bool isAlphanumericMode() const;
    bool isFullWidthMode() const;
    bool isSimplifiedChineseEnabled() const;
    void toggleAlphanumericFromLangBar();
    void toggleFullWidthFromLangBar();
    void toggleSimplifiedFromLangBar();
    void selectInputMethodFromLangBar(const std::string& identifier);
    void openSymbolPopupFromLangBar();
    void launchPreferencesApp(const std::wstring& arguments);

    // Exposed for deterministic TSF range-attribute unit testing.
    static void ApplyDisplayAttributesToRange(TfEditCookie ec,
                                              ITfContext* context,
                                              ITfRange* compRange,
                                              TfGuidAtom inputAttrAtom,
                                              TfGuidAtom targetAttrAtom,
                                              const std::vector<std::pair<size_t, size_t>>& solidHighlightRanges);

private:
    bool initThreadMgrEventSink();
    void uninitThreadMgrEventSink();
    bool initKeyEventSink();
    void uninitKeyEventSink();
    void registerPreservedKeys();
    void unregisterPreservedKeys();
    void initLangBarItem();
    void uninitLangBarItem();
    void initDisplayAttributeAtoms();

    void applyStepResult(ITfContext* context, const KeyKeyStepResult& result, bool allowAsyncFallback = false);
    HRESULT applyCompositionEdit(TfEditCookie ec, ITfContext* context, const KeyKeyStepResult& result, RECT& outCaretRect);
    void applyDisplayAttributes(TfEditCookie ec, ITfContext* context, ITfRange* compRange, const KeyKeyStepResult& result);
    void clearDisplayAttributes(TfEditCookie ec, ITfContext* context, ITfRange* range);
    void updateCandidatePresentation(const KeyKeyStepResult& result, const RECT& caretRect);
    void endUIElementIfNeeded();
    void syncOpenCloseCompartment();
    RECT fallbackCaretRect() const;
    ITfContext* getFocusedContext() const;

    volatile LONG m_refCount;
    ITfThreadMgr* m_threadMgr = nullptr;
    TfClientId m_clientId = TF_CLIENTID_NULL;
    DWORD m_activateFlags = 0;

    DWORD m_threadMgrEventSinkCookie = TF_INVALID_COOKIE;
    ITfComposition* m_composition = nullptr;
    ITfContext* m_activeContext = nullptr;

    TfGuidAtom m_inputAttrAtom = TF_INVALID_GUIDATOM;
    TfGuidAtom m_targetAttrAtom = TF_INVALID_GUIDATOM;
    UINT m_simpToggleVk = 'S';

    std::shared_ptr<KeyKeyEngineRuntime> m_runtime;
    std::unique_ptr<KeyKeyEngineSession> m_session;

    KeyKeyLangBarButton* m_langBarButton = nullptr;
    KeyKeyCandidateUIElement* m_uiElement = nullptr;
    DWORD m_uiElementId = TF_INVALID_UIELEMENTID;
    bool m_uiElementActive = false;
    bool m_hostWantsUiElementWindow = true;

    CandidateWindow m_candidateWindow;
    NotifyWindow m_notifyWindow;
    SymbolWindow m_symbolWindow;
    RECT m_lastCaretRect = {200, 200, 202, 224};
};

} // namespace KeyKeyWin
