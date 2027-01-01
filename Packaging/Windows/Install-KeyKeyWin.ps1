<#
.SYNOPSIS
    Installs and registers KeyKey for Windows 11 (x64 & x86 TSF TIP).
.DESCRIPTION
    Copies KeyKeyWin binaries and KeyKeyLexicon.klm into Program Files\KeyKeyWin,
    configures ALL APPLICATION PACKAGES (AppContainer) ACLs on %APPDATA%\KeyKey
    so UWP / WinUI 3 / Start Menu / Edge / New Notepad share preferences and user phrases,
    registers both 64-bit and 32-bit TSF COM servers via regsvr32, and creates a Start Menu shortcut.
#>
[CmdletBinding()]
param(
    [string]$InstallDir = "$env:ProgramFiles\KeyKeyWin",
    [switch]$NoElevate,
    [string]$TargetUserSid = "",
    [string]$TargetUserAppData = "",
    [switch]$SkipLanguageListUpdate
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

function Resolve-KeyKeyDisplayVersion {
    param([string]$BaseDir = $PSScriptRoot)
    foreach ($candidate in @("KeyKeyTSF64.dll", "KeyKeyPreferences.exe", "KeyKeyUninstall.exe")) {
        $p = Join-Path $BaseDir $candidate
        if (Test-Path -LiteralPath $p) {
            try {
                $vi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($p)
                if ($vi) {
                    if (-not [string]::IsNullOrWhiteSpace($vi.ProductVersion) -and
                        $vi.ProductVersion -match '^(\d+\.\d+\.\d+)\b') {
                        return $Matches[1]
                    }
                    if (-not [string]::IsNullOrWhiteSpace($vi.FileVersion) -and
                        $vi.FileVersion -match '^(\d+\.\d+\.\d+)(?:\.\d+)?$') {
                        return $Matches[1]
                    }
                }
            } catch { }
        }
    }
    throw "Unable to resolve KeyKeyWin display version from staged binaries in '$BaseDir'."
}

$installDisplayVersion = Resolve-KeyKeyDisplayVersion -BaseDir $PSScriptRoot
$tipClsid = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}"
$tipProfileGuid = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}"
$tipId = "0404:$tipClsid$tipProfileGuid"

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
        throw "Missing required KeyKeyUninstall.exe or TsfHotSwapInterop.cs alongside Install-KeyKeyWin.ps1 ('$PSScriptRoot')."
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

function Enable-KeyKeyUserTip {
    param(
        [string]$ResolvedSid,
        [string]$UserKeyKeyDir = "",
        $PreSnapshot = $null
    )
    $currentSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $isCurrentUser = [string]::Equals($currentSid, $ResolvedSid, [StringComparison]::OrdinalIgnoreCase)
    $nativeOk = [KeyKeyWinNative.TsfHotSwapInterop]::EnableKeyKeyTipForUser($ResolvedSid, $isCurrentUser, $UserKeyKeyDir, $PreSnapshot)
    if (-not $nativeOk) {
        throw "[Install-KeyKeyWin] Failed to enable KeyKey TIP ('$tipId') for user SID '$ResolvedSid' (isCurrentUser=$isCurrentUser)."
    }
}

function Initialize-KeyKeyUserDataPermissions {
    param(
        [Parameter(Mandatory = $true)]
        [string]$UserDataDir,
        [string]$TargetSid = "",
        [string]$CurrentSid = ""
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::InitializeUserDataPermissions($UserDataDir, $TargetSid, $CurrentSid)
}

function Ensure-SmartCantonesePlistDefaults {
    param([string]$UserDataDir)
    if ([string]::IsNullOrWhiteSpace($UserDataDir)) {
        return
    }
    try {
        New-Item -ItemType Directory -Path $UserDataDir -Force | Out-Null
        $plistPath = Join-Path $UserDataDir "com.keykeywin.KeyKey.SmartCantonese.plist"
        $doc = New-Object System.Xml.XmlDocument
        $doc.XmlResolver = $null
        $loaded = $false
        if (Test-Path -LiteralPath $plistPath) {
            try {
                $settings = New-Object System.Xml.XmlReaderSettings
                $settings.DtdProcessing = [System.Xml.DtdProcessing]::Ignore
                $settings.XmlResolver = $null
                $reader = [System.Xml.XmlReader]::Create($plistPath, $settings)
                try {
                    $doc.Load($reader)
                    $loaded = $true
                } finally {
                    $reader.Dispose()
                }
            } catch {
                $loaded = $false
            }
        }
        if (-not $loaded) {
            $doc.LoadXml('<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict></dict></plist>')
        }
        $dict = $doc.SelectSingleNode("/plist/dict")
        if ($null -eq $dict) {
            return
        }
        $hasScheme = $false
        $hasUseSpace = $false
        $hasFuzzy = $false
        $hasPhonAbbrev = $false
        $hasMixedPhonAbbrev = $false
        $modified = (-not $loaded)
        $nodes = @($dict.ChildNodes)
        for ($i = 0; $i -lt $nodes.Count; $i++) {
            $n = $nodes[$i]
            if ($n.NodeType -eq [System.Xml.XmlNodeType]::Element -and $n.Name -eq "key") {
                if ($n.InnerText -eq "RomanizationScheme") {
                    $hasScheme = $true
                } elseif ($n.InnerText -eq "UseSpaceAsFirstCandidateSelectionKey") {
                    $hasUseSpace = $true
                } elseif ($n.InnerText -eq "FuzzyLazySounds") {
                    $hasFuzzy = $true
                } elseif ($n.InnerText -eq "EnablePhonologicalAbbreviations") {
                    $hasPhonAbbrev = $true
                } elseif ($n.InnerText -eq "EnableMixedPhonologicalAbbreviations") {
                    $hasMixedPhonAbbrev = $true
                } elseif ($n.InnerText -eq "ShowCandidateListWithSpace" -or $n.InnerText -eq "EnableInitialAbbreviations") {
                    $nextVal = $n.NextSibling
                    while ($nextVal -and $nextVal.NodeType -ne [System.Xml.XmlNodeType]::Element) {
                        $nextVal = $nextVal.NextSibling
                    }
                    if ($nextVal -and $nextVal.Name -ne "key") {
                        [void]$dict.RemoveChild($nextVal)
                    }
                    [void]$dict.RemoveChild($n)
                    $modified = $true
                }
            }
        }
        foreach ($seed in @(
            @("RomanizationScheme", $hasScheme, "NewYale"),
            @("UseSpaceAsFirstCandidateSelectionKey", $hasUseSpace, "false"),
            @("FuzzyLazySounds", $hasFuzzy, "false"),
            @("EnablePhonologicalAbbreviations", $hasPhonAbbrev, "false"),
            @("EnableMixedPhonologicalAbbreviations", $hasMixedPhonAbbrev, "false")
        )) {
            if (-not $seed[1]) {
                $k = $doc.CreateElement("key")
                $k.InnerText = $seed[0]
                $v = $doc.CreateElement("string")
                $v.InnerText = $seed[2]
                [void]$dict.AppendChild($k)
                [void]$dict.AppendChild($v)
                $modified = $true
            }
        }
        if ($modified) {
            $tmpPath = "$plistPath.tmp.$PID"
            $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
            $ws = New-Object System.Xml.XmlWriterSettings
            $ws.Encoding = $utf8NoBom
            $ws.Indent = $true
            $ws.IndentChars = "`t"
            $writer = [System.Xml.XmlWriter]::Create($tmpPath, $ws)
            try {
                $doc.Save($writer)
            } finally {
                $writer.Dispose()
            }
            Move-Item -LiteralPath $tmpPath -Destination $plistPath -Force
        }
    } catch {
        Write-Warning "[Install-KeyKeyWin] Could not normalize SmartCantonese.plist defaults: $($_.Exception.Message)"
    }
}

function Register-KeyKeyCinAssociation {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$ClassesRoot,
        [Parameter(Mandatory = $true)]
        [string]$PrefExePath,
        [hashtable]$ExistingSnapshot = @{},
        [scriptblock]$OnBeforeMutate = $null
    )
    $csExisting = New-Object KeyKeyWinNative.CinAssociationSnapshot
    if ($ExistingSnapshot) {
        if ($ExistingSnapshot.ContainsKey("Captured")) { $csExisting.Captured = [int]$ExistingSnapshot["Captured"] }
        if ($ExistingSnapshot.ContainsKey("KeyExisted")) { $csExisting.KeyExisted = [int]$ExistingSnapshot["KeyExisted"] }
        if ($ExistingSnapshot.ContainsKey("ProgId")) { $csExisting.ProgId = [string]$ExistingSnapshot["ProgId"] }
        if ($ExistingSnapshot.ContainsKey("HadContentType")) { $csExisting.HadContentType = [int]$ExistingSnapshot["HadContentType"] }
        if ($ExistingSnapshot.ContainsKey("ContentType")) { $csExisting.ContentType = [string]$ExistingSnapshot["ContentType"] }
        if ($ExistingSnapshot.ContainsKey("ContentTypeKind")) { $csExisting.ContentTypeKind = [int]$ExistingSnapshot["ContentTypeKind"] }
        if ($ExistingSnapshot.ContainsKey("HadPerceivedType")) { $csExisting.HadPerceivedType = [int]$ExistingSnapshot["HadPerceivedType"] }
        if ($ExistingSnapshot.ContainsKey("PerceivedType")) { $csExisting.PerceivedType = [string]$ExistingSnapshot["PerceivedType"] }
        if ($ExistingSnapshot.ContainsKey("PerceivedTypeKind")) { $csExisting.PerceivedTypeKind = [int]$ExistingSnapshot["PerceivedTypeKind"] }
        if ($ExistingSnapshot.ContainsKey("OpenWithExisted")) { $csExisting.OpenWithExisted = [int]$ExistingSnapshot["OpenWithExisted"] }
    }
    $callback = $null
    if ($null -ne $OnBeforeMutate) {
        $cb = $OnBeforeMutate
        $callback = [System.Action[KeyKeyWinNative.CinAssociationSnapshot]]{
            param($s)
            $h = @{
                Captured          = $s.Captured
                KeyExisted        = $s.KeyExisted
                ProgId            = $s.ProgId
                HadContentType    = $s.HadContentType
                ContentType       = $s.ContentType
                ContentTypeKind   = $s.ContentTypeKind
                HadPerceivedType  = $s.HadPerceivedType
                PerceivedType     = $s.PerceivedType
                PerceivedTypeKind = $s.PerceivedTypeKind
                OpenWithExisted   = $s.OpenWithExisted
            }
            & $cb $h
        }
    }
    $res = [KeyKeyWinNative.TsfHotSwapInterop]::RegisterCinAssociation($ClassesRoot, $PrefExePath, $csExisting, $callback)
    return @{
        Captured          = $res.Captured
        KeyExisted        = $res.KeyExisted
        ProgId            = $res.ProgId
        HadContentType    = $res.HadContentType
        ContentType       = $res.ContentType
        ContentTypeKind   = $res.ContentTypeKind
        HadPerceivedType  = $res.HadPerceivedType
        PerceivedType     = $res.PerceivedType
        PerceivedTypeKind = $res.PerceivedTypeKind
        OpenWithExisted   = $res.OpenWithExisted
    }
}

function Register-KeyKeyUiHostAutorun {
    param(
        [Parameter(Mandatory = $true)]
        [Microsoft.Win32.RegistryKey]$BaseRoot,
        [Parameter(Mandatory = $true)]
        [string]$UiHostExePath
    )
    [KeyKeyWinNative.TsfHotSwapInterop]::RegisterUiHostAutorun($BaseRoot, $UiHostExePath)
}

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
        throw "Administrator privileges are required to register Windows 11 TSF DLLs into HKLM\SOFTWARE\Classes and Program Files."
    }
    $callerSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $hasExplicitSid = -not [string]::IsNullOrWhiteSpace($TargetUserSid)
    $hasExplicitAppData = -not [string]::IsNullOrWhiteSpace($TargetUserAppData)
    $effectiveSid = if ($hasExplicitSid) { $TargetUserSid } else { $callerSid }
    $parentOwnsTarget = [string]::Equals($effectiveSid, $callerSid, [StringComparison]::OrdinalIgnoreCase)

    $callerKeyKeyDir = ""
    $argList = "-NoProfile -ExecutionPolicy Bypass -File " +
        [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($PSCommandPath) +
        " -InstallDir " + [KeyKeyWinNative.TsfHotSwapInterop]::QuoteCommandLineArg($InstallDir) +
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
    if ($SkipLanguageListUpdate -or $parentOwnsTarget) {
        $argList += " -SkipLanguageListUpdate"
    }

    # Pre-evict loaded DLLs before elevation on upgrades (WITHOUT calling ILOT_UNINSTALL, so input.dll's
    # process-static GUID_TFCAT_TIP_KEYBOARD cache is never primed before elevated COM/CTF registration).
    $preSnap = $null
    $isUpgrade = Test-Path "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin"
    if ($isUpgrade -and $parentOwnsTarget -and (-not $SkipLanguageListUpdate)) {
        try {
            $preSnap = [KeyKeyWinNative.TsfHotSwapInterop]::PreEvictLoadedKeyKeyRuntime($callerKeyKeyDir)
        } catch { }
    }

    Write-Host "[Install-KeyKeyWin] Requesting Administrator elevation via UAC..."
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
    if (-not $SkipLanguageListUpdate -and $parentOwnsTarget) {
        Enable-KeyKeyUserTip -ResolvedSid $effectiveSid -UserKeyKeyDir $callerKeyKeyDir -PreSnapshot $preSnap
    }
    if ($parentOwnsTarget) {
        try {
            $hklm64Ui = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
                [Microsoft.Win32.RegistryHive]::LocalMachine,
                [Microsoft.Win32.RegistryView]::Registry64)
            try {
                $uKeyUi = $hklm64Ui.OpenSubKey("Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin", $false)
                if ($uKeyUi) {
                    try {
                        $activeRtUi = [string]$uKeyUi.GetValue("ActiveRuntimeDir", "")
                        if (-not [string]::IsNullOrWhiteSpace($activeRtUi)) {
                            $uiHostExe = Join-Path $activeRtUi "KeyKeyUIHost.exe"
                            if (Test-Path -LiteralPath $uiHostExe) {
                                Start-Process -FilePath $uiHostExe -ArgumentList "--background" -WorkingDirectory $activeRtUi -WindowStyle Hidden | Out-Null
                            }
                        }
                    } finally { $uKeyUi.Dispose() }
                }
            } finally { $hklm64Ui.Dispose() }
        } catch { }
    }
    exit 0
}

[void][KeyKeyWinNative.TsfHotSwapInterop]::InstallMachinePackage(
    $PSScriptRoot,
    $InstallDir,
    $installDisplayVersion,
    $TargetUserSid,
    $TargetUserAppData,
    [bool]$SkipLanguageListUpdate,
    [System.Action[string]]{ param($dir) Ensure-SmartCantonesePlistDefaults -UserDataDir $dir })

Write-Host "[Install-KeyKeyWin] Installed successfully. Please reboot Windows for KeyKeyWin to operate properly, then press Win+Space to select 'KeyKey'."
