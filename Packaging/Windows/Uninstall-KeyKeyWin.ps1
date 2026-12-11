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

$explicitInstallDir = $PSBoundParameters.ContainsKey('InstallDir')
if ($explicitInstallDir -and -not [string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = [System.IO.Path]::GetFullPath($InstallDir)
    if ($InstallDir.Length -gt 3) {
        $InstallDir = $InstallDir.TrimEnd('\', '/')
    }
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    if ($NoElevate) {
        throw "Administrator privileges are required to unregister Windows 11 TSF DLLs."
    }
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($explicitInstallDir) {
        $argList += " -InstallDir `"$InstallDir`""
    }
    $elevated = Start-Process -FilePath "powershell.exe" -Verb RunAs -ArgumentList $argList -Wait -PassThru
    exit $elevated.ExitCode
}

$uninstKey = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin"
$runtimeDir = $null
$regInstallLocation = $null
if (Test-Path $uninstKey) {
    $props = Get-ItemProperty -Path $uninstKey -ErrorAction SilentlyContinue
    if ($props) {
        if ($props.ActiveRuntimeDir) { $runtimeDir = $props.ActiveRuntimeDir }
        if ($props.InstallLocation) { $regInstallLocation = $props.InstallLocation }
    }
}

if (-not $explicitInstallDir -and -not [string]::IsNullOrWhiteSpace($regInstallLocation)) {
    $InstallDir = $regInstallLocation
}
if (-not [string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = [System.IO.Path]::GetFullPath($InstallDir)
    if ($InstallDir.Length -gt 3) {
        $InstallDir = $InstallDir.TrimEnd('\', '/')
    }
}

$regsvr64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$regsvr32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"

$dll64List = @()
$dll32List = @()
if ($runtimeDir -and (Test-Path $runtimeDir)) {
    $dll64List += Join-Path $runtimeDir "KeyKeyTSF64.dll"
    $dll32List += Join-Path $runtimeDir "KeyKeyTSF32.dll"
}
if ($InstallDir -and (Test-Path $InstallDir)) {
    $dll64List += (Get-ChildItem $InstallDir -Recurse -Filter "KeyKeyTSF64.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    $dll32List += (Get-ChildItem $InstallDir -Recurse -Filter "KeyKeyTSF32.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
}

foreach ($d in ($dll64List | Where-Object { $_ } | Select-Object -Unique)) {
    if (Test-Path $d) {
        $proc = Start-Process -FilePath $regsvr64 -ArgumentList "/s /u `"$d`"" -Wait -PassThru
        if ($proc.ExitCode -ne 0) {
            throw "[Uninstall-KeyKeyWin] Failed to unregister 64-bit TSF DLL '$d' (regsvr32 exit code $($proc.ExitCode)). Aborting before deleting files or uninstall metadata."
        }
    }
}
foreach ($d in ($dll32List | Where-Object { $_ } | Select-Object -Unique)) {
    if (Test-Path $d) {
        if (-not (Test-Path $regsvr32)) {
            throw "[Uninstall-KeyKeyWin] Cannot unregister 32-bit TSF DLL '$d' because '$regsvr32' was not found."
        }
        $proc = Start-Process -FilePath $regsvr32 -ArgumentList "/s /u `"$d`"" -Wait -PassThru
        if ($proc.ExitCode -ne 0) {
            throw "[Uninstall-KeyKeyWin] Failed to unregister 32-bit TSF DLL '$d' (regsvr32 exit code $($proc.ExitCode)). Aborting before deleting files or uninstall metadata."
        }
    }
}

# Revoke KeyKey-added ALL APPLICATION PACKAGES (S-1-15-2-1) ACEs and reset Mandatory Integrity Level
# to Medium on %APPDATA%\KeyKey while preserving all user .plist, .db, and .cin files.
$userDataDir = Join-Path $env:APPDATA "KeyKey"
if (Test-Path $userDataDir) {
    & icacls.exe $userDataDir /remove "*S-1-15-2-1" /T /C /Q | Out-Null
    & icacls.exe $userDataDir /setintegritylevel "(OI)(CI)M" /T /C /Q | Out-Null
}

$startMenuDir = Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\KeyKey"
if (Test-Path $startMenuDir) {
    Remove-Item -Path $startMenuDir -Recurse -Force -ErrorAction SilentlyContinue
}

# Ensure our own shell working directory does not hold a handle on $InstallDir during removal.
Set-Location $env:SystemRoot

$rebootScheduledCount = 0
if ($InstallDir -and (Test-Path -LiteralPath $InstallDir)) {
    $children = @(Get-ChildItem -LiteralPath $InstallDir -Recurse -Force -ErrorAction SilentlyContinue |
        Sort-Object { $_.FullName.Length } -Descending)
    foreach ($item in $children) {
        if (Test-Path -LiteralPath $item.FullName) {
            Remove-Item -LiteralPath $item.FullName -Force -Recurse -ErrorAction SilentlyContinue
        }
    }
    if (Test-Path -LiteralPath $InstallDir) {
        Remove-Item -LiteralPath $InstallDir -Force -Recurse -ErrorAction SilentlyContinue
    }

    if (Test-Path -LiteralPath $InstallDir) {
        if (-not ("KeyKeyWinNative.PendingFileOps" -as [type])) {
            Add-Type -Namespace "KeyKeyWinNative" -Name "PendingFileOps" -MemberDefinition @"
[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern bool MoveFileExW(string lpExistingFileName, string lpNewFileName, int dwFlags);
"@
        }

        $remainingItems = @(Get-ChildItem -LiteralPath $InstallDir -Recurse -Force -ErrorAction SilentlyContinue |
            Sort-Object @{ Expression = { -not $_.PSIsContainer }; Descending = $true }, @{ Expression = { $_.FullName.Length }; Descending = $true })
        $targets = @($remainingItems | Select-Object -ExpandProperty FullName) + @($InstallDir)

        $failedTargets = @()
        foreach ($targetPath in $targets) {
            if (Test-Path -LiteralPath $targetPath) {
                if ([KeyKeyWinNative.PendingFileOps]::MoveFileExW($targetPath, $null, 0x4)) {
                    $rebootScheduledCount++
                } else {
                    $win32Err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
                    $failedTargets += "$targetPath (Win32 error $win32Err)"
                }
            }
        }

        if ($failedTargets.Count -gt 0) {
            throw "[Uninstall-KeyKeyWin] Could neither delete nor schedule reboot removal for in-use files: $($failedTargets -join '; '). Retaining uninstall entry so removal can be retried."
        }
    }
}

if (Test-Path $uninstKey) {
    Remove-Item -Path $uninstKey -Force
}

if ($rebootScheduledCount -gt 0) {
    Write-Warning "[Uninstall-KeyKeyWin] $rebootScheduledCount in-use runtime file(s)/folder(s) under '$InstallDir' remain mapped in open applications and have been scheduled for deletion on the next Windows reboot."
}
Write-Host "[Uninstall-KeyKeyWin] Unregistered KeyKey for Windows 11. User data in %APPDATA%\KeyKey was preserved."
