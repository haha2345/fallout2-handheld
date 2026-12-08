<#
.SYNOPSIS
Builds Fallout 2 HF 1.6.2D Android Handheld APK locally and packages it to releases/.
#>
param(
    [ValidateSet("Release", "Phone", "Debug")]
    [string]$Variant = "Release",
    [string]$Abi = "arm64-v8a",
    [int]$ProxyPort = 0
)

$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent $PSScriptRoot
$AndroidDir = Join-Path $RootDir "engine\os\android"
$ReleasesDir = Join-Path $RootDir "releases"

if (-not $env:JAVA_HOME) {
    $jdkCandidates = @(
        "C:\Program Files\Java\jdk-17",
        "C:\Program Files\Eclipse Adoptium\jdk-17*"
    )
    foreach ($pattern in $jdkCandidates) {
        $match = Get-Item $pattern -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($match) {
            $env:JAVA_HOME = $match.FullName
            break
        }
    }
}

if (-not $env:ANDROID_HOME) {
    $sdkCandidates = @(
        "D:\Android\Sdk",
        (Join-Path $env:LOCALAPPDATA "Android\Sdk")
    )
    foreach ($candidate in $sdkCandidates) {
        if ($candidate -and (Test-Path $candidate)) {
            $env:ANDROID_HOME = $candidate
            break
        }
    }
}

if ($ProxyPort -gt 0) {
    $env:GRADLE_OPTS = "-Dhttp.proxyHost=127.0.0.1 -Dhttp.proxyPort=$ProxyPort -Dhttps.proxyHost=127.0.0.1 -Dhttps.proxyPort=$ProxyPort"
}

$gradleTask = switch ($Variant) {
    "Release" { "assembleRelease" }
    "Phone"   { "assemblePhone" }
    "Debug"   { "assembleDebug" }
}

Write-Host "Building $gradleTask (ABI: $Abi)..." -ForegroundColor Cyan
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
$outName = if ($Variant -eq "Release") {
    "Fallout2-Handheld-HF162D-arm64.apk"
} else {
    "Fallout2-Handheld-HF162D-$($Variant.ToLower())-arm64.apk"
}
$destApk = Join-Path $ReleasesDir $outName
Copy-Item -Force $builtApk $destApk

$hash = (Get-FileHash -Algorithm SHA256 $destApk).Hash.ToLower()
Set-Content -Path "$destApk.sha256" -Value "$hash  $outName" -Encoding Ascii

Write-Host "Packaged APK: $destApk" -ForegroundColor Green
Write-Host "SHA-256:      $hash" -ForegroundColor Green
