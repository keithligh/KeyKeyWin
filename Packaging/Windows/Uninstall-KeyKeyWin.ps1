<#
.SYNOPSIS
    Unregisters and removes KeyKey for Windows 11 (TSF).
#>
[CmdletBinding()]
param(
    [string]$InstallDir = "$env:ProgramFiles\KeyKeyWin",
    [switch]$NoElevate,
    [string]$TargetUserSid = "",
    [string]$TargetUserAppData = "",
    [switch]$SkipLanguageListUpdate,
    [switch]$RemoveUserData,
    [string]$QuietSelfExe = "",
    [string]$QuarantineRoot = ""
)

$ErrorActionPreference = "Stop"

# Re-execute in 64-bit PowerShell when launched from WOW64 so x64 KeyKeyUninstall.exe assembly loads cleanly.
if ([IntPtr]::Size -eq 4) {
    $sysNativePs = Join-Path $env:SystemRoot "Sysnative\WindowsPowerShell\v1.0\powershell.exe"
    if (Test-Path -LiteralPath $sysNativePs) {
        $reExecArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $PSCommandPath)
        foreach ($kv in $PSBoundParameters.GetEnumerator()) {
            if ($kv.Value -is [switch]) {
                if ($kv.Value.IsPresent) { $reExecArgs += "-$($kv.Key)" }
            } elseif (-not [string]::IsNullOrEmpty([string]$kv.Value)) {
                $reExecArgs += "-$($kv.Key)"
                $reExecArgs += [string]$kv.Value
            }
        }
        & $sysNativePs @reExecArgs
        exit $LASTEXITCODE
    }
}

$tipClsid = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}"
$tipProfileGuid = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}"
$tipIdHk = "0C04:$tipClsid$tipProfileGuid"
$tipIdTw = "0404:$tipClsid$tipProfileGuid"

function Invoke-KeyKeyAddType {
    param([Parameter(Mandatory = $true)][scriptblock]$Action)
    $hadLib = Test-Path Env:\LIB
    $savedLib = $env:LIB
    try {
        if ($hadLib) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
        & $Action
    } finally {
        if ($hadLib) { $env:LIB = $savedLib }
        elseif (Test-Path Env:\LIB) { Remove-Item Env:\LIB -ErrorAction SilentlyContinue }
    }
}

if (-not ("KeyKeyWinNative.TsfHotSwapInterop" -as [type])) {
    $uninstExeCand = Join-Path $PSScriptRoot "KeyKeyUninstall.exe"
    if (([IntPtr]::Size -eq 8) -and (Test-Path -LiteralPath $uninstExeCand)) {
        [void][System.Reflection.Assembly]::Load([System.IO.File]::ReadAllBytes($uninstExeCand))
    }
}
if (-not ("KeyKeyWinNative.TsfHotSwapInterop" -as [type])) {
    $tsfInteropCs = Join-Path $PSScriptRoot "TsfHotSwapInterop.cs"
    if (-not (Test-Path -LiteralPath $tsfInteropCs)) {
        $repoInteropCand = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\WindowsModern\Installer\TsfHotSwapInterop.cs"))
        if (Test-Path -LiteralPath $repoInteropCand) {
            $tsfInteropCs = $repoInteropCand
        }
    }
    if (-not (Test-Path -LiteralPath $tsfInteropCs)) {
        throw "Missing required KeyKeyUninstall.exe or TsfHotSwapInterop.cs alongside Uninstall-KeyKeyWin.ps1 ('$PSScriptRoot')."
    }
    Invoke-KeyKeyAddType { Add-Type -Path $tsfInteropCs }
}

function Resolve-RoamingAppDataForSid {
    param([string]$Sid)
    return [KeyKeyWinNative.TsfHotSwapInterop]::ResolveRoamingAppDataForSid($Sid)
}

function Resolve-TargetUserContext {
    param(
        [string]$RequestedSid,
        [string]$RequestedAppData
    )
    $ctx = [KeyKeyWinNative.TsfHotSwapInterop]::ResolveTargetUserContext($RequestedSid, $RequestedAppData)
    return [pscustomobject]@{
        CurrentSid = $ctx.CurrentSid
        Sid        = $ctx.Sid
        AppData    = $ctx.AppData
    }
}

function Get-KeyKeyOwnedUserProfileLangSubKeys {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$UserHiveRoot,
        [string]$TipClsid = ""
    )
    return @([KeyKeyWinNative.TsfHotSwapInterop]::GetKeyKeyOwnedUserProfileLangSubKeys($UserHiveRoot, $TipClsid))
}

function Repair-KeyKeyUserHiveLanguageState {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$UserHiveRoot,
        [string]$TipClsid = "",
        [int]$AddedZhHk = 0,
        [int]$AddedZhTw = 0,
        [string]$FallbackHkTip = "",
        [string]$FallbackTwTip = "",
        [string]$ForeignUserSid = "",
        [string[]]$PreRemovedLangSubKeys = @(),
        [string[]]$PendingFallbackSubKeys = @()
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::RepairKeyKeyUserHiveLanguageState(
        $UserHiveRoot, $TipClsid, $AddedZhHk, $AddedZhTw,
        $FallbackHkTip, $FallbackTwTip, $ForeignUserSid,
        $PreRemovedLangSubKeys, $PendingFallbackSubKeys)
}

function Reset-KeyKeyUserDataPermissions {
    param(
        [Parameter(Mandatory = $true)]
        [string]$UserDataDir
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::ResetUserDataPermissions($UserDataDir)
}

function Restore-KeyKeyCinAssociation {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$ClassesRoot,
        [hashtable]$Snapshot = @{}
    )
    $csSnap = New-Object KeyKeyWinNative.CinAssociationSnapshot
    if ($Snapshot) {
        if ($Snapshot.ContainsKey("Captured")) { $csSnap.Captured = [int]$Snapshot["Captured"] }
        if ($Snapshot.ContainsKey("KeyExisted")) { $csSnap.KeyExisted = [int]$Snapshot["KeyExisted"] }
        if ($Snapshot.ContainsKey("ProgId")) { $csSnap.ProgId = [string]$Snapshot["ProgId"] }
        if ($Snapshot.ContainsKey("HadContentType")) { $csSnap.HadContentType = [int]$Snapshot["HadContentType"] }
        if ($Snapshot.ContainsKey("ContentType")) { $csSnap.ContentType = [string]$Snapshot["ContentType"] }
        if ($Snapshot.ContainsKey("ContentTypeKind")) { $csSnap.ContentTypeKind = [int]$Snapshot["ContentTypeKind"] }
        if ($Snapshot.ContainsKey("HadPerceivedType")) { $csSnap.HadPerceivedType = [int]$Snapshot["HadPerceivedType"] }
        if ($Snapshot.ContainsKey("PerceivedType")) { $csSnap.PerceivedType = [string]$Snapshot["PerceivedType"] }
        if ($Snapshot.ContainsKey("PerceivedTypeKind")) { $csSnap.PerceivedTypeKind = [int]$Snapshot["PerceivedTypeKind"] }
        if ($Snapshot.ContainsKey("OpenWithExisted")) { $csSnap.OpenWithExisted = [int]$Snapshot["OpenWithExisted"] }
    }
    [KeyKeyWinNative.TsfHotSwapInterop]::RestoreCinAssociation($ClassesRoot, $csSnap)
}

function Clear-UserExplorerCinCache {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$UserHiveRoot
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::ClearUserExplorerCinCache($UserHiveRoot)
}

function Remove-KeyKeyUiHostAutorun {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey[]]$BaseRoots
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::RemoveUiHostAutorun($BaseRoots)
}

function Resolve-KeyKeyQuarantineBaseDir {
    param(
        [string]$TargetInstallDir = "",
        [string]$ExplicitQuarantineRoot = "",
        [string]$SystemTempDir = ""
    )
    return [KeyKeyWinNative.TsfHotSwapInterop]::ResolveQuarantineBaseDir($TargetInstallDir, $ExplicitQuarantineRoot, $SystemTempDir)
}

function New-KeyKeyProtectedQuarantineDir {
    param(
        [Parameter(Mandatory = $true)]
        [string]$BaseDir,
        [bool]$ApplyAdminOnlyAcl = $true
    )
    return [KeyKeyWinNative.TsfHotSwapInterop]::CreateProtectedQuarantineChildDirectory($BaseDir, $ApplyAdminOnlyAcl)
}

function Clear-StaleKeyKeyPendingDeleteDirs {
    param(
        [string]$BaseDir = "",
        [string]$ExcludeDir = "",
        [bool]$RequireAdminOwner = $true
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::SweepStaleQuarantineDirectories($BaseDir, $ExcludeDir, $RequireAdminOwner)
}

function Remove-KeyKeyInstallTree {
    param(
        [Parameter(Mandatory = $true)]
        [string]$TargetInstallDir,
        [string]$QuarantineBaseDir = "",
        [string]$DeferredCallerExe = "",
        [bool]$ApplyAdminAcl = $true,
        [switch]$SkipRebootScheduleForTest
    )
    $warnSink = [System.Action[string]]{ param($msg) Write-Warning "[Uninstall-KeyKeyWin] $msg" }
    return [KeyKeyWinNative.TsfHotSwapInterop]::RemoveKeyKeyInstallTree(
        $TargetInstallDir, $QuarantineBaseDir, $DeferredCallerExe,
        $ApplyAdminAcl, [bool]$SkipRebootScheduleForTest, $warnSink)
}

$explicitInstallDir = $PSBoundParameters.ContainsKey("InstallDir")
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    if ($NoElevate) {
        throw "Administrator privileges are required to unregister Windows 11 TSF DLLs."
    }
    $callerSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $hasExplicitSid = -not [string]::IsNullOrWhiteSpace($TargetUserSid)
    $hasExplicitAppData = -not [string]::IsNullOrWhiteSpace($TargetUserAppData)
    $effectiveSid = if ($hasExplicitSid) { $TargetUserSid } else { $callerSid }
    $parentOwnsTarget = [string]::Equals($effectiveSid, $callerSid, [StringComparison]::OrdinalIgnoreCase)

    $callerKeyKeyDir = ""
    $argList = "-NoProfile -ExecutionPolicy Bypass -File " +
        [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($PSCommandPath) +
        " -TargetUserSid " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($effectiveSid)
    if ($hasExplicitAppData) {
        $argList += " -TargetUserAppData " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($TargetUserAppData)
        if ($parentOwnsTarget) {
            $callerKeyKeyDir = Join-Path $TargetUserAppData "KeyKey"
        }
    } elseif ($parentOwnsTarget) {
        $callerCanonicalAppData = Resolve-RoamingAppDataForSid -Sid $callerSid
        $effectiveCallerAppData = if (-not [string]::IsNullOrWhiteSpace($callerCanonicalAppData)) { $callerCanonicalAppData } else { $env:APPDATA }
        $argList += " -TargetUserAppData " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($effectiveCallerAppData)
        $callerKeyKeyDir = Join-Path $effectiveCallerAppData "KeyKey"
    }
    if ($SkipLanguageListUpdate) {
        $argList += " -SkipLanguageListUpdate"
    }
    if ($explicitInstallDir) {
        $argList += " -InstallDir " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($InstallDir)
    }
    if (-not [string]::IsNullOrWhiteSpace($QuarantineRoot)) {
        $argList += " -QuarantineRoot " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($QuarantineRoot)
    }
    if ($RemoveUserData) {
        $argList += " -RemoveUserData"
    }

    $preSnap = $null
    if ((-not $SkipLanguageListUpdate) -and $parentOwnsTarget) {
        try {
            $preSnap = [KeyKeyWinNative.TsfHotSwapInterop]::PreEvictLoadedKeyKeyRuntime($callerKeyKeyDir)
        } catch { }
    }

    try {
        $elevated = Start-Process -FilePath "powershell.exe" -Verb RunAs -ArgumentList $argList -Wait -PassThru
    } catch {
        if ($preSnap) {
            try { [KeyKeyWinNative.TsfHotSwapInterop]::RestorePreEvictedSession($preSnap) } catch { }
        }
        throw
    }
    if ($elevated.ExitCode -ne 0) {
        if ($preSnap) {
            try { [KeyKeyWinNative.TsfHotSwapInterop]::RestorePreEvictedSession($preSnap) } catch { }
        }
        exit $elevated.ExitCode
    }
    if ((-not $SkipLanguageListUpdate) -and $parentOwnsTarget) {
        try {
            [KeyKeyWinNative.TsfHotSwapInterop]::FlushUninstalledTipFromLiveSession($tipIdHk, $tipIdTw, $callerKeyKeyDir)
            [void][KeyKeyWinNative.TsfHotSwapInterop]::DismissAllKeyKeyPopupWindows(0)
        } catch { }
    }
    exit 0
}

$warnSink = [System.Action[string]]{ param($msg) Write-Warning "[Uninstall-KeyKeyWin] $msg" }
$uninstResult = [KeyKeyWinNative.TsfHotSwapInterop]::UninstallMachinePackage(
    $InstallDir,
    [bool]$explicitInstallDir,
    $TargetUserSid,
    $TargetUserAppData,
    [bool]$SkipLanguageListUpdate,
    [bool]$RemoveUserData,
    $QuietSelfExe,
    $QuarantineRoot,
    $PSScriptRoot,
    $warnSink)

if (-not [string]::IsNullOrWhiteSpace($uninstResult.QuarantineDir)) {
    Write-Output "[KEYKEY_QUARANTINE_DIR]$($uninstResult.QuarantineDir)"
}

$displayInstallDir = if (-not [string]::IsNullOrWhiteSpace($uninstResult.EffectiveInstallDir)) { $uninstResult.EffectiveInstallDir } else { $InstallDir }
if ($uninstResult.RebootScheduledCount -gt 0) {
    if ($uninstResult.InstallDirRemoved) {
        Write-Warning "[Uninstall-KeyKeyWin] '$displayInstallDir' was removed immediately. $($uninstResult.RebootScheduledCount) in-use runtime file(s)/folder(s) mapped in open applications were moved to a temporary quarantine folder and scheduled for deletion on the next Windows reboot."
    } else {
        Write-Warning "[Uninstall-KeyKeyWin] $($uninstResult.RebootScheduledCount) in-use runtime file(s)/folder(s) under '$displayInstallDir' remain mapped in open applications and have been scheduled for deletion on the next Windows reboot."
    }
}
if ($RemoveUserData) {
    if ($uninstResult.UserDataRemoved) {
        Write-Host "[Uninstall-KeyKeyWin] Unregistered KeyKey for Windows 11 and removed user data under '$($uninstResult.UserDataDir)'."
    } else {
        Write-Host "[Uninstall-KeyKeyWin] Unregistered KeyKey for Windows 11. No user data directory existed under '$($uninstResult.UserDataDir)'."
    }
} else {
    Write-Host "[Uninstall-KeyKeyWin] Unregistered KeyKey for Windows 11. User data in %APPDATA%\KeyKey was preserved."
}
