//
// KeyKeyEngine.h
// Modernized Windows 11 in-process OpenVanilla / KeyKey runtime & session facade.
// Copyright (c) 2026 KeyKeyWin contributors. Derived from Yahoo! KeyKey (BSD-3-Clause).
//

#pragma once

#ifndef WIN32
#define WIN32
#endif
#ifndef OV_USE_SQLITE
#define OV_USE_SQLITE
#endif

#include <windows.h>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace OpenVanilla {
class OVCINDatabaseService;
class OVSQLiteDatabaseService;
class OVLoaderUserPersistence;
class PVLoader;
class PVLoaderCallback;
class PVLoaderContext;
class PVLoaderPolicy;
class PVLoaderService;
class PVStaticModulePackageLoadingSystem;
class PVPlistValue;
} // namespace OpenVanilla

namespace KeyKeyWin {

struct KeyKeyAppearanceSettings {
    bool horizontalCandidatePanel = false;
    std::string themeMode = "Auto"; // "Auto", "Dark", "Light", "Classic"
    int candidateFontSize = 14;
    bool showNotifyWindow = true;
    bool ignoreShiftToggle = false;
    bool capsLockAlphanumeric = false;
    std::string initialInputMode = "Chinese"; // "Chinese" or "English"
    std::string chineseConverterToggleKey = "s";
    std::string uiLanguage; // "zh_TW", "zh_CN", "en"
};

struct KeyKeyInputMethodInfo {
    std::string identifier;
    std::wstring localizedName;
    bool suppressed = false;
};

struct KeyKeySymbolCategory {
    std::wstring name;
    std::vector<std::wstring> items;
    bool isButtonList = false;
};

struct KeyKeyPunctuationKey {
    char asciiKey;
    wchar_t symbol;
};

struct KeyKeyStepResult {
    bool handled = false;
    bool stateChanged = false;
    bool beep = false;

    std::wstring committedText;
    std::wstring composingText;
    size_t cursorIndex = 0; // UTF-16 offset in composingText
    std::vector<std::pair<size_t, size_t>> solidHighlightRanges; // (utf16Start, utf16Length)

    bool candidateVisible = false;
    bool candidateHorizontal = false;
    std::vector<std::wstring> candidates;      // current page items
    std::vector<std::wstring> allCandidates;   // full candidate list for UILess TSF
    std::vector<wchar_t> selectionKeys;        // current page selection keys
    size_t highlightedCandidateIndex = 0;      // 0-based within current page
    size_t currentPage = 0;
    size_t pageCount = 0;
    size_t candidatesPerPage = 8;

    std::wstring toolTipText;
    std::wstring statusToastTitle;
    std::wstring statusToastBody;

    bool openSymbolWindow = false;
    bool openPreferences = false;
};

class KeyKeyEngineSession;

class KeyKeyEngineRuntime {
public:
    static std::shared_ptr<KeyKeyEngineRuntime> SharedInstance(HMODULE moduleHandle = nullptr);

    // Explicit constructor for isolated unit tests or custom directories.
    KeyKeyEngineRuntime(const std::wstring& dataDir,
                        const std::wstring& userDir,
                        const std::string& localeOverride = "",
                        bool applyAppContainerAcl = false);
    ~KeyKeyEngineRuntime();

    KeyKeyEngineRuntime(const KeyKeyEngineRuntime&) = delete;
    KeyKeyEngineRuntime& operator=(const KeyKeyEngineRuntime&) = delete;

    bool isInitialized() const;
    std::string lastError() const;
    std::string locale() const;
    std::wstring dataDirectory() const;
    std::wstring userDirectory() const;
    std::string databaseVersion() const;

    std::unique_ptr<KeyKeyEngineSession> createSession();

    // Runtime configuration & mode controls (thread-safe).
    void checkAndReloadConfigIfNeeded(bool force = false);
    static void SignalConfigReloadEvent();

    KeyKeyAppearanceSettings appearanceSettings() const;
    std::vector<KeyKeyInputMethodInfo> availableInputMethods() const;
    std::string primaryInputMethod() const;
    std::wstring primaryInputMethodLocalizedName() const;
    bool setPrimaryInputMethod(const std::string& identifier);
    std::string cycleNextInputMethod();

    bool isSimplifiedChineseEnabled() const;
    bool toggleSimplifiedChinese();
    bool setSimplifiedChineseEnabled(bool enabled);

    std::string activeReverseLookup() const;
    bool setReverseLookup(const std::string& identifier);

    std::vector<KeyKeySymbolCategory> symbolCategories() const;
    const std::vector<KeyKeyPunctuationKey>& punctuationKeyboard() const;

    std::wstring convertOutputFilters(const std::wstring& input) const;

    // Utilities
    static std::wstring Utf8ToWide(const std::string& utf8);
    static std::string WideToUtf8(const std::wstring& wide);
    static bool EnsureDirectoryAppContainerAccessible(const std::wstring& dirPath);
    static bool ConfigureUserDirectoryAppContainerAccess(const std::wstring& userDir);
    static std::wstring ResolveDefaultDataDirectory(HMODULE moduleHandle);
    static std::wstring ResolveDefaultUserDirectory(bool applyAcl);

    // Deterministic US-QWERTY shifted printable ASCII translation required by KeyKeyCore.
    static bool PrintableAsciiFromVirtualKey(UINT vk, bool shiftDown, bool capsLockOn, char& outChar);

private:
    friend class KeyKeyEngineSession;

    bool initializeLocked();
    void loadAppearanceSettingsLocked();
    void loadSymbolCategoriesLocked();
    void initPunctuationKeyboard();
    bool validateDatabaseReadOnly(const std::string& dbPathUtf8, std::string& errorOut) const;
    std::map<std::string, ULONGLONG> snapshotUserCinFilesLocked() const;
    bool refreshUserCinPackagesIfNeededLocked();
    bool verifyLoaderPlistPersistedLocked() const;

    mutable std::recursive_mutex m_mutex;
    bool m_initialized = false;
    std::string m_lastError;
    std::string m_locale;
    std::wstring m_dataDir;
    std::wstring m_userDir;
    std::string m_databaseVersion;

    OpenVanilla::OVCINDatabaseService* m_cinDb = nullptr;
    OpenVanilla::OVSQLiteDatabaseService* m_sqliteDb = nullptr;
    OpenVanilla::OVLoaderUserPersistence* m_userPersistence = nullptr;
    OpenVanilla::PVLoaderPolicy* m_loaderPolicy = nullptr;
    OpenVanilla::PVLoaderService* m_loaderService = nullptr;
    OpenVanilla::PVStaticModulePackageLoadingSystem* m_staticLoadingSystem = nullptr;
    OpenVanilla::PVLoaderCallback* m_loaderCallback = nullptr;
    OpenVanilla::PVLoader* m_loader = nullptr;

    KeyKeyAppearanceSettings m_appearance;
    std::vector<KeyKeySymbolCategory> m_symbolCategories;
    std::vector<KeyKeyPunctuationKey> m_punctuationKeyboard;
    HANDLE m_reloadEvent = nullptr;
    ULONGLONG m_lastReloadCheckTick = 0;
    ULONGLONG m_lastLoaderWriteTime = 0;
    ULONGLONG m_lastModuleWriteTime = 0;
    std::string m_lastTrackedModuleId;
    std::map<std::string, ULONGLONG> m_userCinFiles;
};

class KeyKeyEngineSession {
public:
    explicit KeyKeyEngineSession(KeyKeyEngineRuntime* runtime);
    ~KeyKeyEngineSession();

    KeyKeyEngineSession(const KeyKeyEngineSession&) = delete;
    KeyKeyEngineSession& operator=(const KeyKeyEngineSession&) = delete;

    void activate();
    void deactivate();
    void clearComposition();
    void cancelPendingShiftTap();

    bool isAlphanumericMode() const;
    void setAlphanumericMode(bool alphanumeric);
    bool isFullWidthMode() const;
    void setFullWidthMode(bool fullWidth);
    bool isComposing() const;
    bool isCandidateVisible() const;

    // Virtual-key entry point for Windows TSF (handles shortcuts, Shift tap, CapsLock, and OVKey mapping).
    KeyKeyStepResult handleVirtualKey(UINT vk,
                                      UINT scanCode,
                                      const BYTE keyState[256],
                                      bool isKeyUp,
                                      bool testOnly);

    // Direct OpenVanilla key entry point (for unit tests and programmatic control).
    KeyKeyStepResult handleOVKey(unsigned int keyCode,
                                 unsigned int ovModifiers,
                                 const std::string& directText = "");

    // Mouse click or UILess selection on candidate list.
    KeyKeyStepResult selectCandidateAtPageIndex(size_t pageLocalIndex);
    KeyKeyStepResult changeCandidatePage(bool nextPage);
    KeyKeyStepResult cancelCandidates();

    // Commit symbol / canned phrase through active output filters (e.g. TC2SC).
    KeyKeyStepResult commitDirectText(const std::wstring& text);

    // Refresh snapshot of current composition and candidate state.
    KeyKeyStepResult snapshotState() const;

    // Mode helpers that return toast info when notifications are enabled.
    KeyKeyStepResult toggleAlphanumericModeWithToast();
    KeyKeyStepResult toggleFullWidthModeWithToast();
    KeyKeyStepResult toggleSimplifiedChineseWithToast();
    KeyKeyStepResult cycleInputMethodWithToast();
    KeyKeyStepResult selectInputMethodWithToast(const std::string& identifier);

private:
    KeyKeyStepResult populateSnapshotLocked(bool handled) const;
    std::wstring toFullWidthAscii(char c) const;
    bool shouldPassThroughWhenIdle(UINT vk, bool ctrl, bool alt, bool win, bool shift) const;

    KeyKeyEngineRuntime* m_runtime = nullptr;
    OpenVanilla::PVLoaderContext* m_context = nullptr;
    bool m_activated = false;
    bool m_alphanumericMode = false;
    bool m_fullWidthMode = false;
    bool m_shiftTapPending = false;
    ULONGLONG m_shiftDownTick = 0;
};

} // namespace KeyKeyWin
