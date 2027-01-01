# DeskHider 构建脚本：配置 -> 编译 Release -> 跑单元测试 -> 复制到 dist\
# 用法：powershell -ExecutionPolicy Bypass -File .\build.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

$cmake = $null
$cmd = Get-Command cmake -ErrorAction SilentlyContinue
if ($cmd) { $cmake = $cmd.Source }
if (-not $cmake) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $found = & $vswhere -products * -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' | Select-Object -First 1
        if ($found) { $cmake = $found }
    }
}
if (-not $cmake) {
    throw '找不到 cmake，请安装 Visual Studio 2022（勾选“使用 C++ 的桌面开发”）或单独安装 CMake。'
}

& $cmake -S $root -B (Join-Path $root 'build') -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $cmake --build (Join-Path $root 'build') --config Release --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& (Join-Path $root 'build\Release\core_tests.exe')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

New-Item -ItemType Directory -Force (Join-Path $root 'dist') | Out-Null
$distExe = Join-Path $root 'dist\DeskHider.exe'
$running = Get-Process -Name 'DeskHider' -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and ($_.Path -ieq $distExe) }
if ($running) {
    Write-Host ''
    Write-Host '构建与测试已通过，但 dist\DeskHider.exe 正在运行，无法覆盖。' -ForegroundColor Yellow
    Write-Host '请先执行以下命令退出旧实例，再重新运行 build.ps1：'
    Write-Host ('  & "' + $distExe + '" --exit')
    exit 2
}
try {
    Copy-Item (Join-Path $root 'build\Release\DeskHider.exe') $distExe -Force
} catch {
    Write-Host ''
    Write-Host ('构建与测试已通过，但复制到 dist 失败：' + $_.Exception.Message) -ForegroundColor Yellow
    Write-Host '请确认 dist\DeskHider.exe 未在运行（可先执行 --exit）且文件未被占用后重试。'
    exit 2
}

Write-Host ''
Write-Host '构建成功：'
Write-Host ('  ' + (Join-Path $root 'build\Release\DeskHider.exe'))
Write-Host ('  ' + (Join-Path $root 'dist\DeskHider.exe'))
