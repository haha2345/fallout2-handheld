<#
.SYNOPSIS
Builds Fallout 2 HF 1.6.2D Android Handheld APK locally and packages it to releases/.
#>
param(
    [ValidateSet("Release", "Phone", "Debug")]
    [string]$Variant = "Release",
    [string]$Abi = "arm64-v8a",
    [int]$ProxyPort = 0,
    [string]$SdkDir = "",
    [switch]$UseLocalDepCache
)

$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent $PSScriptRoot
$AndroidDir = Join-Path $RootDir "engine\os\android"
$ReleasesDir = Join-Path $RootDir "releases"

$VersionFile = Join-Path $RootDir "VERSION"
$EngineVersionFile = Join-Path $RootDir "engine\VERSION"
if (-not (Test-Path $VersionFile)) {
    throw "Missing root VERSION file: $VersionFile"
}
if (-not (Test-Path $EngineVersionFile)) {
    throw "Missing engine VERSION file: $EngineVersionFile"
}
$AppVersion = (Get-Content $VersionFile -Raw).Trim()
$EngineVersion = (Get-Content $EngineVersionFile -Raw).Trim()
if ($AppVersion -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
    throw "Invalid VERSION format '$AppVersion' (expected MAJOR.MINOR.PATCH): $VersionFile"
}
if ($AppVersion -ne $EngineVersion) {
    throw "VERSION mismatch: root='$AppVersion' vs engine='$EngineVersion'"
}

$savedEnv = @{}
function Set-ScopedEnv {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$Value
    )
    if (-not $savedEnv.ContainsKey($Name)) {
        $savedEnv[$Name] = [System.Environment]::GetEnvironmentVariable($Name, "Process")
    }
    Set-Item -Path "Env:$Name" -Value $Value
}

try {
    if (-not $env:JAVA_HOME) {
        $jdkCandidates = @(
            "C:\Program Files\Java\jdk-17",
            "C:\Program Files\Eclipse Adoptium\jdk-17*"
        )
        foreach ($pattern in $jdkCandidates) {
            $match = Get-Item $pattern -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($match) {
                Set-ScopedEnv -Name "JAVA_HOME" -Value $match.FullName
                break
            }
        }
    }

    if ($SdkDir) {
        if (-not (Test-Path $SdkDir)) {
            throw "Specified -SdkDir not found: $SdkDir"
        }
        Set-ScopedEnv -Name "ANDROID_HOME" -Value (Resolve-Path $SdkDir).Path
    } elseif (-not $env:ANDROID_HOME) {
        $sdkCandidates = @()
        if ($env:ANDROID_SDK_ROOT) {
            $sdkCandidates += $env:ANDROID_SDK_ROOT
        }
        if ($env:LOCALAPPDATA) {
            $sdkCandidates += (Join-Path $env:LOCALAPPDATA "Android\Sdk")
        }
        foreach ($candidate in $sdkCandidates) {
            if ($candidate -and (Test-Path $candidate)) {
                Set-ScopedEnv -Name "ANDROID_HOME" -Value $candidate
                break
            }
        }
    }

    if ($ProxyPort -gt 0) {
        $proxyOpts = "-Dhttp.proxyHost=127.0.0.1 -Dhttp.proxyPort=$ProxyPort -Dhttps.proxyHost=127.0.0.1 -Dhttps.proxyPort=$ProxyPort"
        $mergedGradleOpts = if ($env:GRADLE_OPTS) { "$($env:GRADLE_OPTS) $proxyOpts" } else { $proxyOpts }
        Set-ScopedEnv -Name "GRADLE_OPTS" -Value $mergedGradleOpts
        Set-ScopedEnv -Name "HTTP_PROXY" -Value "http://127.0.0.1:$ProxyPort"
        Set-ScopedEnv -Name "HTTPS_PROXY" -Value "http://127.0.0.1:$ProxyPort"
    } elseif (-not $env:HTTPS_PROXY -and $env:USERPROFILE) {
        $userGradleProps = Join-Path $env:USERPROFILE ".gradle\gradle.properties"
        if (Test-Path $userGradleProps) {
            $propText = Get-Content $userGradleProps -Raw
            if ($propText -and ($propText -match "(?m)^\s*systemProp\.https\.proxyHost\s*=\s*(\S+)")) {
                $pHost = $Matches[1]
                if ($propText -match "(?m)^\s*systemProp\.https\.proxyPort\s*=\s*(\d+)") {
                    $pPort = $Matches[1]
                    Set-ScopedEnv -Name "HTTP_PROXY" -Value "http://${pHost}:${pPort}"
                    Set-ScopedEnv -Name "HTTPS_PROXY" -Value "http://${pHost}:${pPort}"
                }
            }
        }
    }

    $gradleTask = switch ($Variant) {
        "Release" { "assembleRelease" }
        "Phone"   { "assemblePhone" }
        "Debug"   { "assembleDebug" }
    }

    # Opt-in (-UseLocalDepCache): reuse already-fetched CMake FetchContent repositories
    # from an existing .cxx directory when VERSION/arguments change, avoiding 100MB+ re-clones.
    $cxxRoot = Join-Path $AndroidDir "app\.cxx"
    if ($UseLocalDepCache -and (Test-Path $cxxRoot)) {
        $depMirrors = @(
            @{ Dir = "zlib-src";       Url = "https://github.com/madler/zlib" },
            @{ Dir = "sdl2-src";       Url = "https://github.com/libsdl-org/SDL" },
            @{ Dir = "xz-src";         Url = "https://github.com/tukaani-project/xz" },
            @{ Dir = "libarchive-src"; Url = "https://github.com/libarchive/libarchive" }
        )
        $baseCount = 0
        if ($env:GIT_CONFIG_COUNT -and [int]::TryParse($env:GIT_CONFIG_COUNT, [ref]$baseCount) -and $baseCount -gt 0) {
            $cfgIdx = $baseCount
        } else {
            $cfgIdx = 0
        }
        $addedMirrors = 0
        foreach ($m in $depMirrors) {
            $cached = Get-ChildItem -Path $cxxRoot -Directory -Recurse -Filter $m.Dir -ErrorAction SilentlyContinue |
                Where-Object { (Test-Path (Join-Path $_.FullName "CMakeLists.txt")) -and (Test-Path (Join-Path $_.FullName ".git\HEAD")) } |
                Select-Object -First 1
            if ($cached) {
                $localUrl = ($cached.FullName -replace '\\', '/')
                Set-ScopedEnv -Name "GIT_CONFIG_KEY_$cfgIdx" -Value "url.$localUrl.insteadOf"
                Set-ScopedEnv -Name "GIT_CONFIG_VALUE_$cfgIdx" -Value $m.Url
                $cfgIdx++
                $addedMirrors++
            }
        }
        if ($addedMirrors -gt 0) {
            Set-ScopedEnv -Name "GIT_CONFIG_COUNT" -Value "$cfgIdx"
            Write-Host "Using $addedMirrors local CMake FetchContent Git cache(s) under app/.cxx" -ForegroundColor DarkGray
        }
    }

    Write-Host "Building $gradleTask (ABI: $Abi, Version: v$AppVersion)..." -ForegroundColor Cyan
    Push-Location $AndroidDir
    try {
        & .\gradlew.bat --no-daemon $gradleTask "-PabiFilters=$Abi"
        if ($LASTEXITCODE -ne 0) {
            throw "Gradle build failed with exit code $LASTEXITCODE"
        }
    }
    finally {
        Pop-Location
    }

    $apkSubPath = switch ($Variant) {
        "Release" { "app\build\outputs\apk\release\app-release.apk" }
        "Phone"   { "app\build\outputs\apk\phone\app-phone.apk" }
        "Debug"   { "app\build\outputs\apk\debug\app-debug.apk" }
    }

    $builtApk = Join-Path $AndroidDir $apkSubPath
    if (-not (Test-Path $builtApk)) {
        throw "Expected APK not found at $builtApk"
    }

    New-Item -ItemType Directory -Force -Path $ReleasesDir | Out-Null
    $abiSuffix = switch ($Abi) {
        "arm64-v8a"   { "arm64" }
        "armeabi-v7a" { "armv7" }
        "x86"         { "x86" }
        "x86_64"      { "x86_64" }
        default       { if ($Abi -match ",") { "universal" } else { ($Abi -replace "[^A-Za-z0-9_-]", "_") } }
    }
    $outName = if ($Variant -eq "Release") {
        "Fallout2-Handheld-HF162D-v$AppVersion-$abiSuffix.apk"
    } else {
        "Fallout2-Handheld-HF162D-$($Variant.ToLower())-v$AppVersion-$abiSuffix.apk"
    }
    $destApk = Join-Path $ReleasesDir $outName
    Copy-Item -Force $builtApk $destApk

    $hash = (Get-FileHash -Algorithm SHA256 $destApk).Hash.ToLower()
    [System.IO.File]::WriteAllText("$destApk.sha256", "$hash  $outName`n", [System.Text.Encoding]::ASCII)

    Write-Host "Version:      v$AppVersion" -ForegroundColor Green
    Write-Host "Packaged APK: $destApk" -ForegroundColor Green
    Write-Host "SHA-256:      $hash" -ForegroundColor Green
}
finally {
    foreach ($entry in $savedEnv.GetEnumerator()) {
        if ($null -eq $entry.Value) {
            Remove-Item -Path "Env:$($entry.Key)" -ErrorAction SilentlyContinue
        } else {
            Set-Item -Path "Env:$($entry.Key)" -Value $entry.Value
        }
    }
}
