# Run from an x64 Native Tools shell, or reuse this workspace's local tool cache.
[CmdletBinding()]
param([switch]$LocalTools, [switch]$Package,
      [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9_.-]*$')][string]$BuildName = "release")
$ErrorActionPreference = "Stop"
$oldPath = $env:Path
$oldInclude = $env:INCLUDE
$oldLib = $env:LIB
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if ($LocalTools) {
        $deps = "$PWD\out\deps"
        $vc = "$deps\VC\Tools\MSVC\14.44.35207"
        $sdk = "$deps\c"
        $inc = "$sdk\Include\10.0.26100.0"
        $compiler = "$vc\bin\Hostx64\x64"
        if (!(Test-Path -LiteralPath "$compiler\cl.exe") -or !(Test-Path -LiteralPath "$inc\um\Windows.h")) {
            throw "Local compiler cache missing. Use the x64 Native Tools shell without -LocalTools."
        }
        $env:Path = "$compiler;$sdk\bin\10.0.26100.0\x64;$deps\buildtools\cmake\data\bin;$deps\buildtools\bin;$oldPath"
        $env:INCLUDE = "$vc\include;$inc\ucrt;$inc\shared;$inc\um;$inc\winrt;$inc\cppwinrt"
        $env:LIB = "$vc\lib\x64;$sdk\um\x64;$sdk\ucrt\x64"
    }
    $buildDir = "out\$BuildName"
    cmake --preset release -B $buildDir
    if ($LASTEXITCODE) { throw "Configuration failed" }
    cmake --build $buildDir --parallel 4
    if ($LASTEXITCODE) { throw "Build failed" }
    ctest --test-dir $buildDir --output-on-failure
    if ($LASTEXITCODE) { throw "Tests failed" }
    if ($Package) {
        $files = @("$buildDir\FeatherHUD.exe", "$buildDir\PresentMon-LICENSE.txt",
                   "$buildDir\FeatherSensors.exe", "$buildDir\IntelMSR.bin", "$buildDir\AMDFamily17.bin",
                   "$buildDir\PawnIO-Modules-LICENSE.txt", "$buildDir\pio\PawnIO.Modules-0.2.12",
                   "THIRD_PARTY_NOTICES.txt", "README.md")
        Compress-Archive -LiteralPath $files -DestinationPath "out\FeatherHUD-x64.zip" -Force
        Get-FileHash -LiteralPath "out\FeatherHUD-x64.zip"
    }
} finally {
    $env:Path = $oldPath
    $env:INCLUDE = $oldInclude
    $env:LIB = $oldLib
    Pop-Location
}
