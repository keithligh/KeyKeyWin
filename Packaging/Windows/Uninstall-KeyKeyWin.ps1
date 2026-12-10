<#
.SYNOPSIS
    Unregisters and removes Yahoo! KeyKey for Windows 11 (TSF).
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
        throw "Administrator privileges are required to unregister Windows 11 TSF DLLs."
    }
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -InstallDir `"$InstallDir`""
    $elevated = Start-Process -FilePath "powershell.exe" -Verb RunAs -ArgumentList $argList -Wait -PassThru
    exit $elevated.ExitCode
}

$uninstKey = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin"
$runtimeDir = $null
if (Test-Path $uninstKey) {
    $props = Get-ItemProperty -Path $uninstKey -ErrorAction SilentlyContinue
    if ($props.ActiveRuntimeDir) { $runtimeDir = $props.ActiveRuntimeDir }
}

$regsvr64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$regsvr32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"

$dll64List = @()
$dll32List = @()
if ($runtimeDir -and (Test-Path $runtimeDir)) {
    $dll64List += Join-Path $runtimeDir "KeyKeyTSF64.dll"
    $dll32List += Join-Path $runtimeDir "KeyKeyTSF32.dll"
}
if (Test-Path $InstallDir) {
    $dll64List += (Get-ChildItem $InstallDir -Recurse -Filter "KeyKeyTSF64.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    $dll32List += (Get-ChildItem $InstallDir -Recurse -Filter "KeyKeyTSF32.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
}

foreach ($d in ($dll64List | Select-Object -Unique)) {
    if (Test-Path $d) {
        Start-Process -FilePath $regsvr64 -ArgumentList "/s /u `"$d`"" -Wait | Out-Null
    }
}
foreach ($d in ($dll32List | Select-Object -Unique)) {
    if ((Test-Path $d) -and (Test-Path $regsvr32)) {
        Start-Process -FilePath $regsvr32 -ArgumentList "/s /u `"$d`"" -Wait | Out-Null
    }
}

$startMenuDir = Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\Yahoo! KeyKey"
if (Test-Path $startMenuDir) {
    Remove-Item -Path $startMenuDir -Recurse -Force -ErrorAction SilentlyContinue
}
if (Test-Path $uninstKey) {
    Remove-Item -Path $uninstKey -Force -ErrorAction SilentlyContinue
}
if (Test-Path $InstallDir) {
    Remove-Item -Path $InstallDir -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "[Uninstall-KeyKeyWin] Unregistered Yahoo! KeyKey for Windows 11. User data in %APPDATA%\Yahoo! KeyKey was preserved."
