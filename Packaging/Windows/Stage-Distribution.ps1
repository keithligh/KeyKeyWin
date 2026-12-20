<#
.SYNOPSIS
    Assembles the self-contained Windows 11 portable bundle (dist\KeyKeyWin), single-file GUI
    installer (dist\KeyKeyWin-Setup-1.0.18.exe), portable zip, and SHA256SUMS.txt.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$BuildX64 = "",
    [string]$BuildX86 = "",
    [string]$DataDir = "",
    [string]$OutDir = "",
    [string]$ReleaseVersion = "1.0.18"
)

$ErrorActionPreference = "Stop"

$scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $scriptDir "..\..")).Path }

if (-not $BuildX64) { $BuildX64 = Join-Path $RepoRoot "build-x64" }
if (-not $BuildX86) { $BuildX86 = Join-Path $RepoRoot "build-x86" }
if (-not $DataDir)  { $DataDir  = Join-Path $RepoRoot "build\data" }
if (-not $OutDir)   { $OutDir   = Join-Path $RepoRoot "dist\KeyKeyWin" }
if (-not [System.IO.Path]::IsPathRooted($OutDir)) {
    $OutDir = Join-Path (Get-Location).Path $OutDir
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir).TrimEnd('\', '/')

$distRoot = Split-Path -Parent $OutDir

$requiredFiles = @(
    (Join-Path $BuildX64 "KeyKeyTSF64.dll"),
    (Join-Path $BuildX86 "KeyKeyTSF32.dll"),
    (Join-Path $BuildX64 "KeyKeyPhraseHelper.dll"),
    (Join-Path $BuildX64 "KeyKeyPreferences.exe"),
    (Join-Path $BuildX64 "KeyKeyUIHost.exe"),
    (Join-Path $BuildX64 "KeyKeyUninstall.exe"),
    (Join-Path $DataDir  "Databases\KeyKeyLexicon.klm"),
    (Join-Path $RepoRoot "DataTables\Relaxhk.cin"),
    (Join-Path $RepoRoot "DataTables\NewYale.cin"),
    (Join-Path $scriptDir "Install-KeyKeyWin.cmd"),
    (Join-Path $scriptDir "Install-KeyKeyWin.ps1"),
    (Join-Path $scriptDir "Uninstall-KeyKeyWin.ps1"),
    (Join-Path $scriptDir "ReleaseNotes.md"),
    (Join-Path $RepoRoot "WindowsModern\Installer\TsfHotSwapInterop.cs"),
    (Join-Path $RepoRoot "LICENSE.txt"),
    (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md")
)

foreach ($f in $requiredFiles) {
    if (-not (Test-Path $f) -or ((Get-Item $f).Length -le 0)) {
        throw "Required build or attribution artifact missing or empty: $f"
    }
}

# SSOT version consistency gate: fail staging if ANY of the 21 version owners or sync ledgers drifts from $ReleaseVersion.
$verEsc = [regex]::Escape($ReleaseVersion)
$verCommaEsc = [regex]::Escape((($ReleaseVersion -replace '\.', ',') + ",0"))
$verChecks = @(
    @{ Path = "CMakeLists.txt";                               Pattern = "project\(KeyKeyWin VERSION $verEsc " },
    @{ Path = "EngineRust\Cargo.toml";                        Pattern = "(?m)^version\s*=\s*""$verEsc""" },
    @{ Path = "EngineRust\Cargo.lock";                        Pattern = "name\s*=\s*""keykey_engine""\r?\nversion\s*=\s*""$verEsc""" },
    @{ Path = "EngineRust\src\bin\cooker.rs";                 Pattern = """$verEsc-win11-2026""" },
    @{ Path = "EngineRust\src\klm.rs";                        Pattern = "String::from\(""$verEsc-win11""\)" },
    @{ Path = "Tools\BuildDatabase.py";                       Pattern = "default=""$verEsc-win11-2026""" },
    @{ Path = "Packaging\Windows\Install-KeyKeyWin.ps1";      Pattern = '\$installDisplayVersion\s*=\s*"' + $verEsc + '"' },
    @{ Path = "Packaging\Windows\Stage-Distribution.ps1";     Pattern = "\[string\]\`$ReleaseVersion\s*=\s*""$verEsc""" },
    @{ Path = "Packaging\Windows\ReleaseNotes.md";            Pattern = "(?m)^## KeyKey for Windows 11 v$verEsc\r?$[\s\S]*^### \u7E41\u9AD4\u4E2D\u6587\r?$[\s\S]*^### English\r?$[\s\S]*KeyKeyWin-Setup-$verEsc\.exe[\s\S]*KeyKeyWin-Portable-$verEsc-win11\.zip" },
    @{ Path = "WindowsModern\Core\KeyKeyPhraseHelper.rc";     Pattern = "FILEVERSION $verCommaEsc[\s\S]*PRODUCTVERSION $verCommaEsc[\s\S]*""FileVersion"",\s*""$verEsc\.0""[\s\S]*""ProductVersion"",\s*""$verEsc-win11-2026""" },
    @{ Path = "WindowsModern\TSF\KeyKeyTSF.rc";               Pattern = "FILEVERSION $verCommaEsc[\s\S]*PRODUCTVERSION $verCommaEsc[\s\S]*""FileVersion"",\s*""$verEsc\.0""[\s\S]*""ProductVersion"",\s*""$verEsc-win11-2026""" },
    @{ Path = "WindowsModern\TSF\KeyKeyUIHost.rc";            Pattern = "FILEVERSION $verCommaEsc[\s\S]*PRODUCTVERSION $verCommaEsc[\s\S]*""FileVersion"",\s*""$verEsc\.0""[\s\S]*""ProductVersion"",\s*""$verEsc-win11-2026""" },
    @{ Path = "WindowsModern\TSF\KeyKeyUIHost.manifest";      Pattern = "assemblyIdentity\s+version=""$verEsc\.0""" },
    @{ Path = "WindowsModern\Installer\KeyKeySetup.cs";       Pattern = "AssemblyVersion\(""$verEsc\.0""\)[\s\S]*AssemblyFileVersion\(""$verEsc\.0""\)[\s\S]*AssemblyInformationalVersion\(""$verEsc-win11-2026""\)[\s\S]*const string ReleaseVersion\s*=\s*""$verEsc""" },
    @{ Path = "WindowsModern\Installer\KeyKeyUninstall.cs";   Pattern = "AssemblyVersion\(""$verEsc\.0""\)[\s\S]*AssemblyFileVersion\(""$verEsc\.0""\)[\s\S]*AssemblyInformationalVersion\(""$verEsc-win11-2026""\)" },
    @{ Path = "WindowsModern\Installer\app.manifest";         Pattern = "assemblyIdentity\s+version=""$verEsc\.0""" },
    @{ Path = "WindowsModern\Preferences\Program.cs";         Pattern = "AssemblyVersion\(""$verEsc\.0""\)[\s\S]*AssemblyFileVersion\(""$verEsc\.0""\)[\s\S]*AssemblyInformationalVersion\(""$verEsc-win11-2026""\)" },
    @{ Path = "WindowsModern\Preferences\app.manifest";       Pattern = "assemblyIdentity\s+version=""$verEsc\.0""" },
    @{ Path = "WindowsModern\Preferences\PreferencesForm.cs"; Pattern = "Text\s*=\s*""KeyKey  $verEsc""" },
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
New-Item -ItemType Directory -Path (Join-Path $OutDir "DataTables") -Force | Out-Null

Copy-Item (Join-Path $BuildX64 "KeyKeyTSF64.dll") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX86 "KeyKeyTSF32.dll") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyPhraseHelper.dll") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyPreferences.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyUIHost.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $BuildX64 "KeyKeyUninstall.exe") -Destination $OutDir -Force
Copy-Item (Join-Path $DataDir  "Databases\KeyKeyLexicon.klm") -Destination (Join-Path $OutDir "Databases\KeyKeyLexicon.klm") -Force
Copy-Item (Join-Path $RepoRoot "DataTables\Relaxhk.cin") -Destination (Join-Path $OutDir "DataTables\Relaxhk.cin") -Force
Copy-Item (Join-Path $RepoRoot "DataTables\NewYale.cin") -Destination (Join-Path $OutDir "DataTables\NewYale.cin") -Force

Copy-Item (Join-Path $scriptDir "Install-KeyKeyWin.cmd") -Destination $OutDir -Force
Copy-Item (Join-Path $scriptDir "Install-KeyKeyWin.ps1") -Destination $OutDir -Force
Copy-Item (Join-Path $scriptDir "Uninstall-KeyKeyWin.ps1") -Destination $OutDir -Force
Copy-Item (Join-Path $RepoRoot "WindowsModern\Installer\TsfHotSwapInterop.cs") -Destination $OutDir -Force
Copy-Item (Join-Path $RepoRoot "LICENSE.txt") -Destination $OutDir -Force
Copy-Item (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md") -Destination $OutDir -Force

foreach ($binName in @("KeyKeyTSF64.dll", "KeyKeyTSF32.dll", "KeyKeyPhraseHelper.dll", "KeyKeyPreferences.exe", "KeyKeyUIHost.exe", "KeyKeyUninstall.exe")) {
    Invoke-OptionalCodeSign -TargetPath (Join-Path $OutDir $binName)
}

# Build compressed embedded payload archive for the single-file GUI installer.
$hadStageLib = Test-Path Env:\LIB
$savedStageLib = $env:LIB
try {
    if ($hadStageLib) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
} finally {
    if ($hadStageLib) { $env:LIB = $savedStageLib }
    elseif (Test-Path Env:\LIB) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
}
$payloadZip = Join-Path $BuildX64 "KeyKeyPayload.zip"
if (Test-Path $payloadZip) { Remove-Item -Path $payloadZip -Force }
[System.IO.Compression.ZipFile]::CreateFromDirectory($OutDir, $payloadZip, [System.IO.Compression.CompressionLevel]::Optimal, $false)

# Locate C# compiler (.NET Framework 4.8 Roslyn / inbox csc.exe)
$cscCandidates = @(
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Enterprise\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe",
    "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
)
$cscExe = $cscCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $cscExe) {
    throw "csc.exe not found; cannot build single-file KeyKeyWin-Setup-$ReleaseVersion.exe"
}

# Remove any older staged Setup/Portable version files so dist\ stays single-version SSOT.
Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Setup-*.exe" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
Get-ChildItem -LiteralPath $distRoot -Filter "KeyKeyWin-Portable-*-win11.zip" -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue

$setupOut = Join-Path $distRoot "KeyKeyWin-Setup-$ReleaseVersion.exe"
if (Test-Path $setupOut) { Remove-Item -Path $setupOut -Force }

$instSrc = Join-Path $RepoRoot "WindowsModern\Installer"
$prefSrc = Join-Path $RepoRoot "WindowsModern\Preferences"
$iconPath = Join-Path $RepoRoot "WindowsModern\Resources\KeyKey.ico"

$hadCscLib = Test-Path Env:\LIB
$savedCscLib = $env:LIB
try {
    if ($hadCscLib) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
    & $cscExe `
        /nologo `
        /target:winexe `
        /platform:x64 `
        /optimize+ `
        /utf8output `
        "/win32manifest:$instSrc\app.manifest" `
        "/win32icon:$iconPath" `
        "/resource:$iconPath,KeyKey.ico" `
        "/resource:$payloadZip,KeyKeyPayload.zip" `
        "/out:$setupOut" `
        /r:System.dll `
        /r:System.Drawing.dll `
        /r:System.Windows.Forms.dll `
        /r:System.Xml.dll `
        /r:System.IO.Compression.dll `
        /r:System.IO.Compression.FileSystem.dll `
        "$instSrc\KeyKeySetup.cs" `
        "$instSrc\TsfHotSwapInterop.cs" `
        "$prefSrc\PlistStore.cs" `
        "$prefSrc\CinHelper.cs" `
        "$prefSrc\WinFormsDpiHelper.cs"
    $cscExitCode = $LASTEXITCODE
} finally {
    if ($hadCscLib) { $env:LIB = $savedCscLib }
    elseif (Test-Path Env:\LIB) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
}
if ($cscExitCode -ne 0) {
    throw "Failed to compile single-file setup executable: $setupOut (exit code $cscExitCode)"
}

# Build-time self-test gate: verify embedded payload, localization, .cin validation, and multi-DPI zero-clip layout.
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
    if ($freshMap["RomanizationScheme"] -ne "NewYale" -or $freshMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "true" -or $freshMap["FuzzyLazySounds"] -ne "false" -or $freshMap["EnablePhonologicalAbbreviations"] -ne "false" -or $freshMap.ContainsKey("EnableInitialAbbreviations")) {
        throw "Install-KeyKeyWin.ps1 fresh seed mismatch: $($freshMap | ConvertTo-Json -Compress)"
    }
    $legacyDir = Join-Path $psSeedTestRoot "legacy"
    New-Item -ItemType Directory -Path $legacyDir -Force | Out-Null
    $legacyPlist = Join-Path $legacyDir "com.keykeywin.KeyKey.SmartCantonese.plist"
    [System.IO.File]::WriteAllText($legacyPlist, '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>ShowCandidateListWithSpace</key><string>true</string><key>EnableInitialAbbreviations</key><string>true</string></dict></plist>', (New-Object System.Text.UTF8Encoding($false)))
    Ensure-SmartCantonesePlistDefaults -UserDataDir $legacyDir
    $legacyMap = & $readPlistMap $legacyPlist
    if ($legacyMap.ContainsKey("ShowCandidateListWithSpace") -or $legacyMap.ContainsKey("EnableInitialAbbreviations") -or $legacyMap["RomanizationScheme"] -ne "NewYale" -or $legacyMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "true" -or $legacyMap["FuzzyLazySounds"] -ne "false" -or $legacyMap["EnablePhonologicalAbbreviations"] -ne "false") {
        throw "Install-KeyKeyWin.ps1 legacy seed mismatch: $($legacyMap | ConvertTo-Json -Compress)"
    }
    $explicitDir = Join-Path $psSeedTestRoot "explicit_true"
    New-Item -ItemType Directory -Path $explicitDir -Force | Out-Null
    $explicitPlist = Join-Path $explicitDir "com.keykeywin.KeyKey.SmartCantonese.plist"
    [System.IO.File]::WriteAllText($explicitPlist, '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>RomanizationScheme</key><string>Yale</string><key>UseSpaceAsFirstCandidateSelectionKey</key><string>false</string><key>FuzzyLazySounds</key><string>true</string><key>EnablePhonologicalAbbreviations</key><string>true</string></dict></plist>', (New-Object System.Text.UTF8Encoding($false)))
    Ensure-SmartCantonesePlistDefaults -UserDataDir $explicitDir
    $explicitMap = & $readPlistMap $explicitPlist
    if ($explicitMap["RomanizationScheme"] -ne "Yale" -or $explicitMap["UseSpaceAsFirstCandidateSelectionKey"] -ne "false" -or $explicitMap["FuzzyLazySounds"] -ne "true" -or $explicitMap["EnablePhonologicalAbbreviations"] -ne "true" -or $explicitMap.ContainsKey("EnableInitialAbbreviations")) {
        throw "Install-KeyKeyWin.ps1 overwrote explicit user-saved SmartCantonese defaults: $($explicitMap | ConvertTo-Json -Compress)"
    }
} finally {
    Remove-Item -LiteralPath $psSeedTestRoot -Recurse -Force -ErrorAction SilentlyContinue
}

# Build-time zero-LotL & %LIB% (CS1668) regression gate:
# 1. KeyKeySetup.cs must execute machine installation directly in compiled C# (zero PowerShell/WSH/WMI/SearchHost kills).
# 2. Install/Uninstall PowerShell scripts must never use WScript.Shell, WMI Win32_Process, or SearchHost force-kills.
# 3. Install-KeyKeyWin.ps1 Invoke-KeyKeyAddType must compile TsfHotSwapInterop.cs cleanly when LIB='%LIB%' and restore LIB.
$setupCsTxt = Get-Content -LiteralPath (Join-Path $instSrc "KeyKeySetup.cs") -Raw -Encoding UTF8
if ($setupCsTxt -match 'powershell\.exe|-ExecutionPolicy|RunHiddenPowerShell|WScript\.Shell|Get-CimInstance|SearchHost') {
    throw "Zero-LotL gate FAILED: WindowsModern\Installer\KeyKeySetup.cs contains a forbidden scripting/WSH/WMI/SearchHost reference ($($Matches[0]))."
}
foreach ($psGateFile in @("Install-KeyKeyWin.ps1", "Uninstall-KeyKeyWin.ps1")) {
    $psGateTxt = Get-Content -LiteralPath (Join-Path $scriptDir $psGateFile) -Raw -Encoding UTF8
    if ($psGateTxt -match 'WScript\.Shell|Get-CimInstance|Invoke-CimMethod|Restart-StaleKeyKeySearchHost') {
        throw "Zero-LotL gate FAILED: Packaging\Windows\$psGateFile contains a forbidden WSH/WMI/SearchHost reference ($($Matches[0]))."
    }
}
$libSmokeScript = Join-Path $env:TEMP ("KeyKeyLibSmoke_" + [Guid]::NewGuid().ToString("N") + ".ps1")
try {
    $smokeBody = @'
param([string]$InstallPs1, [string]$InteropCs)
$ErrorActionPreference = 'Stop'
if ($env:LIB -ne '%LIB%') { throw "Smoke test expected LIB='%LIB%', got '$env:LIB'" }
$t = $null; $e = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($InstallPs1, [ref]$t, [ref]$e)
if ($e -and $e.Count -gt 0) { throw "Parse error in $InstallPs1" }
$fn = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Invoke-KeyKeyAddType' }, $true)
if ($null -eq $fn) { throw "Invoke-KeyKeyAddType not found in $InstallPs1" }
. ([scriptblock]::Create($fn.Extent.Text))
Invoke-KeyKeyAddType { Add-Type -Path $InteropCs }
if (-not ('KeyKeyWinNative.TsfHotSwapInterop' -as [type])) { throw 'TsfHotSwapInterop failed to load under LIB=%LIB%' }
if ($env:LIB -ne '%LIB%') { throw "Invoke-KeyKeyAddType failed to restore LIB='%LIB%'; got '$env:LIB'" }
'@
    [System.IO.File]::WriteAllText($libSmokeScript, $smokeBody, (New-Object System.Text.UTF8Encoding($false)))
    $psExeSmoke = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
    if (-not (Test-Path -LiteralPath $psExeSmoke)) { $psExeSmoke = "powershell.exe" }
    $smokePsi = New-Object System.Diagnostics.ProcessStartInfo
    $smokePsi.FileName = $psExeSmoke
    $smokePsi.Arguments = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$libSmokeScript`" -InstallPs1 `"$installPs1Path`" -InteropCs `"$(Join-Path $instSrc 'TsfHotSwapInterop.cs')`""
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
            throw "LIB='%LIB%' CS1668 smoke gate FAILED (exit $($smokeProc.ExitCode)): $detail"
        }
    } finally {
        $smokeProc.Dispose()
    }
} finally {
    Remove-Item -LiteralPath $libSmokeScript -Force -ErrorAction SilentlyContinue
}

Invoke-OptionalCodeSign -TargetPath $setupOut

# Package portable zip archive & SHA256SUMS.txt for GitHub Releases
$portableZip = Join-Path $distRoot "KeyKeyWin-Portable-$ReleaseVersion-win11.zip"
if (Test-Path $portableZip) { Remove-Item -Path $portableZip -Force }
[System.IO.Compression.ZipFile]::CreateFromDirectory($OutDir, $portableZip, [System.IO.Compression.CompressionLevel]::Optimal, $true)

$shaPath = Join-Path $distRoot "SHA256SUMS.txt"
$shaLines = @()
foreach ($artifact in @($setupOut, $portableZip)) {
    $hash = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
    $shaLines += "$hash  $(Split-Path -Leaf $artifact)"
}
[System.IO.File]::WriteAllLines($shaPath, $shaLines, (New-Object System.Text.UTF8Encoding($false)))
Copy-Item -LiteralPath (Join-Path $scriptDir "ReleaseNotes.md") -Destination (Join-Path $distRoot "ReleaseNotes.md") -Force

Write-Host "[Stage-Distribution] Staged Windows 11 bundle at: $OutDir"
Write-Host "[Stage-Distribution] Built single-file GUI installer: $setupOut ($([math]::Round((Get-Item $setupOut).Length / 1MB, 2)) MiB)"
Write-Host "[Stage-Distribution] Built portable release archive:  $portableZip ($([math]::Round((Get-Item $portableZip).Length / 1MB, 2)) MiB)"
Get-ChildItem $OutDir -Recurse | Where-Object { -not $_.PSIsContainer } | Select-Object FullName, Length | Format-Table -AutoSize
