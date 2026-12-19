#requires -Version 7
<#
HelmetKey: build the plugin and run the four offline test suites.

    pwsh -NoProfile -File .\src\build.ps1 -Toolchain <folder>     (or set LLVM_MINGW to the folder)
    py -3 -I .\tests\mutants.py <folder>                         (afterwards: the tests must catch 21 broken builds)

Compiler: llvm-mingw 20261117 (LLVM 23.1.6, clang, x86_64, UCRT), unpacked, nothing installed:
    https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117   llvm-mingw-20261117-ucrt-x86_64.zip
    SHA-256 4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412
-Toolchain is the unpacked folder (the one that holds bin\). If the zip lies beside that folder, its hash is checked.

Everything goes to build\ (or -Out): HelmetKey.asi, the test program, the plugin's logs of every test case and
last-run.txt. The same sources and compiler give the same HelmetKey.asi, byte for byte.
The tests load the built plugin into a test program with a stand-in ViceHook.dll and a stand-in game image: no game
and no ViceHook are needed or touched.
#>
param(
    [string]$Toolchain = $env:LLVM_MINGW,
    [string]$Out = (Join-Path (Split-Path $PSScriptRoot -Parent) 'build')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$zipSha256 = '4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412'
$src = $PSScriptRoot
$root = Split-Path $src -Parent
$tests = Join-Path $root 'tests'
if (-not $Toolchain) { throw "Pass the unpacked llvm-mingw-20261117-ucrt-x86_64 folder as -Toolchain (or set LLVM_MINGW)." }
$cxx = Join-Path $Toolchain 'bin\x86_64-w64-mingw32-clang++.exe'
if (-not (Test-Path -LiteralPath $cxx)) {
    throw "No compiler at $cxx. Unpack llvm-mingw-20261117-ucrt-x86_64.zip (SHA-256 $zipSha256) and pass its folder as -Toolchain."
}
$zip = Join-Path (Split-Path $Toolchain -Parent) 'llvm-mingw-20261117-ucrt-x86_64.zip'
if (Test-Path -LiteralPath $zip) {
    $got = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($got -ne $zipSha256) { throw "The toolchain zip's SHA-256 is $got, expected $zipSha256." }
    Write-Host "toolchain zip: SHA-256 as pinned"
}
Write-Host ((& $cxx --version)[0])

function Invoke-Compiler([string]$What, [string[]]$Arguments) {
    Write-Host "compile: $What"
    & $cxx @Arguments
    if ($LASTEXITCODE -ne 0) { throw "compiling $What failed (exit code $LASTEXITCODE)" }
}

$null = New-Item -ItemType Directory -Force -Path $Out, "$Out\tests\mock-full", "$Out\tests\mock-nooptional", "$Out\tests\mock-norequired"
$asi = Join-Path $Out 'HelmetKey.asi'
$exe = Join-Path $Out 'tests\helmetkey_tests.exe'

# The plugin. Warnings are errors. -fms-extensions: __try / __except. No C++ runtime library, no exceptions, no RTTI.
# --no-insert-timestamp: the same sources give the same file. --exclude-all-symbols: nothing is exported.
Invoke-Compiler 'HelmetKey.asi' @(
    '-std=c++17', '-O2', '-Wall', '-Wextra', '-Wformat=2', '-Werror', '-fms-extensions', '-fno-exceptions', '-fno-rtti',
    '-static', '-nostdlib++', '-shared', '-Wl,--no-insert-timestamp', '-Wl,-s', '-Wl,--exclude-all-symbols',
    '-o', $asi, "$src\hk_plugin.cpp", "$src\hk_game.cpp", "$src\hk_core.cpp")

# The stand-in ViceHook.dll, three ways, and the test program.
$mock = @('-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-static', '-nostdlib++', '-shared')
Invoke-Compiler 'tests: ViceHook.dll (full)' ($mock + @('-o', "$Out\tests\mock-full\ViceHook.dll", "$tests\mock_vicehook.cpp"))
Invoke-Compiler 'tests: ViceHook.dll (no optional exports)' ($mock + @('-DMOCK_NO_OPTIONAL', '-o', "$Out\tests\mock-nooptional\ViceHook.dll", "$tests\mock_vicehook.cpp"))
Invoke-Compiler 'tests: ViceHook.dll (a required export missing)' ($mock + @('-DMOCK_NO_REQUIRED', '-o', "$Out\tests\mock-norequired\ViceHook.dll", "$tests\mock_vicehook.cpp"))
Invoke-Compiler 'tests: helmetkey_tests.exe' @('-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-static', '-o', $exe, "$tests\tests.cpp", "$src\hk_core.cpp")

# Run the four suites. Each gets a fresh work folder; the plugin's own logs of every case stay there.
$run = Join-Path $Out 'testrun'
if (Test-Path -LiteralPath $run) { Remove-Item -LiteralPath $run -Recurse -Force }
$null = New-Item -ItemType Directory -Force -Path $run
$suites = [ordered]@{
    main       = "$Out\tests\mock-full\ViceHook.dll"
    nooptional = "$Out\tests\mock-nooptional\ViceHook.dll"
    norequired = "$Out\tests\mock-norequired\ViceHook.dll"
    nohook     = 'none'
}
$hash = (Get-FileHash -LiteralPath $asi -Algorithm SHA256).Hash.ToLowerInvariant()
$lines = [System.Collections.Generic.List[string]]::new()
$lines.Add("HelmetKey offline tests, $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
$lines.Add("plugin under test: HelmetKey.asi, SHA-256 $hash")
$failed = @()
foreach ($suite in $suites.Keys) {
    $arguments = @($asi, $suites[$suite], (Join-Path $run $suite), $suite)
    if ($suite -eq 'main') { $arguments += (Join-Path $root 'HelmetKey.ini') }  # the ini that ships is tested too
    $output = & $exe @arguments 2>&1
    $code = $LASTEXITCODE
    foreach ($line in $output) { $lines.Add([string]$line) }
    $lines.Add("suite ${suite}: exit code $code")
    $lines.Add('')
    $summary = $output | Where-Object { $_ -match 'passed, \d+ failed' } | Select-Object -Last 1
    Write-Host "tests: $summary"
    $output | Where-Object { $_ -match '^\s*FAIL' } | ForEach-Object { Write-Host $_ }
    if ($code -ne 0) { $failed += $suite }
}
$report = Join-Path $Out 'last-run.txt'
Set-Content -LiteralPath $report -Value $lines -Encoding utf8
Write-Host "test output: $report"
if ($failed.Count) { throw "Tests failed in: $($failed -join ', ')." }
Write-Host "all tests passed. $asi  SHA-256 $hash  ($((Get-Item -LiteralPath $asi).Length) bytes)"
