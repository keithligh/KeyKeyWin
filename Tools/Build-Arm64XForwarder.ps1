<#
.SYNOPSIS
    Builds and verifies the ARM64X pure forwarder DLL (KeyKeyTSF64.dll) for experimental
    Windows 11 on ARM (ARM64) builds.
.DESCRIPTION
    Creates a code-free ARM64X pure forwarder DLL that routes:
      - Native ARM64 hosts -> sibling KeyKeyTSF_arm64.dll
      - Emulated x64 hosts -> sibling KeyKeyTSF_x64.dll
    across all 5 64-bit TSF exports (DllCanUnloadNow, DllGetClassObject, DllRegisterServer,
    DllUnregisterServer, KeyKeyRunUiHostW), with /DEPENDENTLOADFLAG:0x100
    (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) for Start Menu / Settings / LPAC hosts,
    embedded KeyKeyTSF.res (IDI_KEYKEY_MAIN + VS_VERSION_INFO), /RELEASE PE checksum,
    and atomic sibling-temp-replace commit.

    With -VerifyStagedDir <dir>, compiles and executes both a native ARM64 probe and an
    emulated x64 probe from C:\Windows\Temp against <dir>\KeyKeyTSF64.dll to verify live
    dual-architecture loading across flags=0, LOAD_WITH_ALTERED_SEARCH_PATH, and
    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$BuildArm64 = "",
    [string]$OutDll = "",
    [string]$VerifyStagedDir = ""
)

$ErrorActionPreference = "Stop"

$scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $scriptDir "..")).Path }
$RepoRoot = [System.IO.Path]::GetFullPath($RepoRoot).TrimEnd('\', '/')

if (-not $BuildArm64) { $BuildArm64 = Join-Path $RepoRoot "build-arm64" }
if (-not [System.IO.Path]::IsPathRooted($BuildArm64)) {
    $BuildArm64 = Join-Path (Get-Location).Path $BuildArm64
}
$BuildArm64 = [System.IO.Path]::GetFullPath($BuildArm64).TrimEnd('\', '/')

if (-not $OutDll) { $OutDll = Join-Path $BuildArm64 "arm64x\KeyKeyTSF64.dll" }
if (-not [System.IO.Path]::IsPathRooted($OutDll)) {
    $OutDll = Join-Path (Get-Location).Path $OutDll
}
$OutDll = [System.IO.Path]::GetFullPath($OutDll)

$exports = @(
    "DllCanUnloadNow",
    "DllGetClassObject",
    "DllRegisterServer",
    "DllUnregisterServer",
    "KeyKeyRunUiHostW"
)

function Find-VisualStudioRoot {
    param([string[]]$RequiredComponents)
    $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path -LiteralPath $vswhere)) {
        throw "vswhere.exe not found at '$vswhere'; Visual Studio C++ build tools are required."
    }
    $vsArgs = @("-latest", "-products", "*")
    if ($RequiredComponents -and $RequiredComponents.Count -gt 0) {
        $vsArgs += "-requires"
        $vsArgs += $RequiredComponents
    }
    $vsArgs += @("-property", "installationPath")
    $found = (& $vswhere @vsArgs 2>$null | Select-Object -First 1)
    if ($found -and (Test-Path -LiteralPath (Join-Path $found.Trim() "VC\Auxiliary\Build\vcvarsall.bat"))) {
        return $found.Trim()
    }
    throw "No Visual Studio installation found with all required components ($($RequiredComponents -join ', ')) and vcvarsall.bat."
}

function Resolve-X64VcVarsArch {
    param([string]$VsRoot)
    if ($env:PROCESSOR_ARCHITECTURE -ne "ARM64") {
        return "amd64"
    }
    $msvcRoot = Join-Path $VsRoot "VC\Tools\MSVC"
    if (Test-Path -LiteralPath $msvcRoot) {
        $verDirs = Get-ChildItem -LiteralPath $msvcRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending
        foreach ($vd in $verDirs) {
            if (Test-Path -LiteralPath (Join-Path $vd.FullName "bin\Hostarm64\x64\cl.exe")) {
                return "arm64_amd64"
            }
        }
        foreach ($vd in $verDirs) {
            if (Test-Path -LiteralPath (Join-Path $vd.FullName "bin\Hostx64\x64\cl.exe")) {
                return "amd64"
            }
        }
    }
    throw "No x64 C++ compiler (Hostarm64\x64\cl.exe or Hostx64\x64\cl.exe) found under '$msvcRoot'."
}

function Invoke-VsBatchScript {
    param(
        [string]$VsRoot,
        [string]$VcVarsArch,
        [string]$WorkDir,
        [string]$ScriptName,
        [string[]]$Lines,
        [switch]$CaptureOutput
    )
    $batPath = Join-Path $WorkDir $ScriptName
    $vcvars = Join-Path $VsRoot "VC\Auxiliary\Build\vcvarsall.bat"
    $content = @(
        "@echo off",
        "setlocal",
        "call `"$vcvars`" $VcVarsArch >nul",
        "if errorlevel 1 exit /b %errorlevel%"
    ) + $Lines
    [System.IO.File]::WriteAllLines($batPath, $content, (New-Object System.Text.UTF8Encoding($false)))

    if ($CaptureOutput) {
        $outLines = & cmd.exe /d /c "`"$batPath`" 2>&1"
        $rc = $LASTEXITCODE
        return [pscustomobject]@{
            ExitCode = $rc
            Output   = ($outLines -join "`n")
        }
    }

    & cmd.exe /d /c "`"$batPath`""
    if ($LASTEXITCODE -ne 0) {
        throw "MSVC batch '$ScriptName' (arch=$VcVarsArch) failed with exit code $LASTEXITCODE."
    }
}

function Commit-FileAtomic {
    param(
        [string]$TempPath,
        [string]$FinalPath
    )
    if (-not (Test-Path -LiteralPath $TempPath) -or ((Get-Item -LiteralPath $TempPath).Length -le 0)) {
        throw "Refusing atomic commit of missing or empty temp artifact: $TempPath"
    }
    $destDir = Split-Path -Parent $FinalPath
    if (-not (Test-Path -LiteralPath $destDir)) {
        New-Item -ItemType Directory -Path $destDir -Force | Out-Null
    }
    $maxAttempts = 5
    for ($attempt = 1; $attempt -le $maxAttempts; $attempt++) {
        try {
            if (Test-Path -LiteralPath $FinalPath) {
                [System.IO.File]::Replace($TempPath, $FinalPath, [NullString]::Value, $true)
            } else {
                [System.IO.File]::Move($TempPath, $FinalPath)
            }
            return
        } catch {
            if ($attempt -ge $maxAttempts) {
                throw
            }
            Start-Sleep -Milliseconds (100 * $attempt)
        }
    }
}

if (-not [string]::IsNullOrWhiteSpace($VerifyStagedDir)) {
    $stagedRoot = [System.IO.Path]::GetFullPath($VerifyStagedDir).TrimEnd('\', '/')
    $fwdDll = Join-Path $stagedRoot "KeyKeyTSF64.dll"
    $arm64Dll = Join-Path $stagedRoot "KeyKeyTSF_arm64.dll"
    $x64Dll = Join-Path $stagedRoot "KeyKeyTSF_x64.dll"
    foreach ($req in @($fwdDll, $arm64Dll, $x64Dll)) {
        if (-not (Test-Path -LiteralPath $req) -or ((Get-Item -LiteralPath $req).Length -le 0)) {
            throw "VerifyStagedDir missing required ARM64X runtime file: $req"
        }
    }

    try {
        $vsRootArm64 = Find-VisualStudioRoot -RequiredComponents @(
            "Microsoft.VisualStudio.Component.VC.Tools.ARM64",
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
        )
        $vsRootX64 = $vsRootArm64
    } catch {
        $vsRootArm64 = Find-VisualStudioRoot -RequiredComponents @("Microsoft.VisualStudio.Component.VC.Tools.ARM64")
        $vsRootX64 = Find-VisualStudioRoot -RequiredComponents @("Microsoft.VisualStudio.Component.VC.Tools.x86.x64")
    }
    $workDir = Join-Path $env:TEMP ("KeyKeyArm64XVerify_" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $workDir -Force | Out-Null
    try {
        $probeCpp = @'
#include <windows.h>
#include <cstdio>
#include <cstring>

typedef HRESULT (STDAPICALLTYPE* DllCanUnloadNowFn)();

static bool VerifyLoad(const wchar_t* dllPath, DWORD flags, const char* label,
                       const wchar_t* expectedTarget, const wchar_t* forbiddenTarget) {
    HMODULE hMod = LoadLibraryExW(dllPath, nullptr, flags);
    if (!hMod) {
        std::fprintf(stderr, "[FAIL] %s: LoadLibraryExW(flags=0x%08lX) failed (Win32 %lu)\n",
                     label, flags, GetLastError());
        return false;
    }
    const char* kExports[] = {
        "DllCanUnloadNow",
        "DllGetClassObject",
        "DllRegisterServer",
        "DllUnregisterServer",
        "KeyKeyRunUiHostW"
    };
    bool ok = true;
    DllCanUnloadNowFn pCanUnload = nullptr;
    for (const char* name : kExports) {
        FARPROC proc = GetProcAddress(hMod, name);
        if (!proc) {
            std::fprintf(stderr, "[FAIL] %s: GetProcAddress(%s) failed (Win32 %lu)\n",
                         label, name, GetLastError());
            ok = false;
        } else if (std::strcmp(name, "DllCanUnloadNow") == 0) {
            pCanUnload = reinterpret_cast<DllCanUnloadNowFn>(proc);
        }
    }
    if (!GetModuleHandleW(expectedTarget)) {
        std::fprintf(stderr, "[FAIL] %s: expected forwarded target %ls was not loaded\n",
                     label, expectedTarget);
        ok = false;
    }
    if (GetModuleHandleW(forbiddenTarget)) {
        std::fprintf(stderr, "[FAIL] %s: forbidden cross-arch target %ls was unexpectedly loaded\n",
                     label, forbiddenTarget);
        ok = false;
    }
    if (pCanUnload) {
        HRESULT hr = pCanUnload();
        if (hr != S_OK) {
            std::fprintf(stderr, "[FAIL] %s: DllCanUnloadNow returned 0x%08lX (expected S_OK)\n",
                         label, static_cast<unsigned long>(hr));
            ok = false;
        }
    }
    FreeLibrary(hMod);
    return ok;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "Usage: probe <dllPath> <expectedTargetLeaf> <forbiddenTargetLeaf>\n");
        return 2;
    }
    const wchar_t* dllPath = argv[1];
    const wchar_t* expectedLeaf = argv[2];
    const wchar_t* forbiddenLeaf = argv[3];

    if (!VerifyLoad(dllPath, 0, "flags=0 (StartMenu/Settings DependentLoadFlag=0x100)", expectedLeaf, forbiddenLeaf)) {
        return 10;
    }
    if (!VerifyLoad(dllPath, LOAD_WITH_ALTERED_SEARCH_PATH, "LOAD_WITH_ALTERED_SEARCH_PATH (regsvr32/COM)", expectedLeaf, forbiddenLeaf)) {
        return 11;
    }
    if (!VerifyLoad(dllPath, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS,
                    "LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|DEFAULT_DIRS (Setup self-test)", expectedLeaf, forbiddenLeaf)) {
        return 12;
    }
    std::printf("[PASS] Verified ARM64X forwarder target=%ls (isolated from %ls)\n", expectedLeaf, forbiddenLeaf);
    return 0;
}
'@
        $probeSrc = Join-Path $workDir "arm64x_probe.cpp"
        [System.IO.File]::WriteAllText($probeSrc, $probeCpp, (New-Object System.Text.UTF8Encoding($false)))

        $armVcArch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "amd64_arm64" }
        $probeArm64 = Join-Path $workDir "probe_arm64.exe"
        $probeArm64Obj = Join-Path $workDir "arm64x_probe_arm64.obj"
        Invoke-VsBatchScript -VsRoot $vsRootArm64 -VcVarsArch $armVcArch -WorkDir $workDir -ScriptName "build_probe_arm64.cmd" -Lines @(
            "pushd `"$workDir`"",
            "cl /nologo /EHsc /MT /O2 /Fo:`"$probeArm64Obj`" `"$probeSrc`" /Fe:`"$probeArm64`"",
            "if errorlevel 1 exit /b %errorlevel%",
            "popd"
        )

        $x64VcArch = Resolve-X64VcVarsArch -VsRoot $vsRootX64
        $probeX64 = Join-Path $workDir "probe_x64.exe"
        $probeX64Obj = Join-Path $workDir "arm64x_probe_x64.obj"
        Invoke-VsBatchScript -VsRoot $vsRootX64 -VcVarsArch $x64VcArch -WorkDir $workDir -ScriptName "build_probe_x64.cmd" -Lines @(
            "pushd `"$workDir`"",
            "cl /nologo /EHsc /MT /O2 /Fo:`"$probeX64Obj`" `"$probeSrc`" /Fe:`"$probeX64`"",
            "if errorlevel 1 exit /b %errorlevel%",
            "popd"
        )

        $unrelatedCwd = Join-Path $env:SystemRoot "Temp"
        if (-not (Test-Path -LiteralPath $unrelatedCwd)) { $unrelatedCwd = $env:TEMP }

        $runs = @(
            @{ Exe = $probeArm64; Arch = "ARM64 native"; Expected = "KeyKeyTSF_arm64.dll"; Forbidden = "KeyKeyTSF_x64.dll" },
            @{ Exe = $probeX64;   Arch = "x64 emulated"; Expected = "KeyKeyTSF_x64.dll";   Forbidden = "KeyKeyTSF_arm64.dll" }
        )
        foreach ($r in $runs) {
            $psi = New-Object System.Diagnostics.ProcessStartInfo
            $psi.FileName = $r.Exe
            $psi.Arguments = "`"$fwdDll`" `"$($r.Expected)`" `"$($r.Forbidden)`""
            $psi.WorkingDirectory = $unrelatedCwd
            $psi.UseShellExecute = $false
            $psi.CreateNoWindow = $true
            $psi.RedirectStandardOutput = $true
            $psi.RedirectStandardError = $true
            $proc = [System.Diagnostics.Process]::Start($psi)
            try {
                $errTask = $proc.StandardError.ReadToEndAsync()
                $stdOut = $proc.StandardOutput.ReadToEnd()
                $proc.WaitForExit()
                $stdErr = $errTask.GetAwaiter().GetResult()
                if ($proc.ExitCode -ne 0) {
                    throw "ARM64X live probe ($($r.Arch)) FAILED (exit $($proc.ExitCode)):`nSTDOUT: $stdOut`nSTDERR: $stdErr"
                }
                Write-Host "[Build-Arm64XForwarder] $($r.Arch): $($stdOut.Trim())"
            } finally {
                $proc.Dispose()
            }
        }
        Write-Host "[Build-Arm64XForwarder] Dual-arch ARM64X verification PASSED for '$stagedRoot'."
        return
    } finally {
        Remove-Item -LiteralPath $workDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# Build mode: compile & link ARM64X pure forwarder DLL into atomic sibling temp, verify, then commit.
$cmakeTxt = Get-Content -LiteralPath (Join-Path $RepoRoot "CMakeLists.txt") -Raw -Encoding UTF8
if ($cmakeTxt -notmatch 'project\(KeyKeyWin VERSION (\d+\.\d+\.\d+)\s') {
    throw "Unable to parse KeyKeyWin project version from CMakeLists.txt"
}
$releaseVer = $Matches[1]
$expectedFileVer = "$releaseVer.0"
$expectedProdVer = "$releaseVer-win11-2026"

$genVerHeader = Join-Path $BuildArm64 "generated\KeyKeyVersion.h"
$tsfRc = Join-Path $RepoRoot "WindowsModern\TSF\KeyKeyTSF.rc"
if (-not (Test-Path -LiteralPath $genVerHeader)) {
    throw "Generated header missing: '$genVerHeader'. Run Tools\Build-KeyKeyWin.bat arm64 first."
}
if (-not (Test-Path -LiteralPath $tsfRc)) {
    throw "Resource script missing: '$tsfRc'."
}

$vsRoot = Find-VisualStudioRoot -RequiredComponents @(
    "Microsoft.VisualStudio.Component.VC.Tools.ARM64EC",
    "Microsoft.VisualStudio.Component.VC.Tools.ARM64"
)
$vcArch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "amd64_arm64" }

$workDir = Join-Path $env:TEMP ("KeyKeyArm64XBuild_" + [Guid]::NewGuid().ToString("N"))
$outDir = Split-Path -Parent $OutDll
if (-not (Test-Path -LiteralPath $outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}
$tmpDll = Join-Path $outDir ("KeyKeyTSF64.tmp." + $PID + "." + [Guid]::NewGuid().ToString("N") + ".dll")

New-Item -ItemType Directory -Path $workDir -Force | Out-Null
try {
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText((Join-Path $workDir "empty.cpp"), "// ARM64X pure forwarder anchor`r`n", $utf8NoBom)

    $arm64StubDef = @("LIBRARY KeyKeyTSF_arm64", "EXPORTS") + ($exports | ForEach-Object { "    $_" })
    $x64StubDef   = @("LIBRARY KeyKeyTSF_x64", "EXPORTS") + ($exports | ForEach-Object { "    $_" })
    $arm64FwdDef  = @("LIBRARY KeyKeyTSF64", "EXPORTS") + ($exports | ForEach-Object { "    $_ = KeyKeyTSF_arm64.$_" })
    $x64FwdDef    = @("LIBRARY KeyKeyTSF64", "EXPORTS") + ($exports | ForEach-Object { "    $_ = KeyKeyTSF_x64.$_" })

    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF_arm64_stub.def"), $arm64StubDef, $utf8NoBom)
    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF_x64_stub.def"), $x64StubDef, $utf8NoBom)
    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF64_arm64.def"), $arm64FwdDef, $utf8NoBom)
    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF64_x64.def"), $x64FwdDef, $utf8NoBom)

    $tsfInclude = Join-Path $RepoRoot "WindowsModern\TSF"
    $genInclude = Join-Path $BuildArm64 "generated"
    $resPath = Join-Path $workDir "KeyKeyTSF.res"

    Invoke-VsBatchScript -VsRoot $vsRoot -VcVarsArch $vcArch -WorkDir $workDir -ScriptName "build_arm64x.cmd" -Lines @(
        "pushd `"$workDir`"",
        "cl /nologo /c /MT /Foempty_arm64.obj empty.cpp",
        "if errorlevel 1 exit /b %errorlevel%",
        "cl /nologo /c /MT /arm64EC /Foempty_x64.obj empty.cpp",
        "if errorlevel 1 exit /b %errorlevel%",
        "link /nologo /lib /machine:arm64 /def:KeyKeyTSF_arm64_stub.def /out:KeyKeyTSF_arm64_fwd.lib",
        "if errorlevel 1 exit /b %errorlevel%",
        "link /nologo /lib /machine:x64 /def:KeyKeyTSF_x64_stub.def /out:KeyKeyTSF_x64_fwd.lib",
        "if errorlevel 1 exit /b %errorlevel%",
        "rc /nologo /I`"$tsfInclude`" /I`"$genInclude`" /fo`"$resPath`" `"$tsfRc`"",
        "if errorlevel 1 exit /b %errorlevel%",
        "link /nologo /dll /noentry /machine:arm64x /RELEASE /DEPENDENTLOADFLAG:0x100 /defArm64Native:KeyKeyTSF64_arm64.def /def:KeyKeyTSF64_x64.def empty_arm64.obj empty_x64.obj KeyKeyTSF_arm64_fwd.lib KeyKeyTSF_x64_fwd.lib `"$resPath`" /out:`"$tmpDll`"",
        "if errorlevel 1 exit /b %errorlevel%",
        "popd"
    )

    if (-not (Test-Path -LiteralPath $tmpDll) -or ((Get-Item -LiteralPath $tmpDll).Length -le 0)) {
        throw "ARM64X forwarder link produced missing or empty file: $tmpDll"
    }

    # Verify ARM64X PE headers, DependentLoadFlags=0x100, all 5 forwarded exports, and embedded VS_VERSION_INFO.
    $hdrCheck = Invoke-VsBatchScript -VsRoot $vsRoot -VcVarsArch $vcArch -WorkDir $workDir -ScriptName "check_headers.cmd" -CaptureOutput -Lines @(
        "dumpbin /nologo /headers /loadconfig /exports `"$tmpDll`"",
        "if errorlevel 1 exit /b %errorlevel%"
    )
    if ($hdrCheck.ExitCode -ne 0) {
        throw "dumpbin verification failed (exit $($hdrCheck.ExitCode)):`n$($hdrCheck.Output)"
    }
    $dumpTxt = $hdrCheck.Output
    if ($dumpTxt -notmatch 'ARM64X') {
        throw "ARM64X forwarder missing ARM64X hybrid header marker:`n$dumpTxt"
    }
    if ($dumpTxt -notmatch '(?i)0*100\s+Dependent Load Flags?|Dependent Load Flags?\s*[:=]?\s*(?:0x)?0*100') {
        throw "ARM64X forwarder missing DependentLoadFlags 0x100 (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR):`n$dumpTxt"
    }
    foreach ($exp in $exports) {
        if ($dumpTxt -notmatch "\b$([regex]::Escape($exp))\b") {
            throw "ARM64X forwarder missing required export '$exp':`n$dumpTxt"
        }
    }

    $vi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($tmpDll)
    if ($vi.FileVersion -ne $expectedFileVer -or $vi.ProductVersion -ne $expectedProdVer) {
        throw "ARM64X forwarder FileVersionInfo mismatch: FileVersion='$($vi.FileVersion)' (expected '$expectedFileVer'), ProductVersion='$($vi.ProductVersion)' (expected '$expectedProdVer')."
    }

    Commit-FileAtomic -TempPath $tmpDll -FinalPath $OutDll
    $sizeKb = [math]::Round((Get-Item -LiteralPath $OutDll).Length / 1KB, 1)
    Write-Host "[Build-Arm64XForwarder] Built & verified ARM64X pure forwarder: $OutDll ($sizeKb KiB, FileVersion=$expectedFileVer, DependentLoadFlag=0x100)"
} finally {
    if (Test-Path -LiteralPath $tmpDll) {
        Remove-Item -LiteralPath $tmpDll -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $workDir -Recurse -Force -ErrorAction SilentlyContinue
}
