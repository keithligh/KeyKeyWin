//
// ComServer.h
// Global module handle and COM lifetime reference counter for KeyKeyTSF DLL.
//

#pragma once

#include <windows.h>

namespace KeyKeyWin {

extern HINSTANCE g_hInstance;

void DllAddRef();
void DllRelease();
LONG DllRefCount();

HRESULT RegisterTextServiceServer(HINSTANCE hInst);
HRESULT UnregisterTextServiceServer();

} // namespace KeyKeyWin
