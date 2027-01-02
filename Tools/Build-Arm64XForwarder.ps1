<#
.SYNOPSIS
    Builds and verifies the ARM64X pure forwarder DLL (KeyKeyTSF64.dll) for experimental
    Windows 11 on ARM (ARM64) builds.
.DESCRIPTION
    Creates a code-free ARM64X pure forwarder DLL using LLVM clang-cl + lld-link (>= 20)
    and MSVC static CRT load config (_load_config_used from /MT) so that BOTH native ARM64
    and emulated x64/ARM64EC views carry /DEPENDENTLOADFLAG:0x100
    (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR), routing:
      - Native ARM64 hosts -> sibling KeyKeyTSF_arm64.dll
      - Emulated x64 hosts -> sibling KeyKeyTSF_x64.dll
    across all 5 64-bit TSF exports (DllCanUnloadNow, DllGetClassObject, DllRegisterServer,
    DllUnregisterServer, KeyKeyRunUiHostW), with embedded KeyKeyTSF.res
    (IDI_KEYKEY_MAIN + VS_VERSION_INFO), valid /RELEASE PE checksum, 4-layer static
    verification (dumpbin, llvm-readobj dual-view, RFC-1071 PE checksum, FileVersionInfo),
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

function Invoke-ExternalProcessCapture {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string]$Arguments = "",
        [string]$WorkingDirectory = ""
    )
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = $Arguments
    if (-not [string]::IsNullOrWhiteSpace($WorkingDirectory)) {
        $psi.WorkingDirectory = $WorkingDirectory
    }
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true

    $proc = [System.Diagnostics.Process]::Start($psi)
    if ($null -eq $proc) {
        throw "Failed to start process '$FilePath'."
    }
    try {
        $errTask = $proc.StandardError.ReadToEndAsync()
        $stdOut = $proc.StandardOutput.ReadToEnd()
        $proc.WaitForExit()
        $stdErr = $errTask.GetAwaiter().GetResult()
        return [pscustomobject]@{
            ExitCode = $proc.ExitCode
            StdOut   = $stdOut
            StdErr   = $stdErr
        }
    } finally {
        $proc.Dispose()
    }
}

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
    param(
        [Parameter(Mandatory = $true)][string]$VsRoot,
        [string]$HostArchitecture = $env:PROCESSOR_ARCHITECTURE
    )
    if ($HostArchitecture -ne "ARM64") {
        return "amd64"
    }
    $msvcRoot = Join-Path $VsRoot "VC\Tools\MSVC"
    if (Test-Path -LiteralPath $msvcRoot) {
        $orderedDirs = New-Object 'System.Collections.Generic.List[System.IO.DirectoryInfo]'
        $seen = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)

        $defaultFile = Join-Path $VsRoot "VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt"
        if (Test-Path -LiteralPath $defaultFile) {
            $defaultVer = ((Get-Content -LiteralPath $defaultFile -Raw -Encoding UTF8) -replace '\s+', '')
            if ($defaultVer) {
                $defaultDir = Join-Path $msvcRoot $defaultVer
                if (Test-Path -LiteralPath $defaultDir -PathType Container) {
                    $di = Get-Item -LiteralPath $defaultDir
                    if ($seen.Add($di.FullName)) {
                        $orderedDirs.Add($di)
                    }
                }
            }
        }

        $parsed = @()
        $unparsed = @()
        foreach ($d in (Get-ChildItem -LiteralPath $msvcRoot -Directory -ErrorAction SilentlyContinue)) {
            if ($seen.Contains($d.FullName)) { continue }
            $verObj = $null
            if ([version]::TryParse($d.Name, [ref]$verObj)) {
                $parsed += [pscustomobject]@{ Dir = $d; Ver = $verObj }
            } else {
                $unparsed += $d
            }
        }
        foreach ($item in ($parsed | Sort-Object -Property Ver -Descending)) {
            if ($seen.Add($item.Dir.FullName)) {
                $orderedDirs.Add($item.Dir)
            }
        }
        foreach ($d in ($unparsed | Sort-Object -Property Name -Descending)) {
            if ($seen.Add($d.FullName)) {
                $orderedDirs.Add($d)
            }
        }

        foreach ($vd in $orderedDirs) {
            if (Test-Path -LiteralPath (Join-Path $vd.FullName "bin\Hostarm64\x64\cl.exe")) {
                return "arm64_amd64"
            }
            if (Test-Path -LiteralPath (Join-Path $vd.FullName "bin\Hostx64\x64\cl.exe")) {
                return "amd64"
            }
        }
    }
    throw "No x64 C++ compiler (Hostarm64\x64\cl.exe or Hostx64\x64\cl.exe) found under '$msvcRoot'."
}

function Resolve-LlvmToolchain {
    param(
        [Parameter(Mandatory = $true)][string]$VsRoot,
        [string]$HostArchitecture = $env:PROCESSOR_ARCHITECTURE,
        [string[]]$FallbackDirs
    )
    $candidateDirs = New-Object 'System.Collections.Generic.List[string]'
    $seenDirs = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)

    $addCandidateDir = {
        param([string]$DirPath)
        if ([string]::IsNullOrWhiteSpace($DirPath)) { return }
        $clean = $DirPath.Trim().TrimEnd('\', '/')
        if ($clean -and $seenDirs.Add($clean)) {
            $candidateDirs.Add($clean)
        }
    }

    # Prefer Visual Studio-bundled LLVM matching host architecture (never execute ARM64 binaries on non-ARM64 hosts).
    if ($HostArchitecture -eq "ARM64") {
        & $addCandidateDir (Join-Path $VsRoot "VC\Tools\Llvm\ARM64\bin")
    }
    & $addCandidateDir (Join-Path $VsRoot "VC\Tools\Llvm\x64\bin")
    & $addCandidateDir (Join-Path $VsRoot "VC\Tools\Llvm\bin")

    $useDefaultFallbacks = -not $PSBoundParameters.ContainsKey("FallbackDirs")
    if ($useDefaultFallbacks) {
        $pathCmd = Get-Command "lld-link.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($pathCmd -and $pathCmd.Source) {
            & $addCandidateDir (Split-Path -Parent $pathCmd.Source)
        }
        & $addCandidateDir "C:\Program Files\LLVM\bin"
    } else {
        foreach ($fd in $FallbackDirs) {
            & $addCandidateDir $fd
        }
    }

    $searched = New-Object 'System.Collections.Generic.List[string]'
    foreach ($dir in $candidateDirs) {
        if (-not (Test-Path -LiteralPath $dir -PathType Container)) {
            $searched.Add("$dir (not found)")
            continue
        }
        $lldLink = Join-Path $dir "lld-link.exe"
        $clangCl = Join-Path $dir "clang-cl.exe"
        if (-not (Test-Path -LiteralPath $lldLink) -or -not (Test-Path -LiteralPath $clangCl)) {
            $searched.Add("$dir (missing lld-link.exe or clang-cl.exe)")
            continue
        }

        try {
            $verRes = Invoke-ExternalProcessCapture -FilePath $lldLink -Arguments "--version"
        } catch {
            $searched.Add("$dir (failed to execute lld-link.exe: $($_.Exception.Message))")
            continue
        }

        $verText = (($verRes.StdOut, $verRes.StdErr) | Where-Object { -not [string]::IsNullOrEmpty($_) }) -join "`n"
        if ($verRes.ExitCode -ne 0 -or ($verText -notmatch '(?i)\bLLD\s+(\d+)\.(\d+)(?:\.(\d+))?')) {
            $searched.Add("$dir (unrecognized lld-link --version output; exit=$($verRes.ExitCode))")
            continue
        }

        $lldVerStr = $Matches[0]
        $lldMajor = [int]$Matches[1]
        if ($lldMajor -lt 20) {
            $searched.Add("$dir ($lldVerStr < 20 required for dual-view ARM64X DependentLoadFlags)")
            continue
        }

        # Resolve optional llvm-readobj.exe (prefer sibling next to selected lld-link.exe).
        $llvmReadobj = $null
        $siblingReadobj = Join-Path $dir "llvm-readobj.exe"
        if (Test-Path -LiteralPath $siblingReadobj) {
            $llvmReadobj = $siblingReadobj
        } else {
            foreach ($otherDir in $candidateDirs) {
                $altReadobj = Join-Path $otherDir "llvm-readobj.exe"
                if (Test-Path -LiteralPath $altReadobj) {
                    $llvmReadobj = $altReadobj
                    break
                }
            }
            if (-not $llvmReadobj -and $useDefaultFallbacks) {
                $roCmd = Get-Command "llvm-readobj.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
                if ($roCmd -and $roCmd.Source -and (Test-Path -LiteralPath $roCmd.Source)) {
                    $llvmReadobj = $roCmd.Source
                }
            }
        }

        return [pscustomobject]@{
            BinDir      = $dir
            LldLink     = $lldLink
            ClangCl     = $clangCl
            LlvmReadobj = $llvmReadobj
            LldVersion  = $lldVerStr
            LldMajor    = $lldMajor
        }
    }

    throw "Unable to locate LLVM >= 20 toolchain (lld-link.exe + sibling clang-cl.exe) required for dual-view ARM64X DependentLoadFlags=0x100. Install Visual Studio component 'Microsoft.VisualStudio.Component.VC.Llvm.Clang' or LLVM >= 20. Searched: $($searched -join '; ')"
}

function Invoke-VsBatchScript {
    param(
        [Parameter(Mandatory = $true)][string]$VsRoot,
        [Parameter(Mandatory = $true)][string]$VcVarsArch,
        [Parameter(Mandatory = $true)][string]$WorkDir,
        [Parameter(Mandatory = $true)][string]$ScriptName,
        [Parameter(Mandatory = $true)][string[]]$Lines,
        [switch]$CaptureOutput
    )
    $batPath = Join-Path $WorkDir $ScriptName
    $vcvars = Join-Path $VsRoot "VC\Auxiliary\Build\vcvarsall.bat"
    $vcvarsLog = Join-Path $WorkDir ("vcvars_" + [System.IO.Path]::GetFileNameWithoutExtension($ScriptName) + ".log")
    $content = @(
        "@echo off",
        "setlocal",
        "call `"$vcvars`" $VcVarsArch >`"$vcvarsLog`" 2>&1",
        'if not "%errorlevel%"=="0" goto :kk_vcvars_fail'
    ) + $Lines + @(
        'exit /b %errorlevel%',
        ":kk_vcvars_fail",
        'set "KK_VC_ERR=%errorlevel%"',
        "if exist `"$vcvarsLog`" type `"$vcvarsLog`" 1>&2",
        'exit /b %KK_VC_ERR%'
    )
    [System.IO.File]::WriteAllLines($batPath, $content, (New-Object System.Text.UTF8Encoding($false)))

    $res = Invoke-ExternalProcessCapture -FilePath "cmd.exe" -Arguments "/d /c `"`"$batPath`"`"" -WorkingDirectory $WorkDir

    if ($CaptureOutput) {
        $combined = (($res.StdOut, $res.StdErr) | Where-Object { -not [string]::IsNullOrEmpty($_) }) -join "`n"
        return [pscustomobject]@{
            ExitCode = $res.ExitCode
            StdOut   = $res.StdOut
            StdErr   = $res.StdErr
            Output   = $combined
        }
    }

    if (-not [string]::IsNullOrEmpty($res.StdOut)) {
        Write-Host $res.StdOut.TrimEnd("`r", "`n")
    }
    if (-not [string]::IsNullOrEmpty($res.StdErr)) {
        [Console]::Error.WriteLine($res.StdErr.TrimEnd("`r", "`n"))
    }
    if ($res.ExitCode -ne 0) {
        $diagParts = @()
        if (-not [string]::IsNullOrWhiteSpace($res.StdErr)) {
            $diagParts += "STDERR:`n$($res.StdErr.TrimEnd("`r", "`n"))"
        }
        if (-not [string]::IsNullOrWhiteSpace($res.StdOut)) {
            $diagParts += "STDOUT:`n$($res.StdOut.TrimEnd("`r", "`n"))"
        }
        $diag = if ($diagParts.Count -gt 0) { "`n" + ($diagParts -join "`n") } else { "" }
        throw "MSVC batch '$ScriptName' (arch=$VcVarsArch) failed with exit code $($res.ExitCode).$diag"
    }
}

function Assert-DumpbinArm64XOutput {
    param(
        [Parameter(Mandatory = $true)][string]$DumpText,
        [Parameter(Mandatory = $true)][string[]]$RequiredExports
    )
    if ($DumpText -notmatch '(?im)^\s*AA64\s+machine\s+\(ARM64\)\s+\(ARM64X\)\s*$') {
        throw "dumpbin /headers missing ARM64X hybrid header ('AA64 machine (ARM64) (ARM64X)'):`n$DumpText"
    }
    if ($DumpText -notmatch '(?im)^\s*0*100\s+Dependent Load Flags?\b') {
        throw "dumpbin /loadconfig missing exact DependentLoadFlags 0x100 (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR):`n$DumpText"
    }
    foreach ($exp in $RequiredExports) {
        $esc = [regex]::Escape($exp)
        if ($DumpText -notmatch "(?im)\b$esc\s+\(forwarded to KeyKeyTSF_arm64\.$esc\)") {
            throw "dumpbin /exports missing ARM64 forwarder '$exp -> KeyKeyTSF_arm64.$exp':`n$DumpText"
        }
    }
}

function Assert-LlvmReadobjArm64XOutput {
    param(
        [Parameter(Mandatory = $true)][string]$ReadobjText,
        [Parameter(Mandatory = $true)][string[]]$RequiredExports
    )
    $parts = [regex]::Split($ReadobjText, '(?m)^\s*HybridObject\s*\{\s*$')
    if ($parts.Count -ne 2) {
        throw "llvm-readobj output missing 'HybridObject {' dual-view section (not a valid ARM64X hybrid binary):`n$ReadobjText"
    }
    $nativeView = $parts[0]
    $hybridView = $parts[1]

    if ($nativeView -notmatch '(?im)^\s*Format:\s*COFF-ARM64X\s*$') {
        throw "llvm-readobj native view missing 'Format: COFF-ARM64X':`n$nativeView"
    }
    if ($nativeView -notmatch '(?im)^\s*Arm64X\s*\[') {
        throw "llvm-readobj native view missing 'Arm64X [' dynamic relocations table:`n$nativeView"
    }
    if ($nativeView -notmatch '(?im)^\s*DependentLoadFlags:\s*0x0*100\b') {
        throw "llvm-readobj native ARM64 view missing exact 'DependentLoadFlags: 0x100':`n$nativeView"
    }
    if ($nativeView -match '(?i)ForwardedTo:\s*KeyKeyTSF_x64\.') {
        throw "llvm-readobj native ARM64 view unexpectedly forwards to KeyKeyTSF_x64:`n$nativeView"
    }

    if ($hybridView -notmatch '(?im)^\s*Format:\s*COFF-ARM64EC\s*$') {
        throw "llvm-readobj hybrid view missing 'Format: COFF-ARM64EC':`n$hybridView"
    }
    if ($hybridView -notmatch '(?im)^\s*DependentLoadFlags:\s*0x0*100\b') {
        throw "llvm-readobj hybrid x64/ARM64EC view missing exact 'DependentLoadFlags: 0x100' (half-view linker bug):`n$hybridView"
    }
    if ($hybridView -match '(?i)ForwardedTo:\s*KeyKeyTSF_arm64\.') {
        throw "llvm-readobj hybrid x64/ARM64EC view unexpectedly forwards to KeyKeyTSF_arm64:`n$hybridView"
    }

    foreach ($exp in $RequiredExports) {
        $esc = [regex]::Escape($exp)
        if ($nativeView -notmatch "(?is)Export\s*\{[^}]*\bName:\s*$esc\b[^}]*\bForwardedTo:\s*KeyKeyTSF_arm64\.$esc\b[^}]*\}") {
            throw "llvm-readobj native ARM64 view missing forwarder '$exp -> KeyKeyTSF_arm64.$exp':`n$nativeView"
        }
        if ($hybridView -notmatch "(?is)Export\s*\{[^}]*\bName:\s*$esc\b[^}]*\bForwardedTo:\s*KeyKeyTSF_x64\.$esc\b[^}]*\}") {
            throw "llvm-readobj hybrid x64/ARM64EC view missing forwarder '$exp -> KeyKeyTSF_x64.$exp':`n$hybridView"
        }
    }
}

function Assert-ValidPeHeaderCheckSum {
    param([Parameter(Mandatory = $true)][string]$PePath)
    if (-not (Test-Path -LiteralPath $PePath)) {
        throw "PE file missing for checksum verification: $PePath"
    }
    [byte[]]$peBytes = [System.IO.File]::ReadAllBytes($PePath)
    $len = $peBytes.Length
    if ($len -lt 0x100) {
        throw "PE buffer too small ($len bytes): $PePath"
    }
    if ($peBytes[0] -ne 0x4D -or $peBytes[1] -ne 0x5A) {
        throw "Missing DOS MZ signature in PE file: $PePath"
    }
    $peOff = [System.BitConverter]::ToInt32($peBytes, 0x3C)
    if ($peOff -lt 0 -or ($peOff + 24 + 68) -gt $len) {
        throw "PE header offset ($peOff) out of range in PE file: $PePath"
    }
    if ($peBytes[$peOff] -ne 0x50 -or $peBytes[$peOff + 1] -ne 0x45 -or $peBytes[$peOff + 2] -ne 0 -or $peBytes[$peOff + 3] -ne 0) {
        throw "Missing PE\0\0 signature in PE file: $PePath"
    }

    $chkOff = $peOff + 24 + 64
    [uint32]$headerSum = [System.BitConverter]::ToUInt32($peBytes, $chkOff)

    # Zero the 4-byte CheckSum field in our local buffer copy before RFC-1071 folding (matches TsfHotSwapInterop.ComputePeHeaderCheckSum).
    $peBytes[$chkOff] = 0
    $peBytes[$chkOff + 1] = 0
    $peBytes[$chkOff + 2] = 0
    $peBytes[$chkOff + 3] = 0

    # Use native BlockCopy -> uint16[] + exact signed Int64 DivRem (avoids PS 5.1 signed-int32 bitwise coercion bugs).
    $limit = $len - ($len % 2)
    [uint16[]]$words = New-Object uint16[] ([int]($limit / 2))
    [System.Buffer]::BlockCopy($peBytes, 0, $words, 0, $limit)
    [int64]$sum = 0L
    foreach ($w in $words) {
        $sum += $w
    }
    if (($len % 2) -ne 0) {
        $sum += [int64]$peBytes[$len - 1]
    }
    [int64]$rem16 = 0L
    while ($sum -gt 65535L) {
        $hi = [System.Math]::DivRem($sum, 65536L, [ref]$rem16)
        $sum = $rem16 + $hi
    }
    [int64]$rem32 = 0L
    [void][System.Math]::DivRem(($sum + [int64]$len), 4294967296L, [ref]$rem32)
    [uint32]$computedSum = [uint32]$rem32

    if ($headerSum -eq 0 -or $headerSum -ne $computedSum) {
        throw ("Invalid PE header CheckSum for '{0}': header=0x{1:X8}, computed=0x{2:X8} (expected non-zero /RELEASE checksum)." -f $PePath, $headerSum, $computedSum)
    }
    return $headerSum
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
            'if not "%errorlevel%"=="0" exit /b %errorlevel%',
            "popd"
        )

        $x64VcArch = Resolve-X64VcVarsArch -VsRoot $vsRootX64
        $probeX64 = Join-Path $workDir "probe_x64.exe"
        $probeX64Obj = Join-Path $workDir "arm64x_probe_x64.obj"
        Invoke-VsBatchScript -VsRoot $vsRootX64 -VcVarsArch $x64VcArch -WorkDir $workDir -ScriptName "build_probe_x64.cmd" -Lines @(
            "pushd `"$workDir`"",
            "cl /nologo /EHsc /MT /O2 /Fo:`"$probeX64Obj`" `"$probeSrc`" /Fe:`"$probeX64`"",
            'if not "%errorlevel%"=="0" exit /b %errorlevel%',
            "popd"
        )

        $unrelatedCwd = Join-Path $env:SystemRoot "Temp"
        if (-not (Test-Path -LiteralPath $unrelatedCwd)) { $unrelatedCwd = $env:TEMP }

        $runs = @(
            @{ Exe = $probeArm64; Arch = "ARM64 native"; Expected = "KeyKeyTSF_arm64.dll"; Forbidden = "KeyKeyTSF_x64.dll" },
            @{ Exe = $probeX64;   Arch = "x64 emulated"; Expected = "KeyKeyTSF_x64.dll";   Forbidden = "KeyKeyTSF_arm64.dll" }
        )
        foreach ($r in $runs) {
            $probeRes = Invoke-ExternalProcessCapture `
                -FilePath $r.Exe `
                -Arguments "`"$fwdDll`" `"$($r.Expected)`" `"$($r.Forbidden)`"" `
                -WorkingDirectory $unrelatedCwd
            if ($probeRes.ExitCode -ne 0) {
                throw "ARM64X live probe ($($r.Arch)) FAILED (exit $($probeRes.ExitCode)):`nSTDOUT: $($probeRes.StdOut)`nSTDERR: $($probeRes.StdErr)"
            }
            Write-Host "[Build-Arm64XForwarder] $($r.Arch): $($probeRes.StdOut.Trim())"
        }
        Write-Host "[Build-Arm64XForwarder] Dual-arch ARM64X verification PASSED for '$stagedRoot'."
        return
    } finally {
        Remove-Item -LiteralPath $workDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# Build mode: compile & link ARM64X pure forwarder DLL in $workDir, verify all 4 layers, then atomically commit.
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
$llvm = Resolve-LlvmToolchain -VsRoot $vsRoot
Write-Host "[Build-Arm64XForwarder] Using $($llvm.LldVersion) at '$($llvm.BinDir)' (llvm-readobj=$(if ($llvm.LlvmReadobj) { $llvm.LlvmReadobj } else { 'absent' }))"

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

    # Canonical 2-.def forwarder layout (no LIBRARY line -> avoids LNK4070; matches google/mozc + Microsoft Learn).
    $arm64FwdDef = @("EXPORTS") + ($exports | ForEach-Object { "    $_ = KeyKeyTSF_arm64.$_" })
    $x64FwdDef   = @("EXPORTS") + ($exports | ForEach-Object { "    $_ = KeyKeyTSF_x64.$_" })

    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF64_arm64.def"), $arm64FwdDef, $utf8NoBom)
    [System.IO.File]::WriteAllLines((Join-Path $workDir "KeyKeyTSF64_x64.def"), $x64FwdDef, $utf8NoBom)

    $tsfInclude = Join-Path $RepoRoot "WindowsModern\TSF"
    $genInclude = Join-Path $BuildArm64 "generated"
    $resPath = Join-Path $workDir "KeyKeyTSF.res"
    $workDll = Join-Path $workDir "KeyKeyTSF64.dll"
    $clangCl = $llvm.ClangCl
    $lldLink = $llvm.LldLink

    # Compile anchor .obj files with /MT so lld-link pulls MSVC _load_config_used for both ARM64 & ARM64EC views,
    # run lld-link /lib with /lib strictly as argv[1], and link inside $workDir (no leaked .lib/.exp in $outDir).
    Invoke-VsBatchScript -VsRoot $vsRoot -VcVarsArch $vcArch -WorkDir $workDir -ScriptName "build_arm64x.cmd" -Lines @(
        "pushd `"$workDir`"",
        "`"$clangCl`" /nologo /c /MT --target=aarch64-pc-windows-msvc /Foempty_arm64.obj empty.cpp",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "`"$clangCl`" /nologo /c /MT --target=arm64ec-pc-windows-msvc /Foempty_x64.obj empty.cpp",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "`"$lldLink`" /lib /nologo /machine:arm64 /ignore:4104 /def:KeyKeyTSF64_arm64.def /out:KeyKeyTSF64_arm64.lib",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "`"$lldLink`" /lib /nologo /machine:arm64EC /ignore:4104 /def:KeyKeyTSF64_x64.def /out:KeyKeyTSF64_x64.lib",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "rc /nologo /I`"$tsfInclude`" /I`"$genInclude`" /fo`"$resPath`" `"$tsfRc`"",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "`"$lldLink`" /nologo /dll /noentry /machine:arm64x /RELEASE /largeaddressaware /dynamicbase /highentropyva /nxcompat /dependentloadflag:0x100 /ignore:4104 /defArm64Native:KeyKeyTSF64_arm64.def /def:KeyKeyTSF64_x64.def /implib:KeyKeyTSF64.imp.lib /out:KeyKeyTSF64.dll empty_arm64.obj empty_x64.obj KeyKeyTSF64_arm64.lib KeyKeyTSF64_x64.lib KeyKeyTSF.res",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%',
        "popd"
    )

    if (-not (Test-Path -LiteralPath $workDll) -or ((Get-Item -LiteralPath $workDll).Length -le 0)) {
        throw "ARM64X forwarder link produced missing or empty file: $workDll"
    }

    # Layer 1: MSVC dumpbin ARM64X header, DependentLoadFlags=0x100, and ARM64 forwarded exports.
    $hdrCheck = Invoke-VsBatchScript -VsRoot $vsRoot -VcVarsArch $vcArch -WorkDir $workDir -ScriptName "check_headers.cmd" -CaptureOutput -Lines @(
        "dumpbin /nologo /headers /loadconfig /exports `"$workDll`"",
        'if not "%errorlevel%"=="0" exit /b %errorlevel%'
    )
    if ($hdrCheck.ExitCode -ne 0) {
        throw "dumpbin verification failed (exit $($hdrCheck.ExitCode)):`n$($hdrCheck.Output)"
    }
    Assert-DumpbinArm64XOutput -DumpText $hdrCheck.Output -RequiredExports $exports

    # Layer 2: llvm-readobj dual-view verification (ARM64 + ARM64EC/x64 DependentLoadFlags=0x100 & forwarded exports).
    $dualViewVerified = $false
    if ($llvm.LlvmReadobj) {
        $roRes = Invoke-ExternalProcessCapture `
            -FilePath $llvm.LlvmReadobj `
            -Arguments "--coff-load-config --coff-exports `"$workDll`"" `
            -WorkingDirectory $workDir
        if ($roRes.ExitCode -ne 0) {
            throw "llvm-readobj verification failed (exit $($roRes.ExitCode)):`nSTDOUT: $($roRes.StdOut)`nSTDERR: $($roRes.StdErr)"
        }
        Assert-LlvmReadobjArm64XOutput -ReadobjText $roRes.StdOut -RequiredExports $exports
        $dualViewVerified = $true
    } else {
        Write-Warning "[Build-Arm64XForwarder] llvm-readobj.exe not found; skipped dual-view static readobj check (dumpbin + live -VerifyStagedDir still enforce dual-view contracts)."
    }

    # Layer 3: Strict RFC-1071 PE header CheckSum verification (matches TsfHotSwapInterop.VerifyPeHeaderCheckSum).
    $peCheckSum = Assert-ValidPeHeaderCheckSum -PePath $workDll

    # Layer 4: Embedded VS_VERSION_INFO verification.
    $vi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($workDll)
    if ($vi.FileVersion -ne $expectedFileVer -or $vi.ProductVersion -ne $expectedProdVer) {
        throw "ARM64X forwarder FileVersionInfo mismatch: FileVersion='$($vi.FileVersion)' (expected '$expectedFileVer'), ProductVersion='$($vi.ProductVersion)' (expected '$expectedProdVer')."
    }

    [System.IO.File]::Copy($workDll, $tmpDll, $true)
    Commit-FileAtomic -TempPath $tmpDll -FinalPath $OutDll
    $sizeKb = [math]::Round((Get-Item -LiteralPath $OutDll).Length / 1KB, 1)
    $checkSumHex = ("0x{0:X8}" -f $peCheckSum)
    Write-Host "[Build-Arm64XForwarder] Built & verified ARM64X pure forwarder: $OutDll ($sizeKb KiB, FileVersion=$expectedFileVer, CheckSum=$checkSumHex, DependentLoadFlag=0x100, DualViewReadobj=$dualViewVerified)"
} finally {
    if (Test-Path -LiteralPath $tmpDll) {
        Remove-Item -LiteralPath $tmpDll -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $workDir -Recurse -Force -ErrorAction SilentlyContinue
}
