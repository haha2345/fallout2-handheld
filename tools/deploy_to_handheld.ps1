<#
.SYNOPSIS
One-click ADB installer and hot-patch deployer for Android handheld devices.
Note: Debug and Phone APK variants use package ID 'io.github.imbaner.fallout2ce.debug'
(override via -PackageId).
#>
param(
    [string]$PackageId = "io.github.imbaner.fallout2ce",
    [string]$ApkPath = "",
    [string]$ModsRemoteDir = "",
    [string]$Serial = "",
    [string]$AdbPath = "",
    [switch]$SkipApk,
    [switch]$AllowMissingFixDat,
    [switch]$Logcat
)

$ErrorActionPreference = "Stop"

if ($PackageId -notmatch '^[A-Za-z0-9_.]+$') {
    throw "Invalid PackageId '$PackageId': expected only letters, digits, dots, and underscores."
}

function ConvertTo-ShSingleQuoted {
    param([Parameter(Mandatory = $true)][string]$Value)
    return "'" + $Value.Replace("'", "'\''") + "'"
}

$RootDir = Split-Path -Parent $PSScriptRoot
$ReleasesDir = Join-Path $RootDir "releases"
$VersionFile = Join-Path $RootDir "VERSION"
if (-not $ApkPath) {
    if (-not (Test-Path $VersionFile)) {
        if (-not $SkipApk) {
            throw "Missing VERSION file: $VersionFile (or pass -ApkPath explicitly)."
        }
    } else {
        $AppVersion = (Get-Content $VersionFile -Raw).Trim()
        if ($AppVersion -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$' -and -not $SkipApk) {
            throw "Invalid VERSION format '$AppVersion' (expected MAJOR.MINOR.PATCH): $VersionFile"
        }
        $versionedApk = Join-Path $ReleasesDir "Fallout2-Handheld-HF162D-v$AppVersion-arm64.apk"
        $legacyApk = Join-Path $ReleasesDir "Fallout2-Handheld-HF162D-arm64.apk"
        $ApkPath = if (Test-Path $versionedApk) { $versionedApk } else { $legacyApk }
    }
}
if ($ApkPath -and ($ApkPath -match '(?i)-(debug|phone)-|app-(debug|phone)\.apk$') -and ($PackageId -eq 'io.github.imbaner.fallout2ce')) {
    Write-Warning "Selected APK looks like a Debug/Phone build, which uses package ID 'io.github.imbaner.fallout2ce.debug' (pass -PackageId io.github.imbaner.fallout2ce.debug if targeting that build)."
}

$FixDatPath = Join-Path $ReleasesDir "zz_hf162d_handheld_fix.dat"
$ModsOrderPath = Join-Path $ReleasesDir "mods_order_handheld.txt"
$OverlayDir = Join-Path $ReleasesDir "handheld_overlay"

if (-not (Test-Path $ModsOrderPath)) {
    throw "Missing mod load order file: $ModsOrderPath"
}
if (-not (Test-Path $FixDatPath) -and -not $AllowMissingFixDat) {
    throw "Missing HF 1.6.2D fix pack: $FixDatPath. Generate it first via: python tools\audit_hf162d.py --game-dir `"<HF162D_GAME_DIR>`" --build-fix-only (or pass -AllowMissingFixDat to skip)."
}

$adb = $null
if ($AdbPath) {
    if (-not (Test-Path $AdbPath)) {
        throw "Specified -AdbPath not found: $AdbPath"
    }
    $adb = (Resolve-Path $AdbPath).Path
}
if (-not $adb) {
    $adbCmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($adbCmd) { $adb = $adbCmd.Source }
}
foreach ($sdkEnv in @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT)) {
    if (-not $adb -and $sdkEnv) {
        $candidate = Join-Path $sdkEnv "platform-tools\adb.exe"
        if (Test-Path $candidate) { $adb = $candidate }
    }
}
if (-not $adb -and $env:LOCALAPPDATA) {
    $candidate = Join-Path $env:LOCALAPPDATA "Android\Sdk\platform-tools\adb.exe"
    if (Test-Path $candidate) { $adb = $candidate }
}
if (-not $adb) {
    throw "adb.exe not found in PATH, ANDROID_HOME, ANDROID_SDK_ROOT, or LOCALAPPDATA\Android\Sdk (pass -AdbPath to specify)."
}

$adbArgs = if ($Serial) { @("-s", $Serial) } else { @() }

$adbDevicesOut = & $adb devices
if ($LASTEXITCODE -ne 0) {
    throw "adb devices failed with exit code $LASTEXITCODE"
}
$devices = @($adbDevicesOut | Select-String -Pattern "\tdevice$")
if ($Serial) {
    $matched = @($devices | Where-Object { $_.Line -match "^$([regex]::Escape($Serial))\tdevice$" })
    if ($matched.Count -eq 0) {
        throw "Android device '$Serial' is not connected/authorized over ADB."
    }
} elseif ($devices.Count -eq 0) {
    throw "No authorized Android handheld connected over ADB. Enable USB debugging and authorize this PC."
} elseif ($devices.Count -gt 1) {
    $serialList = ($devices | ForEach-Object { ($_.Line -split "`t")[0] }) -join ", "
    throw "Multiple Android devices connected over ADB ($serialList). Re-run with -Serial <device_id>."
}

if (-not $SkipApk) {
    if (-not $ApkPath -or -not (Test-Path $ApkPath)) {
        throw "APK not found: $ApkPath"
    }
    Write-Host "Installing $ApkPath..." -ForegroundColor Cyan
    & $adb @adbArgs install -r $ApkPath
    if ($LASTEXITCODE -ne 0) {
        throw "adb install failed ($LASTEXITCODE)"
    }
}

function Push-RemoteFile {
    param(
        [Parameter(Mandatory = $true)][string]$LocalPath,
        [Parameter(Mandatory = $true)][string]$RemotePath
    )
    $remoteParent = ($RemotePath -replace '/[^/]+$', '')
    $prevEap = $ErrorActionPreference
    try {
        $ErrorActionPreference = "Continue"
        if ($remoteParent) {
            $qParent = ConvertTo-ShSingleQuoted $remoteParent
            & $adb @adbArgs shell "mkdir -p $qParent" 2>$null | Out-Null
        }
        $pushOut = & $adb @adbArgs push $LocalPath $RemotePath 2>&1
        if ($LASTEXITCODE -eq 0) {
            return
        }
        # Android 11-13 FUSE can reject direct `adb push` into /sdcard/Android/data
        # with `remote secure_mkdirs failed: Operation not permitted`. Fall back to
        # staging via /data/local/tmp and copying inside the shell session.
        $leaf = [System.IO.Path]::GetFileName($LocalPath)
        $stagePath = "/data/local/tmp/_f2_deploy_$PID`_$leaf"
        $qStage = ConvertTo-ShSingleQuoted $stagePath
        $qDest = ConvertTo-ShSingleQuoted $RemotePath
        $stageOut = & $adb @adbArgs push $LocalPath $stagePath 2>&1
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to push $LocalPath (direct error: $($pushOut -join ' '); stage error: $($stageOut -join ' '))"
        }
        $cpOut = & $adb @adbArgs shell "cp -f $qStage $qDest; rc=`$?; rm -f $qStage; exit `$rc" 2>&1
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to copy staged file '$stagePath' to '$RemotePath' (cp error: $($cpOut -join ' '); direct error: $($pushOut -join ' '))"
        }
    } finally {
        $ErrorActionPreference = $prevEap
    }
}

if (-not $ModsRemoteDir) {
    $dataGame1 = "/sdcard/Android/data/$PackageId/files/games/1"
    $mediaGame1 = "/sdcard/Android/media/$PackageId/games/1"
    $probeCandidates = @($dataGame1, $mediaGame1)
    $resolvedGameDir = ""
    foreach ($cand in $probeCandidates) {
        $qCand = ConvertTo-ShSingleQuoted $cand
        $hasData = (& $adb @adbArgs shell "[ -f $qCand/master.dat -o -f $qCand/MASTER.DAT -o -f $qCand/fallout2.cfg ] && echo 2 || ([ -d $qCand ] && echo 1 || echo 0)" 2>$null) -join ""
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to probe remote game directory '$cand' (adb shell exit code $LASTEXITCODE)"
        }
        $code = $hasData.Trim()
        if ($code -eq "2") {
            $resolvedGameDir = $cand
            break
        } elseif ($code -eq "1" -and -not $resolvedGameDir) {
            $resolvedGameDir = $cand
        }
    }
    if ($resolvedGameDir) {
        $ModsRemoteDir = "$resolvedGameDir/mods"
    } else {
        Write-Host "Note: Neither $dataGame1 nor $mediaGame1 exists yet. On Android 11+ (Scoped Storage/FUSE), launch the app once before deploying files via ADB so the app creates its game folder." -ForegroundColor Yellow
        $ModsRemoteDir = "$dataGame1/mods"
    }
}
$ModsRemoteDir = $ModsRemoteDir.TrimEnd('/')
if (-not $ModsRemoteDir) {
    throw "Invalid empty -ModsRemoteDir after trimming trailing slashes."
}

$pushedRemoteFiles = New-Object System.Collections.Generic.List[string]

Write-Host "Pushing HF 1.6.2D fix pack and load order to $ModsRemoteDir..." -ForegroundColor Cyan
$qModsRemoteDir = ConvertTo-ShSingleQuoted $ModsRemoteDir
& $adb @adbArgs shell "mkdir -p $qModsRemoteDir" | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "Failed to create remote directory '$ModsRemoteDir' (adb shell exit code $LASTEXITCODE)"
}
if (Test-Path $FixDatPath) {
    $remoteFixDat = "$ModsRemoteDir/zz_hf162d_handheld_fix.dat"
    Push-RemoteFile -LocalPath $FixDatPath -RemotePath $remoteFixDat
    $pushedRemoteFiles.Add($remoteFixDat)
}
if (Test-Path $ModsOrderPath) {
    $remoteModsOrder = "$ModsRemoteDir/mods_order.txt"
    Push-RemoteFile -LocalPath $ModsOrderPath -RemotePath $remoteModsOrder
    $pushedRemoteFiles.Add($remoteModsOrder)
}

$GameRemoteDir = if ($ModsRemoteDir -match '/mods$') {
    $ModsRemoteDir -replace '/mods$', ''
} else {
    Write-Warning "-ModsRemoteDir ('$ModsRemoteDir') does not end with '/mods'; using its parent directory for ddraw.ini and handheld_guide.txt."
    ($ModsRemoteDir -replace '/[^/]+$', '')
}
if (Test-Path $OverlayDir) {
    Write-Host "Pushing physical GBK .ini (ddraw.ini, mods/*.ini) and handheld_guide.txt overlay to $GameRemoteDir..." -ForegroundColor Cyan
    $ddrawIni = Join-Path $OverlayDir "ddraw.ini"
    if (Test-Path $ddrawIni) {
        $remoteDdraw = "$GameRemoteDir/ddraw.ini"
        Push-RemoteFile -LocalPath $ddrawIni -RemotePath $remoteDdraw
        $pushedRemoteFiles.Add($remoteDdraw)
    }
    $guideTxt = Join-Path $OverlayDir "handheld_guide.txt"
    if (Test-Path $guideTxt) {
        $remoteGuide = "$GameRemoteDir/handheld_guide.txt"
        Push-RemoteFile -LocalPath $guideTxt -RemotePath $remoteGuide
        $pushedRemoteFiles.Add($remoteGuide)
    }
    $modsOverlayDir = Join-Path $OverlayDir "mods"
    if (Test-Path $modsOverlayDir) {
        Get-ChildItem $modsOverlayDir -File -Filter "*.ini" | ForEach-Object {
            $remoteIni = "$ModsRemoteDir/$($_.Name)"
            Push-RemoteFile -LocalPath $_.FullName -RemotePath $remoteIni
            $pushedRemoteFiles.Add($remoteIni)
        }
    }
}

if ($pushedRemoteFiles.Count -gt 0) {
    $chmodTargets = ($pushedRemoteFiles | ForEach-Object { ConvertTo-ShSingleQuoted $_ }) -join " "
    & $adb @adbArgs shell "chmod a+rw $chmodTargets 2>/dev/null || true" | Out-Null
}

Write-Host "Cleaning stale loose .msg shadows under $GameRemoteDir/data/text (case-insensitive CHS/chs/Chs/chinese)..." -ForegroundColor Cyan
$qGameRemoteDir = ConvertTo-ShSingleQuoted $GameRemoteDir
$staleCleanup = (
    "set -e; if [ -d $qGameRemoteDir ]; then cd -- $qGameRemoteDir; " +
    'for d in [Dd][Aa][Tt][Aa]/[Tt][Ee][Xx][Tt]/[Cc][Hh][Ss] [Dd][Aa][Tt][Aa]/[Tt][Ee][Xx][Tt]/[Cc][Hh][Ii][Nn][Ee][Ss][Ee]; do ' +
    '[ -d $d ] || continue; ' +
    'for f in ' +
    '$d/[Dd][Ii][Aa][Ll][Oo][Gg]/[Vv][Cc][Cc][Aa][Ss][Ii][Dd][Yy].[Mm][Ss][Gg] ' +
    '$d/[Dd][Ii][Aa][Ll][Oo][Gg]/[Ee][Cc][Tt][Rr][Aa][Pp][Pp][Rr].[Mm][Ss][Gg] ' +
    '$d/[Gg][Aa][Mm][Ee]/[Mm][Aa][Pp].[Mm][Ss][Gg] ' +
    '$d/[Gg][Aa][Mm][Ee]/[Ss][Cc][Rr][Nn][Aa][Mm][Ee].[Mm][Ss][Gg]; do ' +
    'if [ -f $f ]; then rm -f -- $f; fi; ' +
    'done; done; fi; true'
)
& $adb @adbArgs shell $staleCleanup | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "Failed to clean stale loose .msg files under '$GameRemoteDir/data/text' (adb shell exit code $LASTEXITCODE)"
}

Write-Host "Deployment complete." -ForegroundColor Green

if ($Logcat) {
    Write-Host "Streaming Fallout2-CE / CJK / Gamepad logs (Ctrl+C to stop)..." -ForegroundColor Yellow
    & $adb @adbArgs logcat -s "SDL:V" "SDL/APP:V" "Fallout2:V" "Games:V" "F2CrashLog:V" "ImportActivity:V" "GamesActivity:V" "FalloutUpdate:V" "fallout2-ce:V" "*:E"
}
