//
// ComServer.h
// Global module handle and COM lifetime reference counter for KeyKeyTSF DLL.
//

#pragma once

#include <windows.h>
#include <functional>
#include <string>

namespace KeyKeyWin {

extern HINSTANCE g_hInstance;

void DllAddRef();
void DllRelease();
LONG DllRefCount();

HRESULT GetModuleFullPath(HINSTANCE hInst, std::wstring& outPath);
HRESULT RegisterTextServiceServer(HINSTANCE hInst);
HRESULT UnregisterTextServiceServer();

// Registry-root-parameterized helpers used by production Registrar and isolated HKCU unit tests.
HRESULT RegisterTextServiceAtRoot(HKEY classesRoot,
                                  const std::wstring& modulePath,
                                  const std::function<HRESULT(const std::wstring&)>& registerTsfFn);
HRESULT UnregisterComServerAtRoot(HKEY classesRoot);

} // namespace KeyKeyWin
