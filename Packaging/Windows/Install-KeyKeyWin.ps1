<#
.SYNOPSIS
    Installs and registers Yahoo! KeyKey for Windows 11 (x64 & x86 TSF TIP).
.DESCRIPTION
    Copies KeyKeyWin binaries and KeyKey.db into Program Files\KeyKeyWin,
    configures ALL APPLICATION PACKAGES (AppContainer) ACLs on %APPDATA%\Yahoo! KeyKey
    so UWP / WinUI 3 / Start Menu / Edge / New Notepad share preferences and user phrases,
    registers both 64-bit and 32-bit TSF COM servers via regsvr32, and creates a Start Menu shortcut.
#>
[CmdletBinding()]
param(
    [string]$InstallDir = "$env:ProgramFiles\KeyKeyWin",
    [switch]$NoElevate
)

$ErrorActionPreference = "Stop"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    if ($NoElevate) {
        throw "Administrator privileges are required to register Windows 11 TSF DLLs into HKCR/Program Files."
    }
    Write-Host "[Install-KeyKeyWin] Requesting Administrator elevation via UAC..."
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -InstallDir `"$InstallDir`""
    $elevated = Start-Process -FilePath "powershell.exe" -Verb RunAs -ArgumentList $argList -Wait -PassThru
    exit $elevated.ExitCode
}

$sourceDir = $PSScriptRoot
$required = @("KeyKeyTSF64.dll", "KeyKeyTSF32.dll", "KeyKeyPhraseHelper.dll", "KeyKeyPreferences.exe", "Databases\KeyKey.db")
foreach ($rel in $required) {
    if (-not (Test-Path (Join-Path $sourceDir $rel))) {
        throw "Missing package file: $rel in $sourceDir"
    }
}

# Use a versioned runtime folder inside InstallDir so upgrading never collides with DLLs locked by open apps.
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$runtimeDir = Join-Path $InstallDir "runtime-$stamp"
New-Item -ItemType Directory -Path (Join-Path $runtimeDir "Databases") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $runtimeDir "DataTables") -Force | Out-Null

Copy-Item (Join-Path $sourceDir "KeyKeyTSF64.dll") -Destination $runtimeDir -Force
Copy-Item (Join-Path $sourceDir "KeyKeyTSF32.dll") -Destination $runtimeDir -Force
Copy-Item (Join-Path $sourceDir "KeyKeyPhraseHelper.dll") -Destination $runtimeDir -Force
Copy-Item (Join-Path $sourceDir "KeyKeyPreferences.exe") -Destination $runtimeDir -Force
Copy-Item (Join-Path $sourceDir "Databases\KeyKey.db") -Destination (Join-Path $runtimeDir "Databases\KeyKey.db") -Force
if (Test-Path (Join-Path $sourceDir "DataTables")) {
    Copy-Item (Join-Path $sourceDir "DataTables\*.cin") -Destination (Join-Path $runtimeDir "DataTables") -Force -ErrorAction SilentlyContinue
}
Copy-Item (Join-Path $sourceDir "Uninstall-KeyKeyWin.ps1") -Destination $InstallDir -Force
if (Test-Path (Join-Path $sourceDir "LICENSE.txt")) {
    Copy-Item (Join-Path $sourceDir "LICENSE.txt") -Destination $InstallDir -Force
}

# Grant Read+Execute on install tree to ALL APPLICATION PACKAGES (S-1-15-2-1) so Store/WinUI3/Edge apps can load the TSF DLL and KeyKey.db.
& icacls.exe $InstallDir /grant "*S-1-15-2-1:(OI)(CI)RX" /T /C /Q | Out-Null

# Configure %APPDATA%\Yahoo! KeyKey ACLs for AppContainer write access (shared preferences & learned phrases).
$userDataDir = Join-Path $env:APPDATA "Yahoo! KeyKey"
New-Item -ItemType Directory -Path (Join-Path $userDataDir "OVIMMandarinPackage") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $userDataDir "DataTables\Generic") -Force | Out-Null
& icacls.exe $userDataDir /grant "*S-1-15-2-1:(OI)(CI)M" /T /C /Q | Out-Null
& icacls.exe $userDataDir /setintegritylevel "(OI)(CI)L" /C /Q | Out-Null

# Register 64-bit and 32-bit (WOW64) TSF COM servers.
$dll64 = Join-Path $runtimeDir "KeyKeyTSF64.dll"
$dll32 = Join-Path $runtimeDir "KeyKeyTSF32.dll"
$regsvr64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$regsvr32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"

Write-Host "[Install-KeyKeyWin] Registering 64-bit TSF TIP: $dll64"
$p64 = Start-Process -FilePath $regsvr64 -ArgumentList "/s `"$dll64`"" -Wait -PassThru
if ($p64.ExitCode -ne 0) {
    throw "regsvr32 (x64) failed with exit code $($p64.ExitCode)"
}

if (Test-Path $regsvr32) {
    Write-Host "[Install-KeyKeyWin] Registering 32-bit (WOW64) TSF TIP: $dll32"
    $p32 = Start-Process -FilePath $regsvr32 -ArgumentList "/s `"$dll32`"" -Wait -PassThru
    if ($p32.ExitCode -ne 0) {
        throw "regsvr32 (x86) failed with exit code $($p32.ExitCode)"
    }
}

# Create Start Menu shortcut for Preferences & Phrase Editor.
$startMenuDir = Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\Yahoo! KeyKey"
New-Item -ItemType Directory -Path $startMenuDir -Force | Out-Null
$wsh = New-Object -ComObject WScript.Shell
$shortcut = $wsh.CreateShortcut((Join-Path $startMenuDir "Yahoo! KeyKey Preferences.lnk"))
$shortcut.TargetPath = Join-Path $runtimeDir "KeyKeyPreferences.exe"
$shortcut.WorkingDirectory = $runtimeDir
$shortcut.Description = "Yahoo! KeyKey Preferences and User Phrase Editor (Windows 11)"
$shortcut.Save()

# Record Uninstall metadata in HKLM.
$uninstKey = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin"
New-Item -Path $uninstKey -Force | Out-Null
Set-ItemProperty -Path $uninstKey -Name "DisplayName" -Value "Yahoo! KeyKey for Windows 11 (TSF)"
Set-ItemProperty -Path $uninstKey -Name "DisplayVersion" -Value "2.0.0-win11"
Set-ItemProperty -Path $uninstKey -Name "Publisher" -Value "KeyKeyWin (Open-Source Port of YahooArchive/KeyKey)"
Set-ItemProperty -Path $uninstKey -Name "InstallLocation" -Value $InstallDir
Set-ItemProperty -Path $uninstKey -Name "ActiveRuntimeDir" -Value $runtimeDir
Set-ItemProperty -Path $uninstKey -Name "UninstallString" -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$(Join-Path $InstallDir 'Uninstall-KeyKeyWin.ps1')`""

Write-Host "[Install-KeyKeyWin] Installed successfully. Press Win+Space to select 'Yahoo! KeyKey'."
