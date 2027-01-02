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
// Remaps ARM64X pure-forwarder targets (KeyKeyTSF_arm64.dll / KeyKeyTSF_x64.dll) back to the
// canonical sibling KeyKeyTSF64.dll forwarder when present so InprocServer32 & IconFile serve
// both native ARM64 and emulated x64 hosts from a single registered path.
std::wstring ResolveCanonicalRegistrationModulePath(const std::wstring& modulePath);
HRESULT RegisterTextServiceServer(HINSTANCE hInst);
HRESULT UnregisterTextServiceServer();

// Registry-root-parameterized helpers used by production Registrar and isolated HKCU unit tests.
HRESULT RegisterTextServiceAtRoot(HKEY classesRoot,
                                  const std::wstring& modulePath,
                                  const std::function<HRESULT(const std::wstring&)>& registerTsfFn);
HRESULT UnregisterComServerAtRoot(HKEY classesRoot);
HRESULT UnregisterTsfTipTreeAtRoot(HKEY machineOrUserRoot);

} // namespace KeyKeyWin
