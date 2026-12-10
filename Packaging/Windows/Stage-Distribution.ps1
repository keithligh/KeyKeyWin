<#
.SYNOPSIS
    Assembles a self-contained Windows 11 distribution bundle in dist\KeyKeyWin.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$BuildX64 = "",
    [string]$BuildX86 = "",
    [string]$DataDir = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$scriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $scriptDir "..\..")).Path }

if (-not $BuildX64) { $BuildX64 = Join-Path $RepoRoot "build-x64" }
if (-not $BuildX86) { $BuildX86 = Join-Path $RepoRoot "build-x86" }
if (-not $DataDir)  { $DataDir  = Join-Path $RepoRoot "build\data" }
if (-not $OutDir)   { $OutDir   = Join-Path $RepoRoot "dist\KeyKeyWin" }

$requiredFiles = @(
    (Join-Path $BuildX64 "KeyKeyTSF64.dll"),
    (Join-Path $BuildX86 "KeyKeyTSF32.dll"),
    (Join-Path $BuildX64 "KeyKeyPhraseHelper.dll"),
    (Join-Path $BuildX64 "KeyKeyPreferences.exe"),
    (Join-Path $DataDir  "Databases\KeyKey.db")
)

foreach ($f in $requiredFiles) {
    if (-not (Test-Path $f)) {
        throw "Required build artifact missing: $f"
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
Copy-Item (Join-Path $DataDir  "Databases\KeyKey.db") -Destination (Join-Path $OutDir "Databases\KeyKey.db") -Force

$cinSrc = Join-Path $RepoRoot "YahooKeyKey-Source-1.1.2528\DataTables\*.cin"
Copy-Item $cinSrc -Destination (Join-Path $OutDir "DataTables") -Force

Copy-Item (Join-Path $scriptDir "Install-KeyKeyWin.ps1") -Destination $OutDir -Force
Copy-Item (Join-Path $scriptDir "Uninstall-KeyKeyWin.ps1") -Destination $OutDir -Force
Copy-Item (Join-Path $RepoRoot "LICENSE.txt") -Destination $OutDir -Force

Write-Host "[Stage-Distribution] Staged Windows 11 bundle at: $OutDir"
Get-ChildItem $OutDir -Recurse | Where-Object { -not $_.PSIsContainer } | Select-Object FullName, Length | Format-Table -AutoSize
