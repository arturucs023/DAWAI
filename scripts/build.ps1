# Build sin CMake: localiza Visual Studio (vswhere) y compila con MSVC (cl).
# Uso: .\scripts\build.ps1            (compila daw.exe y daw_tests.exe en .\build)
#      .\scripts\build.ps1 -RunTests
param([switch]$RunTests)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null

# Localizar vcvars64.bat
$vcvars = $null
if ($env:VCVARS64 -and (Test-Path $env:VCVARS64)) { $vcvars = $env:VCVARS64 }
if (-not $vcvars) {
    $vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -property installationPath 2>$null
        if ($vsPath) {
            $candidate = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { $vcvars = $candidate }
        }
    }
}
if (-not $vcvars) {
    $candidates = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio\2022\*\VC\Auxiliary\Build\vcvars64.bat' -ErrorAction SilentlyContinue
    if ($candidates) { $vcvars = $candidates[0].FullName }
}
if (-not $vcvars) {
    throw 'No se encontró Visual Studio 2022 (vcvars64.bat). Instala "Build Tools" con la carga C++ o define VCVARS64.'
}
Write-Host "vcvars64: $vcvars"

$libSources = @(
    'src\json\Json.cpp',
    'src\core\Project.cpp',
    'src\core\Commands.cpp',
    'src\audio\Wav.cpp',
    'src\audio\Render.cpp',
    'src\audio\Wasapi.cpp',
    'src\audio\Analysis.cpp',
    'src\audio\Effects.cpp',
    'src\audio\Pdc.cpp',
    'src\audio\Loudness.cpp',
    'src\audio\Mp3.cpp',
    'src\audio\Recording.cpp',
    'src\ai\McpServer.cpp',
    'src\plugins\ClapHost.cpp'
) | ForEach-Object { Join-Path $root $_ }

$commonFlags = '/nologo /std:c++20 /EHsc /W4 /O2 /MD /Isrc /Ithird_party\clap\include'
$targets = @(
    @{ Src = @('src\main.cpp'); Out = 'build\daw.exe'; Extra = '' },
    @{ Src = @('tests\tests.cpp'); Out = 'build\daw_tests.exe'; Extra = '' },
    @{ Src = @('tests\clap_test_plugin.cpp'); Out = 'build\daw-test.clap'; LibOnly = $true },
    @{ Src = @('src\gui_main.cpp'); Out = 'build\daw-gui.exe' }
)

$cmdPath = Join-Path $build 'build.cmd'
$lines = @('@echo off', "call `"$vcvars`" >nul 2>&1", "cd /d `"$root`"")
foreach ($t in $targets) {
    if ($t.LibOnly) {
        $srcs = ($t.Src | ForEach-Object { Join-Path $root $_ }) -join ' '
        $out = Join-Path $root $t.Out
        $lines += "cl $commonFlags /LD /Fe:`"$out`" $srcs"
    } else {
        $srcs = ($t.Src + $libSources) -join ' '
        $out = Join-Path $root $t.Out
        $lines += "cl $commonFlags /Fe:`"$out`" $srcs /link ole32.lib avrt.lib uuid.lib user32.lib gdi32.lib comdlg32.lib"
    }
    $lines += 'if errorlevel 1 goto :error'
}
$lines += 'goto :done'
$lines += ':error'
$lines += 'echo BUILD FAILED'
$lines += 'exit /b 1'
$lines += ':done'
$lines += 'echo BUILD OK'
Set-Content -Path $cmdPath -Value $lines -Encoding Ascii

& cmd /c $cmdPath
if ($LASTEXITCODE -ne 0) { throw "La compilación falló (código $LASTEXITCODE). Revisa la salida." }

if ($RunTests) {
    & (Join-Path $build 'daw_tests.exe')
    if ($LASTEXITCODE -ne 0) { throw "Tests con fallos (código $LASTEXITCODE)." }
}
