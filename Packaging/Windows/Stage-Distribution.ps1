<#
.SYNOPSIS
    Assembles the self-contained Windows 11 portable bundle (dist\KeyKeyWin), single-file GUI
    installer (dist\KeyKeyWin-Setup-<ver>.exe), portable zip, and SHA256SUMS.txt.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$BuildX64 = "",
    [string]$BuildX86 = "",
    [string]$BuildArm64 = "",
    [string]$Arm64XForwarderDll = "",
    [string]$DataDir = "",
    [string]$OutDir = "",
    [string]$ReleaseVersion = "",
    [switch]$Arm64Experimental,
    [switch]$SkipStagedSelfTests
)

$ErrorActionPreference = "Stop"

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

$scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $scriptDir "..\..")).Path }

if ([string]::IsNullOrWhiteSpace($ReleaseVersion)) {
    $cmakeTxt = Get-Content -LiteralPath (Join-Path $RepoRoot "CMakeLists.txt") -Raw -Encoding UTF8
    if ($cmakeTxt -notmatch 'project\(KeyKeyWin VERSION (\d+\.\d+\.\d+)\s') {
        throw "Unable to parse KeyKeyWin project version from CMakeLists.txt"
    }
    $ReleaseVersion = $Matches[1]
}

if (-not $BuildX64)   { $BuildX64   = Join-Path $RepoRoot "build-x64" }
if (-not $BuildX86)   { $BuildX86   = Join-Path $RepoRoot "build-x86" }
if (-not $BuildArm64) { $BuildArm64 = Join-Path $RepoRoot "build-arm64" }
if (-not $Arm64XForwarderDll) { $Arm64XForwarderDll = Join-Path $BuildArm64 "arm64x\KeyKeyTSF64.dll" }
if (-not $DataDir)    { $DataDir    = Join-Path $RepoRoot "build\data" }
if (-not $OutDir) {
    $OutDir = if ($Arm64Experimental) {
        Join-Path $RepoRoot "dist\KeyKeyWin-arm64-experimental"
    } else {
        Join-Path $RepoRoot "dist\KeyKeyWin"
    }
}
if (-not [System.IO.Path]::IsPathRooted($OutDir)) {
    $OutDir = Join-Path (Get-Location).Path $OutDir
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir).TrimEnd('\', '/')

$distRoot = Split-Path -Parent $OutDir

$genVerCs = Join-Path $BuildX64 "generated\KeyKeyVersionInfo.g.cs"
$genInstManifest = Join-Path $BuildX64 "generated\KeyKeyInstaller.app.manifest"

if ($Arm64Experimental -and (-not (Test-Path -LiteralPath $Arm64XForwarderDll) -or ((Get-Item -LiteralPath $Arm64XForwarderDll).Length -le 0))) {
    $fwdBuilder = Join-Path $RepoRoot "Tools\Build-Arm64XForwarder.ps1"
    if (-not (Test-Path -LiteralPath $fwdBuilder)) {
        throw "ARM64X forwarder builder script missing: $fwdBuilder"
    }
    & $fwdBuilder -RepoRoot $RepoRoot -BuildArm64 $BuildArm64 -OutDll $Arm64XForwarderDll
}

$requiredFiles = @(
    (Join-Path $BuildX64 "KeyKeyTSF64.dll"),
    (Join-Path $BuildX86 "KeyKeyTSF32.dll"),
    (Join-Path $BuildX64 "KeyKeyPhraseHelper.dll"),
    (Join-Path $BuildX64 "KeyKeyPreferences.exe"),
    (Join-Path $BuildX64 "KeyKeyUIHost.exe"),
    (Join-Path $BuildX64 "KeyKeyUninstall.exe"),
    $genVerCs,
    $genInstManifest,
    (Join-Path $DataDir  "Databases\KeyKeyLexicon.klm"),
    (Join-Path $scriptDir "Install-KeyKeyWin.cmd"),
    (Join-Path $scriptDir "Install-KeyKeyWin.ps1"),
    (Join-Path $scriptDir "Uninstall-KeyKeyWin.ps1"),
    (Join-Path $scriptDir "ReleaseNotes.md"),
    (Join-Path $RepoRoot "WindowsModern\Installer\TsfHotSwapInterop.cs"),
    (Join-Path $RepoRoot "LICENSE.txt"),
    (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md")
)
if ($Arm64Experimental) {
    $requiredFiles += @(
        (Join-Path $BuildArm64 "KeyKeyTSF_arm64.dll"),
        $Arm64XForwarderDll
    )
}

foreach ($f in $requiredFiles) {
    if (-not (Test-Path $f) -or ((Get-Item $f).Length -le 0)) {
        throw "Required build or attribution artifact missing or empty: $f"
    }
}

# SSOT version consistency gate: verify the 6 canonical source/doc owners + generated CMake metadata.
# All C++ RC, C# assemblies, manifests, and Install-KeyKeyWin.ps1 derive from CMakeLists.txt at build time
# and are verified below against compiled PE FileVersionInfo (zero manual 21-file churn or forced KLM recook).
$verEsc = [regex]::Escape($ReleaseVersion)
$verChecks = @(
    @{ Path = "CMakeLists.txt";                               Pattern = "project\(KeyKeyWin VERSION $verEsc " },
    @{ Path = "EngineRust\Cargo.toml";                        Pattern = "(?m)^version\s*=\s*""$verEsc""" },
    @{ Path = "EngineRust\Cargo.lock";                        Pattern = "name\s*=\s*""keykey_engine""\r?\nversion\s*=\s*""$verEsc""" },
    @{ Path = "Packaging\Windows\ReleaseNotes.md";            Pattern = "(?m)^## KeyKey for Windows 11 v$verEsc(?: \([^)\r\n]+\))?\r?$[\s\S]*^### \u7E41\u9AD4\u4E2D\u6587\r?$[\s\S]*^### English\r?$[\s\S]*KeyKeyWin-Setup-$verEsc\.exe[\s\S]*KeyKeyWin-Portable-$verEsc-win11\.zip" },
    @{ Path = "docs\CROSS_PLATFORM_SYNC.md";                  Pattern = "(?m)^## v$verEsc \(\d{4}-\d{2}-\d{2}\)\r?$" },
    @{ Path = "docs\assets\badge-release.svg";                Pattern = "aria-label=""Release: v$verEsc""[\s\S]*<title>Release: v$verEsc</title>[\s\S]*>v$verEsc</text>" }
)
foreach ($vc in $verChecks) {
    $fp = Join-Path $RepoRoot $vc.Path
    $txt = Get-Content -LiteralPath $fp -Raw -Encoding UTF8
    if ($txt -notmatch $vc.Pattern) {
        throw "SSOT version mismatch in '$($vc.Path)': expected ReleaseVersion '$ReleaseVersion' matching /$($vc.Pattern)/"
    }
}
$genVerCsTxt = Get-Content -LiteralPath $genVerCs -Raw -Encoding UTF8
if ($genVerCsTxt -notmatch "ReleaseVersion\s*=\s*""$verEsc""") {
    throw "Generated '$genVerCs' is stale (expected ReleaseVersion '$ReleaseVersion'). Re-run Build-KeyKeyWin.bat x64."
}
$genInstManifestTxt = Get-Content -LiteralPath $genInstManifest -Raw -Encoding UTF8
if ($genInstManifestTxt -notmatch "assemblyIdentity\s+version=""$verEsc\.0""") {
    throw "Generated '$genInstManifest' is stale (expected version '$ReleaseVersion.0'). Re-run Build-KeyKeyWin.bat x64."
}
$releaseNotesTxt = Get-Content -LiteralPath (Join-Path $scriptDir "ReleaseNotes.md") -Raw -Encoding UTF8
if ($releaseNotesTxt.IndexOf([char]0x2014) -ge 0) {
    throw "SSOT style mismatch in 'Packaging\Windows\ReleaseNotes.md': em-dash (U+2014) is forbidden."
}
if ($releaseNotesTxt -match '(?m)(^|\s)--(\s|$)') {
    throw "SSOT style mismatch in 'Packaging\Windows\ReleaseNotes.md': prose double-dash ('--') is forbidden."
}

function Invoke-OptionalCodeSign {
    param([string]$TargetPath)
    $pfx = $env:KEYKEY_SIGN_PFX
    $thumb = $env:KEYKEY_SIGN_THUMBPRINT
    if ([string]::IsNullOrWhiteSpace($pfx) -and [string]::IsNullOrWhiteSpace($thumb)) {
        return
    }
    $signtool = (Get-Command signtool.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -First 1)
    if (-not $signtool) {
        $sdkTool = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin" -Recurse -Filter "signtool.exe" -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -like "*\x64\signtool.exe" } | Select-Object -Last 1
        if ($sdkTool) { $signtool = $sdkTool.FullName }
    }
    if (-not $signtool) {
        throw "Signing requested via KEYKEY_SIGN_* but signtool.exe was not found."
    }
    $tsUrl = if (-not [string]::IsNullOrWhiteSpace($env:KEYKEY_SIGN_TIMESTAMP)) { $env:KEYKEY_SIGN_TIMESTAMP } else { "http://timestamp.digicert.com" }
    $signArgs = @("sign", "/fd", "SHA256", "/tr", $tsUrl, "/td", "SHA256")
    if (-not [string]::IsNullOrWhiteSpace($pfx)) {
        $signArgs += @("/f", $pfx)
        if (-not [string]::IsNullOrWhiteSpace($env:KEYKEY_SIGN_PASSWORD)) {
            $signArgs += @("/p", $env:KEYKEY_SIGN_PASSWORD)
        }
    } else {
        $signArgs += @("/sha1", $thumb)
    }
    $signArgs += $TargetPath
    & $signtool @signArgs | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "signtool.exe failed signing '$TargetPath' (exit code $LASTEXITCODE)"
    }
}

if (Test-Path $OutDir) {
    Remove-Item -Path $OutDir -Recurse -Force
}

New-Item -ItemType Directory -Path (Join-Path $OutDir "Databases") -Force | Out-Null

# Stage strictly the script-free runtime & attribution files first so KeyKeyPayload*.tar.gz inside
# KeyKeyWin-Setup-*.exe contains ZERO .cmd/.ps1/.cs files (portable scripts are added to $OutDir after packing).
# Standard mode stages exact 9 files; -Arm64Experimental stages 11 files (ARM64X KeyKeyTSF64.dll + sibling ARM64/x64 DLLs).
# Built-in Relaxhk.cin and NewYale.cin are already embedded inside Databases\KeyKeyLexicon.klm (SEC_AUX_BLOB).
if ($Arm64Experimental) {
    Copy-Item -LiteralPath $Arm64XForwarderDll -Destination (Join-Path $OutDir "KeyKeyTSF64.dll") -Force
    Copy-Item -LiteralPath (Join-Path $BuildArm64 "KeyKeyTSF_arm64.dll") -Destination (Join-Path $OutDir "KeyKeyTSF_arm64.dll") -Force
    Copy-Item -LiteralPath (Join-Path $BuildX64 "KeyKeyTSF64.dll") -Destination (Join-Path $OutDir "KeyKeyTSF_x64.dll") -Force
} else {
    Copy-Item (Join-Path $BuildX64 "KeyKeyTSF64.dll") -Destination $OutDir -Force
}
Copy-Item (Join-Path $BuildX86 "KeyKeyTSF32.dll") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyPhraseHelper.dll") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyPreferences.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyUIHost.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyUninstall.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $DataDir  "Databases\KeyKeyLexicon.klm") -Destination (Join-Path $OutDir "Databases\KeyKeyLexicon.klm") -Force
Copy-Item (Join-Path $RepoRoot "LICENSE.txt") -Destination $OutDir -Force
Copy-Item (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md") -Destination $OutDir -Force

$uninstTool = Join-Path $BuildX64 "KeyKeyUninstall.exe"
foreach ($managedExe in @("KeyKeyPreferences.exe", "KeyKeyUIHost.exe", "KeyKeyUninstall.exe")) {
    $targetExe = Join-Path $OutDir $managedExe
    & $uninstTool --stamp-pe-checksum $targetExe | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to stamp valid PE checksum on '$targetExe' (exit code $LASTEXITCODE)."
    }
}

$signTargets = if ($Arm64Experimental) {
    @("KeyKeyTSF64.dll", "KeyKeyTSF_arm64.dll", "KeyKeyTSF_x64.dll", "KeyKeyTSF32.dll", "KeyKeyPhraseHelper.dll", "KeyKeyPreferences.exe", "KeyKeyUIHost.exe", "KeyKeyUninstall.exe")
} else {
    @("KeyKeyTSF64.dll", "KeyKeyTSF32.dll", "KeyKeyPhraseHelper.dll", "KeyKeyPreferences.exe", "KeyKeyUIHost.exe", "KeyKeyUninstall.exe")
}
foreach ($binName in $signTargets) {
    Invoke-OptionalCodeSign -TargetPath (Join-Path $OutDir $binName)
}

# Build compressed script-free POSIX USTAR .tar.gz payload archive for the KKTG2026 PE EOF overlay
# (keeps Setup .text pure unpacked IL AND eliminates EOF PK\x05\x06 ZipSfx dropper classification).
$payloadTarName = if ($Arm64Experimental) { "KeyKeyPayload-arm64-experimental.tar.gz" } else { "KeyKeyPayload.tar.gz" }
$payloadTarGz = Join-Path $BuildX64 $payloadTarName
if (Test-Path $payloadTarGz) { Remove-Item -Path $payloadTarGz -Force }
& $uninstTool --pack-payload-targz $OutDir $payloadTarGz | Out-Null
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $payloadTarGz)) {
    throw "Failed to build $payloadTarName (exit code $LASTEXITCODE)."
}

# Locate C# compiler (.NET Framework 4.8 Roslyn via vswhere first for VS 2026/2022/2019, then inbox csc.exe)
$cscCandidates = @()
$vswhereExe = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhereExe) {
    $vsLatestRoot = (& $vswhereExe -latest -products * -property installationPath 2>$null | Select-Object -First 1)
    if ($vsLatestRoot) {
        $cscCandidates += (Join-Path $vsLatestRoot.Trim() "MSBuild\Current\Bin\Roslyn\csc.exe")
    }
}
$cscCandidates += @(
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Enterprise\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
)
$cscExe = $cscCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $cscExe) {
    throw "csc.exe not found; cannot build single-file Setup executable"
}

# Remove older staged files strictly within this channel (standard x64 vs experimental ARM64) so dist\ stays clean.
if ($Arm64Experimental) {
    Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Setup-*-arm64-experimental.exe" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Portable-*-arm64-experimental.zip" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    $setupOut = Join-Path $distRoot "KeyKeyWin-Setup-$ReleaseVersion-arm64-experimental.exe"
} else {
    Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Setup-*.exe" -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -notlike "*-arm64-experimental.exe" } |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Portable-*-win11.zip" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    $setupOut = Join-Path $distRoot "KeyKeyWin-Setup-$ReleaseVersion.exe"
}

$instSrc = Join-Path $RepoRoot "WindowsModern\Installer"
$prefSrc = Join-Path $RepoRoot "WindowsModern\Preferences"
$iconPath = Join-Path $RepoRoot "WindowsModern\Resources\KeyKey.ico"

$setupTmp = Join-Path $distRoot ("KeyKeyWin-Setup.tmp." + $PID + "." + [Guid]::NewGuid().ToString("N") + ".exe")
try {
    $cscArgs = @(
        "/nologo",
        "/target:winexe",
        "/platform:x64",
        "/optimize+",
        "/utf8output"
    )
    if ($cscExe -match 'Roslyn') {
        $cscArgs += "/deterministic"
    }
    if ($Arm64Experimental) {
        $cscArgs += "/define:KEYKEY_ARM64_EXPERIMENTAL"
    }
    $cscArgs += @(
        "/win32manifest:$genInstManifest",
        "/win32icon:$iconPath",
        "/resource:$iconPath,KeyKey.ico",
        "/out:$setupTmp",
        "/r:System.dll",
        "/r:System.Drawing.dll",
        "/r:System.Windows.Forms.dll",
        "/r:System.Xml.dll",
        "/r:System.IO.Compression.dll",
        "/r:System.IO.Compression.FileSystem.dll",
        $genVerCs,
        "$instSrc\KeyKeySetup.cs",
        "$instSrc\TsfHotSwapInterop.cs",
        "$prefSrc\PlistStore.cs",
        "$prefSrc\CinHelper.cs",
        "$prefSrc\WinFormsDpiHelper.cs"
    )

    $hadCscLib = Test-Path Env:\LIB
    $savedCscLib = $env:LIB
    try {
        if ($hadCscLib) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
        & $cscExe @cscArgs
        $cscExitCode = $LASTEXITCODE
    } finally {
        if ($hadCscLib) { $env:LIB = $savedCscLib }
        elseif (Test-Path Env:\LIB) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
    }
    if ($cscExitCode -ne 0) {
        throw "Failed to compile single-file setup executable: $setupOut (exit code $cscExitCode)"
    }

    # Append verified KKTG2026 PE EOF overlay ([8B "KKTG2026"][8B Int64 length][32B SHA-256][payloadTarGz])
    # strictly at EndOfLastSection so .text remains pure unpacked IL (~400 KB, entropy < 6.4) with zero ZipSfx EOCD.
    $stubBytes = [System.IO.File]::ReadAllBytes($setupTmp)
    if ($stubBytes.Length -lt 0x100 -or $stubBytes[0] -ne 0x4D -or $stubBytes[1] -ne 0x5A) {
        throw "Compiled Setup stub '$setupTmp' missing DOS MZ header."
    }
    $peOff = [System.BitConverter]::ToInt32($stubBytes, 0x3C)
    $numSec = [System.BitConverter]::ToUInt16($stubBytes, $peOff + 6)
    $optSize = [System.BitConverter]::ToUInt16($stubBytes, $peOff + 20)
    $secBase = $peOff + 24 + $optSize
    [long]$endOfSections = 0
    for ($si = 0; $si -lt $numSec; $si++) {
        $o = $secBase + ($si * 40)
        [long]$rawSize = [System.BitConverter]::ToUInt32($stubBytes, $o + 16)
        [long]$rawPtr  = [System.BitConverter]::ToUInt32($stubBytes, $o + 20)
        if ($rawSize -gt 0 -and ($rawPtr + $rawSize) -gt $endOfSections) {
            $endOfSections = $rawPtr + $rawSize
        }
    }
    if ($endOfSections -ne $stubBytes.Length) {
        throw "Unexpected trailing bytes on compiled Setup stub '$setupTmp': EndOfLastSection=$endOfSections FileLength=$($stubBytes.Length)."
    }
    $payloadBytes = [System.IO.File]::ReadAllBytes($payloadTarGz)
    $shaAlg = [System.Security.Cryptography.SHA256]::Create()
    try {
        $payloadHash = $shaAlg.ComputeHash($payloadBytes)
    } finally {
        $shaAlg.Dispose()
    }
    $magicBytes = [System.Text.Encoding]::ASCII.GetBytes("KKTG2026")
    $lenBytes = [System.BitConverter]::GetBytes([Int64]$payloadBytes.Length)
    $outFs = [System.IO.File]::Open($setupTmp, [System.IO.FileMode]::Append, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
    try {
        $outFs.Write($magicBytes, 0, $magicBytes.Length)
        $outFs.Write($lenBytes, 0, $lenBytes.Length)
        $outFs.Write($payloadHash, 0, $payloadHash.Length)
        $outFs.Write($payloadBytes, 0, $payloadBytes.Length)
        $outFs.Flush($true)
    } finally {
        $outFs.Dispose()
    }

    # Stamp valid PE header checksum AFTER appending overlay (updates only CheckSum field without truncating overlay).
    & $uninstTool --stamp-pe-checksum $setupTmp | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to stamp valid PE checksum on '$setupTmp' (exit code $LASTEXITCODE)."
    }

    Invoke-OptionalCodeSign -TargetPath $setupTmp
    Commit-FileAtomic -TempPath $setupTmp -FinalPath $setupOut
} finally {
    if (Test-Path -LiteralPath $setupTmp) {
        Remove-Item -LiteralPath $setupTmp -Force -ErrorAction SilentlyContinue
    }
}

# Compiled-PE FileVersionInfo SSOT gate: verify every staged DLL/EXE and freshly built Setup
# actually embeds the exact $ReleaseVersion compiled from CMakeLists.txt (catches stale builds).
$expectedFileVer = "$ReleaseVersion.0"
$expectedProdVer = "$ReleaseVersion-win11-2026"
$peVersionTargets = @(
    ($signTargets | ForEach-Object { Join-Path $OutDir $_ }),
    $setupOut
) | ForEach-Object { $_ }
foreach ($pePath in $peVersionTargets) {
    $vi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($pePath)
    if ($vi.FileVersion -ne $expectedFileVer -or $vi.ProductVersion -ne $expectedProdVer) {
        throw "Compiled PE version mismatch on '$pePath': FileVersion='$($vi.FileVersion)' (expected '$expectedFileVer'), ProductVersion='$($vi.ProductVersion)' (expected '$expectedProdVer'). Rebuild target architectures."
    }
}

# Build-time self-test gate: verify KKTG2026 PE EOF overlay, zero ZipSfx EOCD, SHA-256, zero-script payload, valid PE checksums,
# low section entropy, localization, .cin validation, and multi-DPI zero-clip layout. Always runs (even with -SkipStagedSelfTests).
$setupSelfTestDir = Join-Path $env:TEMP ("KeyKeySetupStageTest_" + [Guid]::NewGuid().ToString("N"))
$setupStdOut = Join-Path $env:TEMP ("KeyKeySetupStageOut_" + [Guid]::NewGuid().ToString("N") + ".txt")
$setupStdErr = Join-Path $env:TEMP ("KeyKeySetupStageErr_" + [Guid]::NewGuid().ToString("N") + ".txt")
try {
    $stProc = Start-Process -FilePath $setupOut -ArgumentList "--self-test `"$setupSelfTestDir`"" -Wait -PassThru -NoNewWindow -RedirectStandardOutput $setupStdOut -RedirectStandardError $setupStdErr
    if ($stProc.ExitCode -ne 0) {
        $errMsg = "$(Get-Content -LiteralPath $setupStdErr -Raw -ErrorAction SilentlyContinue)".Trim()
        if (-not $errMsg) {
            $errMsg = "$(Get-Content -LiteralPath $setupStdOut -Raw -ErrorAction SilentlyContinue)".Trim()
        }
        throw "Setup self-test gate FAILED (exit $($stProc.ExitCode)): $errMsg"
    }
} finally {
    Remove-Item -LiteralPath $setupSelfTestDir, $setupStdOut, $setupStdErr -Recurse -Force -ErrorAction SilentlyContinue
}

# Build-time synchronous WinExe self-test gates for staged KeyKeyUninstall.exe and KeyKeyPreferences.exe
# (PowerShell does not wait on bare /target:winexe invocations; -SkipStagedSelfTests skips only these two
# redundant runs when the caller already verified build-x64 via ctest).
if ($SkipStagedSelfTests) {
    Write-Host "[Stage-Distribution] -SkipStagedSelfTests set: skipping redundant staged KeyKeyUninstall & KeyKeyPreferences self-tests (Setup self-test already passed)."
} else {
    $stagedUninstExe = Join-Path $OutDir "KeyKeyUninstall.exe"
    $uninstSelfTestDir = Join-Path $env:TEMP ("KeyKeyUninstStageTest_" + [Guid]::NewGuid().ToString("N"))
    $uninstStdOut = Join-Path $env:TEMP ("KeyKeyUninstStageOut_" + [Guid]::NewGuid().ToString("N") + ".txt")
    $uninstStdErr = Join-Path $env:TEMP ("KeyKeyUninstStageErr_" + [Guid]::NewGuid().ToString("N") + ".txt")
    try {
        $uProc = Start-Process -FilePath $stagedUninstExe -ArgumentList "--self-test `"$uninstSelfTestDir`"" -Wait -PassThru -NoNewWindow -RedirectStandardOutput $uninstStdOut -RedirectStandardError $uninstStdErr
        if ($uProc.ExitCode -ne 0) {
            $uErr = "$(Get-Content -LiteralPath $uninstStdErr -Raw -ErrorAction SilentlyContinue)".Trim()
            if (-not $uErr) {
                $uErr = "$(Get-Content -LiteralPath $uninstStdOut -Raw -ErrorAction SilentlyContinue)".Trim()
            }
            throw "Staged KeyKeyUninstall self-test gate FAILED (exit $($uProc.ExitCode)): $uErr"
        }
    } finally {
        Remove-Item -LiteralPath $uninstSelfTestDir, $uninstStdOut, $uninstStdErr -Recurse -Force -ErrorAction SilentlyContinue
    }

    $stagedPrefExe = Join-Path $OutDir "KeyKeyPreferences.exe"
    $prefSelfTestDir = Join-Path $env:TEMP ("KeyKeyPrefStageTest_" + [Guid]::NewGuid().ToString("N"))
    $prefStdOut = Join-Path $env:TEMP ("KeyKeyPrefStageOut_" + [Guid]::NewGuid().ToString("N") + ".txt")
    $prefStdErr = Join-Path $env:TEMP ("KeyKeyPrefStageErr_" + [Guid]::NewGuid().ToString("N") + ".txt")
    $prevKeyKeyDataDir = $env:KEYKEYWIN_DATA_DIR
    try {
        $env:KEYKEYWIN_DATA_DIR = $OutDir
        $pProc = Start-Process -FilePath $stagedPrefExe -ArgumentList "--self-test `"$prefSelfTestDir`"" -Wait -PassThru -NoNewWindow -RedirectStandardOutput $prefStdOut -RedirectStandardError $prefStdErr
        if ($pProc.ExitCode -ne 0) {
            $pErr = "$(Get-Content -LiteralPath $prefStdErr -Raw -ErrorAction SilentlyContinue)".Trim()
            if (-not $pErr) {
                $pErr = "$(Get-Content -LiteralPath $prefStdOut -Raw -ErrorAction SilentlyContinue)".Trim()
            }
            throw "Staged KeyKeyPreferences self-test gate FAILED (exit $($pProc.ExitCode)): $pErr"
        }
    } finally {
        if ($null -eq $prevKeyKeyDataDir) {
            Remove-Item Env:\KEYKEYWIN_DATA_DIR -ErrorAction SilentlyContinue
        } else {
            $env:KEYKEYWIN_DATA_DIR = $prevKeyKeyDataDir
        }
        Remove-Item -LiteralPath $prefSelfTestDir, $prefStdOut, $prefStdErr -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# Build-time AST regression gate: keep Install-KeyKeyWin.ps1 Ensure-SmartCantonesePlistDefaults in lockstep with KeyKeySetup.cs.
$installPs1Path = Join-Path $scriptDir "Install-KeyKeyWin.ps1"
$parseTokens = $null
$parseErrors = $null
$installAst = [System.Management.Automation.Language.Parser]::ParseFile($installPs1Path, [ref]$parseTokens, [ref]$parseErrors)
if ($parseErrors -and $parseErrors.Count -gt 0) {
    throw "Install-KeyKeyWin.ps1 parse error: $($parseErrors[0].Message)"
}
$fnAst = $installAst.Find({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq "Ensure-SmartCantonesePlistDefaults" }, $true)
if ($null -eq $fnAst) {
    throw "Ensure-SmartCantonesePlistDefaults not found in Install-KeyKeyWin.ps1."
}
$verFnAst = $installAst.Find({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq "Resolve-KeyKeyDisplayVersion" }, $true)
if ($null -eq $verFnAst) {
    throw "Resolve-KeyKeyDisplayVersion not found in Install-KeyKeyWin.ps1."
}
. ([scriptblock]::Create($verFnAst.Extent.Text))
$resolvedInstallVer = Resolve-KeyKeyDisplayVersion -BaseDir $OutDir
if ($resolvedInstallVer -ne $ReleaseVersion) {
    throw "Install-KeyKeyWin.ps1 Resolve-KeyKeyDisplayVersion returned '$resolvedInstallVer' (expected '$ReleaseVersion')."
}
$fnDef = [scriptblock]::Create($fnAst.Extent.Text)
. $fnDef
$psSeedTestRoot = Join-Path $env:TEMP ("KeyKeyInstallSeedTest_" + [Guid]::NewGuid().ToString("N"))
try {
    $readPlistMap = {
        param([string]$path)
        [xml]$x = Get-Content -LiteralPath $path -Raw -Encoding UTF8
        $map = @{}
        $kids = @($x.SelectSingleNode("/plist/dict").ChildNodes | Where-Object { $_.NodeType -eq [System.Xml.XmlNodeType]::Element })
        for ($i = 0; $i + 1 -lt $kids.Count; $i += 2) {
            if ($kids[$i].Name -eq "key") { $map[$kids[$i].InnerText] = $kids[$i + 1].InnerText }
        }
        return $map
    }
    $freshDir = Join-Path $psSeedTestRoot "fresh"
    Ensure-SmartCantonesePlistDefaults -UserDataDir $freshDir
    $freshMap = & $readPlistMap (Join-Path $freshDir "com.keykeywin.KeyKey.SmartCantonese.plist")
    if ($freshMap["RomanizationScheme"] -ne "NewYale" -or $freshMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "false" -or $freshMap["FuzzyLazySounds"] -ne "true" -or $freshMap["EnablePhonologicalAbbreviations"] -ne "true" -or $freshMap["EnableMixedPhonologicalAbbreviations"] -ne "true" -or $freshMap.ContainsKey("EnableInitialAbbreviations")) {
        throw "Install-KeyKeyWin.ps1 fresh seed mismatch: $($freshMap | ConvertTo-Json -Compress)"
    }
    $legacyDir = Join-Path $psSeedTestRoot "legacy"
    New-Item -ItemType Directory -Path $legacyDir -Force | Out-Null
    $legacyPlist = Join-Path $legacyDir "com.keykeywin.KeyKey.SmartCantonese.plist"
    [System.IO.File]::WriteAllText($legacyPlist, '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>ShowCandidateListWithSpace</key><string>true</string><key>EnableInitialAbbreviations</key><string>true</string></dict></plist>', (New-Object System.Text.UTF8Encoding($false)))
    Ensure-SmartCantonesePlistDefaults -UserDataDir $legacyDir
    $legacyMap = & $readPlistMap $legacyPlist
    if ($legacyMap.ContainsKey("ShowCandidateListWithSpace") -or $legacyMap.ContainsKey("EnableInitialAbbreviations") -or $legacyMap["RomanizationScheme"] -ne "NewYale" -or $legacyMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "false" -or $legacyMap["FuzzyLazySounds"] -ne "true" -or $legacyMap["EnablePhonologicalAbbreviations"] -ne "true" -or $legacyMap["EnableMixedPhonologicalAbbreviations"] -ne "true") {
        throw "Install-KeyKeyWin.ps1 legacy seed mismatch: $($legacyMap | ConvertTo-Json -Compress)"
    }
    $explicitDir = Join-Path $psSeedTestRoot "explicit_false"
    New-Item -ItemType Directory -Path $explicitDir -Force | Out-Null
    $explicitPlist = Join-Path $explicitDir "com.keykeywin.KeyKey.SmartCantonese.plist"
    [System.IO.File]::WriteAllText($explicitPlist, '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>RomanizationScheme</key><string>Yale</string><key>UseSpaceAsFirstCandidateSelectionKey</key><string>true</string><key>FuzzyLazySounds</key><string>false</string><key>EnablePhonologicalAbbreviations</key><string>false</string><key>EnableMixedPhonologicalAbbreviations</key><string>false</string></dict></plist>', (New-Object System.Text.UTF8Encoding($false)))
    Ensure-SmartCantonesePlistDefaults -UserDataDir $explicitDir
    $explicitMap = & $readPlistMap $explicitPlist
    if ($explicitMap["RomanizationScheme"] -ne "Yale" -or $explicitMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "true" -or $explicitMap["FuzzyLazySounds"] -ne "false" -or $explicitMap["EnablePhonologicalAbbreviations"] -ne "false" -or $explicitMap["EnableMixedPhonologicalAbbreviations"] -ne "false" -or $explicitMap.ContainsKey("EnableInitialAbbreviations")) {
        throw "Install-KeyKeyWin.ps1 overwrote explicit user-saved SmartCantonese defaults: $($explicitMap | ConvertTo-Json -Compress)"
    }
} finally {
    Remove-Item -LiteralPath $psSeedTestRoot -Recurse -Force -ErrorAction SilentlyContinue
}

# Build-time zero-LotL, pre-compiled Assembly.Load, & %LIB% (CS1668) regression gate:
# 1. All 3 compiled C# installer sources must have ZERO PowerShell/-EncodedCommand/icacls/WSH/WMI/SearchHost references.
# 2. Install/Uninstall PowerShell scripts must never use icacls.exe, WScript.Shell, WMI Win32_Process, or SearchHost force-kills.
# 3. Portable ZIP loads KeyKeyWinNative.TsfHotSwapInterop directly from KeyKeyUninstall.exe (zero Add-Type), while
#    source-tree Invoke-KeyKeyAddType still compiles TsfHotSwapInterop.cs cleanly under LIB='%LIB%' and restores LIB.
foreach ($csGateFile in @("KeyKeySetup.cs", "KeyKeyUninstall.cs", "TsfHotSwapInterop.cs")) {
    $csGateTxt = Get-Content -LiteralPath (Join-Path $instSrc $csGateFile) -Raw -Encoding UTF8
    if ($csGateTxt -match 'powershell\.exe|-EncodedCommand|-ExecutionPolicy|RunHiddenPowerShell|icacls\.exe|RunIcacls|WScript\.Shell|Get-CimInstance|SearchHost') {
        throw "Zero-LotL gate FAILED: WindowsModern\Installer\$csGateFile contains a forbidden scripting/icacls/WSH/WMI/SearchHost reference ($($Matches[0]))."
    }
}
foreach ($psGateFile in @("Install-KeyKeyWin.ps1", "Uninstall-KeyKeyWin.ps1")) {
    $psGatePath = Join-Path $scriptDir $psGateFile
    $psGateTxt = Get-Content -LiteralPath $psGatePath -Raw -Encoding UTF8
    if ($psGateTxt -match 'icacls\.exe|WScript\.Shell|Get-CimInstance|Invoke-CimMethod|Restart-StaleKeyKeySearchHost') {
        throw "Zero-LotL gate FAILED: Packaging\Windows\$psGateFile contains a forbidden icacls/WSH/WMI/SearchHost reference ($($Matches[0]))."
    }
    $pt = $null; $pe = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile($psGatePath, [ref]$pt, [ref]$pe)
    if ($pe -and $pe.Count -gt 0) {
        throw "PowerShell syntax error in Packaging\Windows\${psGateFile}: $($pe[0].Message)"
    }
}

# Add Portable CLI scripts to $OutDir AFTER KeyKeyPayload.tar.gz was created (and WITHOUT TsfHotSwapInterop.cs).
Copy-Item (Join-Path $scriptDir "Install-KeyKeyWin.cmd") -Destination $OutDir -Force
Copy-Item (Join-Path $scriptDir "Install-KeyKeyWin.ps1") -Destination $OutDir -Force
Copy-Item (Join-Path $scriptDir "Uninstall-KeyKeyWin.ps1") -Destination $OutDir -Force

$libSmokeScript = Join-Path $env:TEMP ("KeyKeyLibSmoke_" + [Guid]::NewGuid().ToString("N") + ".ps1")
try {
    $smokeBody = @'
param([string]$InstallPs1, [string]$InteropCs, [string]$Mode, [string]$UninstExe)
$ErrorActionPreference = 'Stop'
if ($env:LIB -ne '%LIB%') { throw "Smoke test expected LIB='%LIB%', got '$env:LIB'" }
if ($Mode -eq 'AssemblyLoad') {
    [void][System.Reflection.Assembly]::Load([System.IO.File]::ReadAllBytes($UninstExe))
    if (-not ('KeyKeyWinNative.TsfHotSwapInterop' -as [type]) -or -not ('KeyKeyWinNative.PendingFileOps' -as [type])) {
        throw 'KeyKeyUninstall.exe Assembly.Load did not expose KeyKeyWinNative types'
    }
    if ($env:LIB -ne '%LIB%') { throw "Assembly.Load unexpectedly altered LIB: '$env:LIB'" }
    exit 0
}
$t = $null; $e = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($InstallPs1, [ref]$t, [ref]$e)
if ($e -and $e.Count -gt 0) { throw "Parse error in $InstallPs1" }
$fn = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Invoke-KeyKeyAddType' }, $true)
if ($null -eq $fn) { throw "Invoke-KeyKeyAddType not found in $InstallPs1" }
. ([scriptblock]::Create($fn.Extent.Text))
Invoke-KeyKeyAddType { Add-Type -Path $InteropCs }
if (-not ('KeyKeyWinNative.TsfHotSwapInterop' -as [type]) -or -not ('KeyKeyWinNative.PendingFileOps' -as [type])) {
    throw 'TsfHotSwapInterop failed to load under LIB=%LIB%'
}
if ($env:LIB -ne '%LIB%') { throw "Invoke-KeyKeyAddType failed to restore LIB='%LIB%'; got '$env:LIB'" }
'@
    [System.IO.File]::WriteAllText($libSmokeScript, $smokeBody, (New-Object System.Text.UTF8Encoding($false)))
    $psExeSmoke = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
    if (-not (Test-Path -LiteralPath $psExeSmoke)) { $psExeSmoke = "powershell.exe" }
    foreach ($smokeMode in @("AssemblyLoad", "SourceAddType")) {
        $smokePsi = New-Object System.Diagnostics.ProcessStartInfo
        $smokePsi.FileName = $psExeSmoke
        $smokePsi.Arguments = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$libSmokeScript`" -InstallPs1 `"$installPs1Path`" -InteropCs `"$(Join-Path $instSrc 'TsfHotSwapInterop.cs')`" -Mode `"$smokeMode`" -UninstExe `"$(Join-Path $OutDir 'KeyKeyUninstall.exe')`""
        $smokePsi.UseShellExecute = $false
        $smokePsi.CreateNoWindow = $true
        $smokePsi.RedirectStandardOutput = $true
        $smokePsi.RedirectStandardError = $true
        $smokePsi.EnvironmentVariables["LIB"] = "%LIB%"
        $smokeProc = [System.Diagnostics.Process]::Start($smokePsi)
        try {
            $smokeErrTask = $smokeProc.StandardError.ReadToEndAsync()
            $smokeOut = $smokeProc.StandardOutput.ReadToEnd()
            $smokeProc.WaitForExit()
            $smokeErr = $smokeErrTask.GetAwaiter().GetResult()
            if ($smokeProc.ExitCode -ne 0) {
                $detail = if (-not [string]::IsNullOrWhiteSpace($smokeErr)) { $smokeErr.Trim() } else { $smokeOut.Trim() }
                throw "LIB='%LIB%' smoke gate ($smokeMode) FAILED (exit $($smokeProc.ExitCode)): $detail"
            }
        } finally {
            $smokeProc.Dispose()
        }
    }
} finally {
    Remove-Item -LiteralPath $libSmokeScript -Force -ErrorAction SilentlyContinue
}

# Package portable zip archive, release notes, & SHA256SUMS atomically (companions before completion manifest).
$hadStageLib = Test-Path Env:\LIB
$savedStageLib = $env:LIB
try {
    if ($hadStageLib) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
} finally {
    if ($hadStageLib) { $env:LIB = $savedStageLib }
    elseif (Test-Path Env:\LIB) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
}
$portableZip = if ($Arm64Experimental) {
    Join-Path $distRoot "KeyKeyWin-Portable-$ReleaseVersion-arm64-experimental.zip"
} else {
    Join-Path $distRoot "KeyKeyWin-Portable-$ReleaseVersion-win11.zip"
}
$portableTmp = Join-Path $distRoot ("KeyKeyWin-Portable.tmp." + $PID + "." + [Guid]::NewGuid().ToString("N") + ".zip")
try {
    [System.IO.Compression.ZipFile]::CreateFromDirectory($OutDir, $portableTmp, [System.IO.Compression.CompressionLevel]::Optimal, $true)
    Commit-FileAtomic -TempPath $portableTmp -FinalPath $portableZip
} finally {
    if (Test-Path -LiteralPath $portableTmp) {
        Remove-Item -LiteralPath $portableTmp -Force -ErrorAction SilentlyContinue
    }
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$notesOut = if ($Arm64Experimental) {
    Join-Path $distRoot "ReleaseNotes-arm64-experimental.md"
} else {
    Join-Path $distRoot "ReleaseNotes.md"
}
$notesTmp = Join-Path $distRoot ("ReleaseNotes.tmp." + $PID + "." + [Guid]::NewGuid().ToString("N") + ".md")
try {
    if ($Arm64Experimental) {
        $expNotes = @'
## KeyKey for Windows 11 v__VER__ (Experimental ARM64 / Unofficial)

> **重要提示 / Important Notice:** 此版本為 **Windows 11 on ARM (ARM64) 實驗性預覽版（非官方支援）**。作者並無 Windows ARM64 實體機可供本地測試，此實驗版本**不會如正式 x64 版本般頻繁更新**。如使用標準 Intel / AMD x64 電腦，請改為下載 [最新正式版](https://github.com/keithligh/KeyKeyWin/releases/latest)。
>
> This is an **Experimental / Unofficial Windows 11 on ARM (ARM64) Pre-release**. The author does not own Windows on ARM hardware for local testing, and **this experimental build will not be updated as frequently as official x64 releases**. Standard Intel / AMD x64 PCs must download the [latest stable x64 release](https://github.com/keithligh/KeyKeyWin/releases/latest) instead.

### 繁體中文

- **架構說明（ARM64X 純轉發器）：**
  - 原生 ARM64 應用程式（包括 Windows 11 開始功能表、設定、新版記事本、Edge ARM64 與 Office ARM64）會載入原生編譯的 `KeyKeyTSF_arm64.dll`（透過 ARM64X `KeyKeyTSF64.dll` 轉發）。
  - 模擬執行的 x64 應用程式與 WOW64 x86 應用程式會自動轉發至 `KeyKeyTSF_x64.dll` 與 `KeyKeyTSF32.dll`。
  - 標準 x64 電腦若誤執行本安裝程式，將自動阻擋並提示改用標準 x64 安裝檔。
- **誠邀社群測試與回饋：**
  - 歡迎擁有 Snapdragon / ARM64 Windows 11 電腦的用戶與貢獻者協助測試日常輸入、UWP / 開始功能表 / 記事本 / 瀏覽器與升級／解除安裝流程，並於 [GitHub Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48) 分享測試結果或提交 PR。
- **安裝後請重新啟動 Windows：** 安裝完成後請重新啟動電腦，再按 `Win + Space` 切換至 KeyKey。

### English

- **Architecture (ARM64X Pure Forwarder):**
  - Native ARM64 apps (including Windows 11 Start Menu, Settings, New Notepad, Edge ARM64, and Office ARM64) load native `KeyKeyTSF_arm64.dll` through the ARM64X `KeyKeyTSF64.dll` forwarder.
  - Emulated x64 and WOW64 x86 apps transparently route to `KeyKeyTSF_x64.dll` and `KeyKeyTSF32.dll`.
  - Standard x64 PCs are blocked fail-closed with a prompt to download the official x64 installer.
- **Community Testers & Contributors Welcome:**
  - If you run Windows 11 on ARM (Snapdragon / ARM64), please test typing across Start Menu, Settings, Notepad, browsers, Office, and uninstall/upgrade flows, and share your findings or PRs on [GitHub Issue #48](https://github.com/keithligh/KeyKeyWin/issues/48).
- **Reboot Required After Install:** Please reboot Windows after installation completes, then press `Win + Space` to select KeyKey.

### 下載與校驗 / Downloads & Checksums

- **Experimental ARM64 Installer:** `KeyKeyWin-Setup-__VER__-arm64-experimental.exe` (Windows 11 on ARM64 only)
- **Experimental ARM64 Portable ZIP:** `KeyKeyWin-Portable-__VER__-arm64-experimental.zip`
- **Checksums:** `SHA256SUMS-arm64-experimental.txt`

KeyKeyWin created by Keith Li, follow me on [LinkedIn](https://www.linkedin.com/in/keithlihk/) or [keithli.com](https://keithli.com/). MIT License.
'@.Replace("__VER__", $ReleaseVersion)
        [System.IO.File]::WriteAllText($notesTmp, $expNotes, $utf8NoBom)
    } else {
        Copy-Item -LiteralPath (Join-Path $scriptDir "ReleaseNotes.md") -Destination $notesTmp -Force
    }
    Commit-FileAtomic -TempPath $notesTmp -FinalPath $notesOut
} finally {
    if (Test-Path -LiteralPath $notesTmp) {
        Remove-Item -LiteralPath $notesTmp -Force -ErrorAction SilentlyContinue
    }
}

$shaPath = if ($Arm64Experimental) {
    Join-Path $distRoot "SHA256SUMS-arm64-experimental.txt"
} else {
    Join-Path $distRoot "SHA256SUMS.txt"
}
$shaTmp = Join-Path $distRoot ("SHA256SUMS.tmp." + $PID + "." + [Guid]::NewGuid().ToString("N") + ".txt")
try {
    $shaLines = @()
    foreach ($artifact in @($setupOut, $portableZip)) {
        $hash = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
        $shaLines += "$hash  $(Split-Path -Leaf $artifact)"
    }
    [System.IO.File]::WriteAllLines($shaTmp, $shaLines, $utf8NoBom)
    Commit-FileAtomic -TempPath $shaTmp -FinalPath $shaPath
} finally {
    if (Test-Path -LiteralPath $shaTmp) {
        Remove-Item -LiteralPath $shaTmp -Force -ErrorAction SilentlyContinue
    }
}

Write-Host "[Stage-Distribution] Staged Windows 11 bundle at: $OutDir"
Write-Host "[Stage-Distribution] Built single-file GUI installer: $setupOut ($([math]::Round((Get-Item $setupOut).Length / 1MB, 2)) MiB)"
Write-Host "[Stage-Distribution] Built portable release archive:  $portableZip ($([math]::Round((Get-Item $portableZip).Length / 1MB, 2)) MiB)"
Get-ChildItem $OutDir -Recurse | Where-Object { -not $_.PSIsContainer } | Select-Object FullName, Length | Format-Table -AutoSize
