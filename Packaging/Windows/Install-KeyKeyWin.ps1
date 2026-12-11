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

if (-not [string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = [System.IO.Path]::GetFullPath($InstallDir)
    if ($InstallDir.Length -gt 3) {
        $InstallDir = $InstallDir.TrimEnd('\', '/')
    }
}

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

$uninstKey = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin"
$prevRuntimeDir = $null
$prevDll64 = $null
$prevDll32 = $null
if (Test-Path $uninstKey) {
    $prevProps = Get-ItemProperty -Path $uninstKey -ErrorAction SilentlyContinue
    if ($prevProps -and $prevProps.ActiveRuntimeDir) {
        $prevRuntimeDir = $prevProps.ActiveRuntimeDir
        $cand64 = Join-Path $prevRuntimeDir "KeyKeyTSF64.dll"
        $cand32 = Join-Path $prevRuntimeDir "KeyKeyTSF32.dll"
        if (Test-Path $cand64) { $prevDll64 = $cand64 }
        if (Test-Path $cand32) { $prevDll32 = $cand32 }
    }
}

# Use a versioned runtime folder inside InstallDir so upgrading never collides with DLLs locked by open apps.
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$runtimeDir = Join-Path $InstallDir "runtime-$stamp"
if (Test-Path $runtimeDir) {
    $runtimeDir = "$runtimeDir-$PID"
}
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

# Grant Read+Execute on install tree to ALL APPLICATION PACKAGES (S-1-15-2-1) so Store/WinUI3/Edge apps can load the TSF DLL and KeyKey.db.
& icacls.exe $InstallDir /grant "*S-1-15-2-1:(OI)(CI)RX" /T /C /Q | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "icacls failed granting read/execute on '$InstallDir' (exit code $LASTEXITCODE)"
}

# Register 64-bit and 32-bit (WOW64) TSF COM servers and verify InprocServer32 before switching active runtime.
$dll64 = Join-Path $runtimeDir "KeyKeyTSF64.dll"
$dll32 = Join-Path $runtimeDir "KeyKeyTSF32.dll"
$regsvr64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$regsvr32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"
$tipClsid = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}"

function Test-RegisteredInprocServer {
    param(
        [Microsoft.Win32.RegistryView]$View,
        [string]$ExpectedPath
    )
    $root = $null
    $sub = $null
    try {
        $root = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::ClassesRoot, $View)
        $sub = $root.OpenSubKey("CLSID\$tipClsid\InprocServer32", $false)
        if (-not $sub) {
            return $false
        }
        $actual = [string]$sub.GetValue("")
        return [string]::Equals($actual, $ExpectedPath, [StringComparison]::OrdinalIgnoreCase)
    } finally {
        if ($sub) { $sub.Dispose() }
        if ($root) { $root.Dispose() }
    }
}

try {
    Write-Host "[Install-KeyKeyWin] Registering 64-bit TSF TIP: $dll64"
    $p64 = Start-Process -FilePath $regsvr64 -ArgumentList "/s `"$dll64`"" -Wait -PassThru
    if ($p64.ExitCode -ne 0) {
        throw "regsvr32 (x64) failed with exit code $($p64.ExitCode)"
    }
    if (-not (Test-RegisteredInprocServer -View ([Microsoft.Win32.RegistryView]::Registry64) -ExpectedPath $dll64)) {
        throw "HKCR\CLSID\$tipClsid\InprocServer32 (x64) verification failed for '$dll64'"
    }

    if (Test-Path $regsvr32) {
        Write-Host "[Install-KeyKeyWin] Registering 32-bit (WOW64) TSF TIP: $dll32"
        $p32 = Start-Process -FilePath $regsvr32 -ArgumentList "/s `"$dll32`"" -Wait -PassThru
        if ($p32.ExitCode -ne 0) {
            throw "regsvr32 (x86) failed with exit code $($p32.ExitCode)"
        }
        if (-not (Test-RegisteredInprocServer -View ([Microsoft.Win32.RegistryView]::Registry32) -ExpectedPath $dll32)) {
            throw "HKCR\CLSID\$tipClsid\InprocServer32 (x86) verification failed for '$dll32'"
        }
    }
} catch {
    $regErr = $_
    Write-Warning "[Install-KeyKeyWin] TSF registration failed ($($regErr.Exception.Message)). Rolling back to previous runtime if present..."
    if ($prevDll64 -and (Test-Path $prevDll64)) {
        Start-Process -FilePath $regsvr64 -ArgumentList "/s `"$prevDll64`"" -Wait -PassThru | Out-Null
    }
    if ($prevDll32 -and (Test-Path $prevDll32) -and (Test-Path $regsvr32)) {
        Start-Process -FilePath $regsvr32 -ArgumentList "/s `"$prevDll32`"" -Wait -PassThru | Out-Null
    }
    if (Test-Path $runtimeDir) {
        Remove-Item -Path $runtimeDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    throw $regErr
}

Copy-Item (Join-Path $sourceDir "Uninstall-KeyKeyWin.ps1") -Destination $InstallDir -Force
if (Test-Path (Join-Path $sourceDir "LICENSE.txt")) {
    Copy-Item (Join-Path $sourceDir "LICENSE.txt") -Destination $InstallDir -Force
}

# Configure %APPDATA%\Yahoo! KeyKey ACLs for AppContainer write access (shared preferences & learned phrases)
# while keeping DataTables strictly read/execute-only so sandboxed apps cannot inject .cin tables.
$userDataDir = Join-Path $env:APPDATA "KeyKey"
$mandarinUserDir = Join-Path $userDataDir "OVIMMandarinPackage"
$dataTablesUserDir = Join-Path $userDataDir "DataTables"
New-Item -ItemType Directory -Path $mandarinUserDir -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $dataTablesUserDir "Generic") -Force | Out-Null
& icacls.exe $userDataDir /remove "*S-1-15-2-1" /T /C /Q | Out-Null
& icacls.exe $userDataDir /grant "*S-1-15-2-1:(OI)(CI)RX" "*S-1-15-2-1:(R,X,WD,DC)" "*S-1-15-2-1:(OI)(NP)(IO)M" /C /Q | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "icacls failed configuring narrowed root ACL on '$userDataDir' (exit code $LASTEXITCODE)"
}
& icacls.exe $userDataDir /setintegritylevel "(OI)(NP)L" /C /Q | Out-Null
& icacls.exe $dataTablesUserDir /setintegritylevel "(OI)(CI)M" /T /C /Q | Out-Null
& icacls.exe $mandarinUserDir /grant "*S-1-15-2-1:(OI)(CI)M" /C /Q | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "icacls failed configuring AppContainer Modify ACL on '$mandarinUserDir' (exit code $LASTEXITCODE)"
}
& icacls.exe $mandarinUserDir /setintegritylevel "(OI)(CI)L" /T /C /Q | Out-Null

# Create Start Menu shortcut for Preferences & Phrase Editor.
$startMenuDir = Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\KeyKey"
New-Item -ItemType Directory -Path $startMenuDir -Force | Out-Null
$wsh = New-Object -ComObject WScript.Shell
$shortcut = $wsh.CreateShortcut((Join-Path $startMenuDir "KeyKey Preferences.lnk"))
$shortcut.TargetPath = Join-Path $runtimeDir "KeyKeyPreferences.exe"
$shortcut.WorkingDirectory = $runtimeDir
$shortcut.Description = "KeyKey Preferences and User Phrase Editor (Windows 11)"
$shortcut.Save()

# Record Uninstall metadata in HKLM only after both x64 and x86 registrations succeed.
$uninstallScript = Join-Path $InstallDir "Uninstall-KeyKeyWin.ps1"
New-Item -Path $uninstKey -Force | Out-Null
Set-ItemProperty -Path $uninstKey -Name "DisplayName" -Value "KeyKey for Windows 11 (TSF)"
Set-ItemProperty -Path $uninstKey -Name "DisplayVersion" -Value "2.0.0-win11"
Set-ItemProperty -Path $uninstKey -Name "Publisher" -Value "KeyKeyWin"
Set-ItemProperty -Path $uninstKey -Name "InstallLocation" -Value $InstallDir
Set-ItemProperty -Path $uninstKey -Name "ActiveRuntimeDir" -Value $runtimeDir
Set-ItemProperty -Path $uninstKey -Name "UninstallString" -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$uninstallScript`" -InstallDir `"$InstallDir`""

Write-Host "[Install-KeyKeyWin] Installed successfully. Press Win+Space to select 'KeyKey'."
