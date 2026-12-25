//
// UiHostProtocol.h
// Fixed-width WOW64-safe binary IPC protocol shared between 32-bit/64-bit KeyKeyTSF
// (`UiHostClient`) and the 64-bit Medium-IL `KeyKeyUIHost.exe` UI broker.
// KeyKeyWin created by Keith Li. MIT License.
//

#pragma once

#include "CandidateWindow.h"
#include "FloatingBarWindow.h"
#include "InputBufferWindow.h"
#include "PopupMenuBuilder.h"
#include "UiTypes.h"

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace KeyKeyWin {

constexpr const wchar_t* kUiHostWindowClassName = L"KeyKeyWin.UIHost.IpcWindow";
constexpr const wchar_t* kUiHostClientWindowClassName = L"KeyKeyWin.TSF.UiHostCallback";
constexpr const wchar_t* kUiHostEvictEventName = L"Local\\KeyKeyWin_EvictRuntimeEvent";
constexpr UINT kMsgUiHostCallback = WM_APP + 0x52;

constexpr uint32_t kUiHostProtocolMagic = 0x4B4B5548u; // 'KKUH'
constexpr uint32_t kUiHostProtocolVersion = 2u;
constexpr uint32_t kUiHostMaxPayloadBytes = 512u * 1024u;
constexpr uint32_t kUiHostMaxStringChars = 16384u;
constexpr uint32_t kUiHostMaxListItems = 4096u;
constexpr uint32_t kUiHostMaxCategories = 64u;

constexpr DWORD_PTR kUiHostAckHandled = 0x1u;
constexpr DWORD_PTR kUiHostAckFloatingBarDeferred = 0x2u;
constexpr DWORD_PTR kUiHostAckSymbolWindowDeferred = 0x4u;

enum class UiHostCommand : uint32_t {
    UpdateCandidate = 1,
    HideCandidate = 2,
    ShowFloatingBar = 3,
    HideFloatingBar = 4,
    UpdateInputBuffer = 5,
    HideInputBuffer = 6,
    ShowNotify = 7,
    HideNotify = 8,
    ShowPunctKeyboard = 9,
    HidePunctKeyboard = 10,
    ShowSymbolWindow = 11,
    HideAll = 12,
    LaunchPreferences = 13,
    HideSymbolWindow = 14,
    SymbolNavKey = 15,
};

enum class UiHostPrefTarget : uint32_t {
    General = 0,
    Phrases = 1,
    Generic = 2,
    Snippets = 3,
    Update = 4,
};

enum class UiHostCallbackType : uint32_t {
    CandidateClick = 1,          // lParam = pageLocalIndex
    CandidatePage = 2,           // lParam = nextPage ? 1 : 0
    FloatingBarChiEng = 3,
    FloatingBarWidth = 4,
    FloatingBarTradSimp = 5,
    FloatingBarSymbols = 6,
    FloatingBarToggleMini = 7,
    FloatingBarPosChanged = 8,   // lParam = MAKELPARAM((int16_t)x, (int16_t)y)
    MenuCommand = 9,             // lParam = menu wID
    PunctSymbolSelected = 10,    // lParam = wchar_t code unit
    SymbolItemSelected = 11,     // lParam = MAKELPARAM((uint16_t)itemIdx, (uint16_t)catIdx)
    SymbolCategoryChanged = 12,  // lParam = categoryIndex
    SymbolEditSnippets = 13,
    SymbolClosed = 14,
    PunctClosed = 15,
    HostHidPopups = 16,
    FloatingBarPunctKeyboard = 17,
};

class UiHostWireWriter {
public:
    UiHostWireWriter(UiHostCommand cmd) {
        writeU32(kUiHostProtocolMagic);
        writeU32(kUiHostProtocolVersion);
        writeU32(static_cast<uint32_t>(cmd));
    }

    bool ok() const { return !m_overflow; }
    const std::vector<uint8_t>& bytes() const { return m_buf; }

    void writeU8(uint8_t v) {
        if (!reserveExtra(1)) return;
        m_buf.push_back(v);
    }

    void writeBool(bool v) {
        writeU8(v ? 1u : 0u);
    }

    void writeI32(int32_t v) {
        writePod(v);
    }

    void writeU32(uint32_t v) {
        writePod(v);
    }

    void writeRect(const RECT& rc) {
        writeI32(static_cast<int32_t>(rc.left));
        writeI32(static_cast<int32_t>(rc.top));
        writeI32(static_cast<int32_t>(rc.right));
        writeI32(static_cast<int32_t>(rc.bottom));
    }

    void writeString(const std::string& s) {
        const uint32_t len = static_cast<uint32_t>((std::min)(s.size(), static_cast<size_t>(kUiHostMaxStringChars)));
        writeU32(len);
        if (len > 0 && reserveExtra(len)) {
            const size_t oldSize = m_buf.size();
            m_buf.resize(oldSize + len);
            std::memcpy(m_buf.data() + oldSize, s.data(), len);
        }
    }

    void writeWString(const std::wstring& s) {
        const uint32_t count = static_cast<uint32_t>((std::min)(s.size(), static_cast<size_t>(kUiHostMaxStringChars)));
        writeU32(count);
        const size_t byteLen = static_cast<size_t>(count) * sizeof(uint16_t);
        if (byteLen > 0 && reserveExtra(byteLen)) {
            const size_t oldSize = m_buf.size();
            m_buf.resize(oldSize + byteLen);
            static_assert(sizeof(wchar_t) == sizeof(uint16_t), "Windows wchar_t must be UTF-16");
            std::memcpy(m_buf.data() + oldSize, s.data(), byteLen);
        }
    }

    void writeCandidateData(const CandidateWindowData& data) {
        const uint32_t candCount = static_cast<uint32_t>((std::min)(data.candidates.size(), static_cast<size_t>(kUiHostMaxListItems)));
        writeU32(candCount);
        for (uint32_t i = 0; i < candCount; ++i) {
            writeWString(data.candidates[i]);
        }
        const uint32_t keyCount = static_cast<uint32_t>((std::min)(data.selectionKeys.size(), static_cast<size_t>(kUiHostMaxListItems)));
        writeU32(keyCount);
        for (uint32_t i = 0; i < keyCount; ++i) {
            writePod(static_cast<uint16_t>(data.selectionKeys[i]));
        }
        writeU32(static_cast<uint32_t>(data.highlightedIndex));
        writeU32(static_cast<uint32_t>(data.currentPage));
        writeU32(static_cast<uint32_t>(data.pageCount));
        writeBool(data.horizontal);
        writeI32(static_cast<int32_t>(data.fontSizePt));
        writeI32(static_cast<int32_t>(data.maxWorkWidthPx));
        writeString(data.themeMode);
        writeBool(data.inControl);
        writeString(data.highlightColor);
        writeString(data.backgroundColor);
        writeString(data.textColor);
        writeWString(data.headerText);
    }

    // Optional trailing UpdateCandidate tail (written after useInputBufferAnchor)
    // preserving bi-directional wire compatibility with pre-reboot v2 TSF/UIHost peers.
    void writeCandidateAnnotationsTail(const CandidateWindowData& data) {
        const uint32_t annCount = static_cast<uint32_t>(
            (std::min)(data.candidateAnnotations.size(), static_cast<size_t>(kUiHostMaxListItems)));
        writeU32(annCount);
        for (uint32_t i = 0; i < annCount; ++i) {
            writeWString(data.candidateAnnotations[i]);
        }
    }

    void writeFloatingBarState(const FloatingBarState& st) {
        writeWString(st.imDisplayName);
        writeWString(st.badgeGlyph);
        writeBool(st.isAlphanumeric);
        writeBool(st.isFullWidth);
        writeBool(st.isSimplified);
        writeBool(st.symbolAvailable);
        writeBool(st.symbolWindowOpen);
        writeBool(st.hideChiEngButton);
        writeBool(st.transparentStatusBar);
        writeBool(st.miniMode);
        writeString(st.themeMode);
        writeString(st.uiLanguage);
    }

    void writeMenuSnapshot(const KeyKeyPopupMenuSnapshot& snap) {
        const uint32_t imCount = static_cast<uint32_t>((std::min)(snap.inputMethods.size(), static_cast<size_t>(kUiHostMaxListItems)));
        writeU32(imCount);
        for (uint32_t i = 0; i < imCount; ++i) {
            writeString(snap.inputMethods[i].identifier);
            writeWString(snap.inputMethods[i].localizedName);
            writeBool(snap.inputMethods[i].suppressed);
        }
        writeString(snap.primaryInputMethod);
        writeString(snap.uiLanguage);
        writeString(snap.chineseConverterToggleKey);
        writeBool(snap.capsLockAlphanumericMode);
        writeBool(snap.alphanumericMode);
        writeBool(snap.simplifiedChineseEnabled);
        writeBool(snap.fullWidthMode);
        writeBool(snap.symbolPickerAvailable);
        writeBool(snap.punctuationKeyboardAvailable);
        writeBool(snap.floatingBarEnabled);
        writeBool(snap.floatingBarMiniMode);
        writeBool(snap.ignoreShiftToggle);
    }

    void writeInputBufferData(const InputBufferWindowData& data) {
        writeWString(data.composingText);
        writeU32(static_cast<uint32_t>(data.cursorIndex));
        writeU32(static_cast<uint32_t>(data.readingRangeUtf16.first));
        writeU32(static_cast<uint32_t>(data.readingRangeUtf16.second));
        const uint32_t hlCount = static_cast<uint32_t>((std::min)(data.solidHighlightRanges.size(), static_cast<size_t>(kUiHostMaxListItems)));
        writeU32(hlCount);
        for (uint32_t i = 0; i < hlCount; ++i) {
            writeU32(static_cast<uint32_t>(data.solidHighlightRanges[i].first));
            writeU32(static_cast<uint32_t>(data.solidHighlightRanges[i].second));
        }
        writeI32(static_cast<int32_t>(data.fontSizePt));
        writeString(data.themeMode);
    }

    void writeSymbolCategories(const std::vector<KeyKeySymbolCategory>& cats) {
        const uint32_t catCount = static_cast<uint32_t>((std::min)(cats.size(), static_cast<size_t>(kUiHostMaxCategories)));
        writeU32(catCount);
        for (uint32_t i = 0; i < catCount; ++i) {
            writeWString(cats[i].name);
            writeBool(cats[i].isButtonList);
            const uint32_t itemCount = static_cast<uint32_t>((std::min)(cats[i].items.size(), static_cast<size_t>(kUiHostMaxListItems)));
            writeU32(itemCount);
            for (uint32_t j = 0; j < itemCount; ++j) {
                writeWString(cats[i].items[j]);
            }
            const uint32_t lblCount = static_cast<uint32_t>((std::min)(cats[i].itemLabels.size(), static_cast<size_t>(kUiHostMaxListItems)));
            writeU32(lblCount);
            for (uint32_t j = 0; j < lblCount; ++j) {
                writeWString(cats[i].itemLabels[j]);
            }
        }
    }

private:
    bool reserveExtra(size_t extra) {
        if (m_overflow || extra > kUiHostMaxPayloadBytes || m_buf.size() > kUiHostMaxPayloadBytes - extra) {
            m_overflow = true;
            return false;
        }
        return true;
    }

    template <typename T>
    void writePod(T v) {
        if (!reserveExtra(sizeof(T))) return;
        const size_t oldSize = m_buf.size();
        m_buf.resize(oldSize + sizeof(T));
        std::memcpy(m_buf.data() + oldSize, &v, sizeof(T));
    }

    std::vector<uint8_t> m_buf;
    bool m_overflow = false;
};

class UiHostWireReader {
public:
    UiHostWireReader(const uint8_t* ptr, size_t len)
        : m_ptr(ptr), m_len(len) {}

    bool readHeader(UiHostCommand& outCmd) {
        uint32_t magic = 0;
        uint32_t version = 0;
        uint32_t rawCmd = 0;
        if (!readU32(magic) || !readU32(version) || !readU32(rawCmd)) {
            return false;
        }
        if (magic != kUiHostProtocolMagic || (version != 1u && version != kUiHostProtocolVersion)) {
            return false;
        }
        m_version = version;
        outCmd = static_cast<UiHostCommand>(rawCmd);
        return true;
    }

    bool readU8(uint8_t& out) {
        return readPod(out);
    }

    bool readBool(bool& out) {
        uint8_t v = 0;
        if (!readU8(v)) return false;
        out = (v != 0);
        return true;
    }

    bool readI32(int32_t& out) {
        return readPod(out);
    }

    bool readU32(uint32_t& out) {
        return readPod(out);
    }

    bool readRect(RECT& out) {
        int32_t l = 0, t = 0, r = 0, b = 0;
        if (!readI32(l) || !readI32(t) || !readI32(r) || !readI32(b)) {
            return false;
        }
        out = RECT{l, t, r, b};
        return true;
    }

    bool readString(std::string& out) {
        uint32_t len = 0;
        if (!readU32(len) || len > kUiHostMaxStringChars || len > remaining()) {
            return false;
        }
        out.assign(reinterpret_cast<const char*>(m_ptr + m_pos), len);
        m_pos += len;
        return true;
    }

    bool readWString(std::wstring& out) {
        uint32_t count = 0;
        if (!readU32(count) || count > kUiHostMaxStringChars) {
            return false;
        }
        const size_t byteLen = static_cast<size_t>(count) * sizeof(uint16_t);
        if (byteLen > remaining()) {
            return false;
        }
        out.resize(count);
        if (byteLen > 0) {
            std::memcpy(&out[0], m_ptr + m_pos, byteLen);
            m_pos += byteLen;
        }
        return true;
    }

    bool readCandidateData(CandidateWindowData& out) {
        uint32_t candCount = 0;
        if (!readU32(candCount) || candCount > kUiHostMaxListItems) return false;
        out.candidates.resize(candCount);
        for (uint32_t i = 0; i < candCount; ++i) {
            if (!readWString(out.candidates[i])) return false;
        }
        uint32_t keyCount = 0;
        if (!readU32(keyCount) || keyCount > kUiHostMaxListItems) return false;
        out.selectionKeys.resize(keyCount);
        for (uint32_t i = 0; i < keyCount; ++i) {
            uint16_t ch = 0;
            if (!readPod(ch)) return false;
            out.selectionKeys[i] = static_cast<wchar_t>(ch);
        }
        uint32_t hi = 0, curPage = 0, pageCnt = 1;
        int32_t fontPt = 14, maxWork = 0;
        if (!readU32(hi) || !readU32(curPage) || !readU32(pageCnt) ||
            !readBool(out.horizontal) || !readI32(fontPt) || !readI32(maxWork) ||
            !readString(out.themeMode) || !readBool(out.inControl) ||
            !readString(out.highlightColor) || !readString(out.backgroundColor) ||
            !readString(out.textColor)) {
            return false;
        }
        if (m_version >= 2u) {
            if (!readWString(out.headerText)) {
                return false;
            }
        } else {
            out.headerText.clear();
        }
        out.highlightedIndex = hi;
        out.currentPage = curPage;
        out.pageCount = pageCnt;
        out.fontSizePt = fontPt;
        out.maxWorkWidthPx = maxWork;
        return true;
    }

    // Optional trailing UpdateCandidate tail (read after useInputBufferAnchor)
    // preserving bi-directional wire compatibility with pre-reboot v2 TSF/UIHost peers.
    bool readCandidateAnnotationsTail(CandidateWindowData& out) {
        out.candidateAnnotations.clear();
        if (remaining() == 0) {
            return true;
        }
        uint32_t annCount = 0;
        if (!readU32(annCount) || annCount > kUiHostMaxListItems) {
            return false;
        }
        out.candidateAnnotations.resize(annCount);
        for (uint32_t i = 0; i < annCount; ++i) {
            if (!readWString(out.candidateAnnotations[i])) {
                return false;
            }
        }
        return true;
    }

    bool readFloatingBarState(FloatingBarState& out) {
        return readWString(out.imDisplayName) &&
               readWString(out.badgeGlyph) &&
               readBool(out.isAlphanumeric) &&
               readBool(out.isFullWidth) &&
               readBool(out.isSimplified) &&
               readBool(out.symbolAvailable) &&
               readBool(out.symbolWindowOpen) &&
               readBool(out.hideChiEngButton) &&
               readBool(out.transparentStatusBar) &&
               readBool(out.miniMode) &&
               readString(out.themeMode) &&
               readString(out.uiLanguage);
    }

    // Optional trailing 2-byte ShowFloatingBar tail (after MenuSnapshot) preserving
    // bi-directional wire compatibility with pre-reboot v2 TSF/UIHost peers.
    bool readFloatingBarPunctTail(FloatingBarState& out, bool fallbackAvailable, bool fallbackOpen) {
        if (remaining() >= 2) {
            return readBool(out.punctKeyboardAvailable) &&
                   readBool(out.punctKeyboardOpen);
        }
        out.punctKeyboardAvailable = fallbackAvailable;
        out.punctKeyboardOpen = fallbackOpen;
        return true;
    }

    bool readMenuSnapshot(KeyKeyPopupMenuSnapshot& out) {
        uint32_t imCount = 0;
        if (!readU32(imCount) || imCount > kUiHostMaxListItems) return false;
        out.inputMethods.resize(imCount);
        for (uint32_t i = 0; i < imCount; ++i) {
            if (!readString(out.inputMethods[i].identifier) ||
                !readWString(out.inputMethods[i].localizedName) ||
                !readBool(out.inputMethods[i].suppressed)) {
                return false;
            }
        }
        if (!readString(out.primaryInputMethod) ||
            !readString(out.uiLanguage) ||
            !readString(out.chineseConverterToggleKey) ||
            !readBool(out.capsLockAlphanumericMode) ||
            !readBool(out.alphanumericMode) ||
            !readBool(out.simplifiedChineseEnabled) ||
            !readBool(out.fullWidthMode) ||
            !readBool(out.symbolPickerAvailable) ||
            !readBool(out.punctuationKeyboardAvailable) ||
            !readBool(out.floatingBarEnabled) ||
            !readBool(out.floatingBarMiniMode)) {
            return false;
        }
        // Optional trailing byte on protocol v2: preserves wire compatibility with pre-reboot v2 TSF hosts.
        if (remaining() >= 1) {
            if (!readBool(out.ignoreShiftToggle)) return false;
        } else {
            out.ignoreShiftToggle = false;
        }
        return true;
    }

    bool readInputBufferData(InputBufferWindowData& out) {
        uint32_t cursor = 0, rStart = 0, rLen = 0, hlCount = 0;
        if (!readWString(out.composingText) || !readU32(cursor) ||
            !readU32(rStart) || !readU32(rLen) || !readU32(hlCount) ||
            hlCount > kUiHostMaxListItems) {
            return false;
        }
        out.cursorIndex = cursor;
        out.readingRangeUtf16 = {rStart, rLen};
        out.solidHighlightRanges.resize(hlCount);
        for (uint32_t i = 0; i < hlCount; ++i) {
            uint32_t s = 0, l = 0;
            if (!readU32(s) || !readU32(l)) return false;
            out.solidHighlightRanges[i] = {s, l};
        }
        int32_t fontPt = 15;
        if (!readI32(fontPt) || !readString(out.themeMode)) return false;
        out.fontSizePt = fontPt;
        return true;
    }

    bool readSymbolCategories(std::vector<KeyKeySymbolCategory>& out) {
        uint32_t catCount = 0;
        if (!readU32(catCount) || catCount > kUiHostMaxCategories) return false;
        out.resize(catCount);
        for (uint32_t i = 0; i < catCount; ++i) {
            if (!readWString(out[i].name) || !readBool(out[i].isButtonList)) return false;
            uint32_t itemCount = 0;
            if (!readU32(itemCount) || itemCount > kUiHostMaxListItems) return false;
            out[i].items.resize(itemCount);
            for (uint32_t j = 0; j < itemCount; ++j) {
                if (!readWString(out[i].items[j])) return false;
            }
            uint32_t lblCount = 0;
            if (!readU32(lblCount) || lblCount > kUiHostMaxListItems) return false;
            out[i].itemLabels.resize(lblCount);
            for (uint32_t j = 0; j < lblCount; ++j) {
                if (!readWString(out[i].itemLabels[j])) return false;
            }
        }
        return true;
    }

private:
    size_t remaining() const {
        return (m_ptr && m_pos <= m_len) ? (m_len - m_pos) : 0;
    }

    template <typename T>
    bool readPod(T& out) {
        if (sizeof(T) > remaining()) return false;
        std::memcpy(&out, m_ptr + m_pos, sizeof(T));
        m_pos += sizeof(T);
        return true;
    }

    const uint8_t* m_ptr = nullptr;
    size_t m_len = 0;
    size_t m_pos = 0;
    uint32_t m_version = kUiHostProtocolVersion;
};

} // namespace KeyKeyWin
