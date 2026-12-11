//
// Guids.h
// Stable COM & TSF identifiers for KeyKeyWin (Windows 11 TSF Text Input Processor).
//

#pragma once

#include <windows.h>
#include <guiddef.h>

namespace KeyKeyWin {

// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}
static const CLSID CLSID_KeyKeyTextService = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x01}
};

// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}
static const GUID GUID_KeyKeyProfile = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x02}
};

// Dotted underline across entire composing buffer (TF_LS_DOT)
// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C103}
static const GUID GUID_KeyKeyDisplayAttrInput = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x03}
};

// Solid underline under active Smart Mandarin cursor phrase / reading (TF_LS_SOLID)
// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C104}
static const GUID GUID_KeyKeyDisplayAttrTarget = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x04}
};

// UILess Candidate List UIElement GUID
// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C105}
static const GUID GUID_KeyKeyCandidateUIElement = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x05}
};

// Preserved key GUIDs
// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C106} - Shift+Space (Full-width toggle)
static const GUID GUID_KeyKeyPreservedKey_FullWidth = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x06}
};

// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C107} - Ctrl+\ (Cycle input method)
static const GUID GUID_KeyKeyPreservedKey_CycleIM = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x07}
};

// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C108} - Ctrl+Alt+, (Punctuation/Symbol popup)
static const GUID GUID_KeyKeyPreservedKey_Symbol = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x08}
};

// {B87C6A12-3D49-4B7E-9A51-7F2B4E91C109} - Ctrl+Alt+S (Simplified Chinese toggle)
static const GUID GUID_KeyKeyPreservedKey_SimpToggle = {
    0xb87c6a12, 0x3d49, 0x4b7e, {0x9a, 0x51, 0x7f, 0x2b, 0x4e, 0x91, 0xc1, 0x09}
};

// Traditional Chinese (Taiwan) LANGID
static const LANGID kKeyKeyLangId = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL);

// Define GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT and SYSTRAYSUPPORT locally in case SDK omits them.
// {13A016DF-560B-46CD-947A-4C3AF1E0E35D}
static const GUID kGUID_TFCAT_TIPCAP_IMMERSIVESUPPORT = {
    0x13a016df, 0x560b, 0x46cd, {0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d}
};

// {25504FB4-7BAB-4BC1-9C69-CF81890F0EF5}
static const GUID kGUID_TFCAT_TIPCAP_SYSTRAYSUPPORT = {
    0x25504fb4, 0x7bab, 0x4bc1, {0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5}
};

// {49D2F9CF-1F5E-11D7-A6D3-00065B84435C} - GUID_TFCAT_TIPCAP_UIELEMENTENABLED
static const GUID kGUID_TFCAT_TIPCAP_UIELEMENTENABLED = {
    0x49d2f9cf, 0x1f5e, 0x11d7, {0xa6, 0xd3, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}
};

// {CCF05DD7-4A87-11D7-A6E2-00065B84435C} - GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT
static const GUID kGUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT = {
    0xccf05dd7, 0x4a87, 0x11d7, {0xa6, 0xe2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}
};

// {364215D9-75BC-11D7-A6EF-00065B84435C}
static const GUID kGUID_TFCAT_TIPCAP_COMLESS = {
    0x364215d9, 0x75bc, 0x11d7, {0xa6, 0xef, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}
};

// {046B8C80-1647-40F7-9B21-B93B81AABC1B}
static const GUID kGUID_TFCAT_DISPLAYATTRIBUTEPROVIDER = {
    0x046b8c80, 0x1647, 0x40f7, {0x9b, 0x21, 0xb9, 0x3b, 0x81, 0xaa, 0xbc, 0x1b}
};

// {34745C63-B2F0-4784-8B67-5E12C8701A31}
static const GUID kGUID_TFCAT_TIP_KEYBOARD = {
    0x34745c63, 0xb2f0, 0x4784, {0x8b, 0x67, 0x5e, 0x12, 0xc8, 0x70, 0x1a, 0x31}
};

// {2C77A81E-41CC-4178-A3A7-5F8A987568E6}
static const GUID kGUID_LBI_INPUTMODE = {
    0x2c77a81e, 0x41cc, 0x4178, {0xa3, 0xa7, 0x5f, 0x8a, 0x98, 0x75, 0x68, 0xe6}
};

} // namespace KeyKeyWin
