# DeskHider automated test entry: build test targets -> core_tests -> interactive desktop E2E.
# Usage:
#   powershell -ExecutionPolicy Bypass -File .\scripts\run-e2e.ps1
#   powershell -ExecutionPolicy Bypass -File .\scripts\run-e2e.ps1 -Filter auto_both
param(
    [string]$Filter = '',
    [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
$build = Join-Path $root 'build'

function Find-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $found = & $vswhere -products * -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' | Select-Object -First 1
        if ($found) { return $found }
    }
    return $null
}

if (-not $SkipBuild) {
    $cmake = Find-CMake
    if (-not $cmake) { throw 'cmake was not found. Install Visual Studio 2022 Desktop C++ workload or CMake.' }
    & $cmake -S $root -B $build -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $cmake --build $build --config Release --target DeskHider DeskHiderTest window_fixture e2e_runner core_tests --parallel
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$core = Join-Path $build 'Release\core_tests.exe'
& $core
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$runner = Join-Path $build 'Release\e2e_runner.exe'
if (-not (Test-Path -LiteralPath $runner)) { throw ('E2E runner was not found: ' + $runner) }
if ($Filter) {
    & $runner --filter $Filter
} else {
    & $runner
}
exit $LASTEXITCODE
