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
    'src\plugins\ClapHost.cpp',
    'src\plugins\Vst3Host.cpp',
    'third_party\vst3sdk\pluginterfaces\base\coreiids.cpp',
    'third_party\vst3sdk\pluginterfaces\base\funknown.cpp',
    'third_party\vst3sdk\public.sdk\source\vst\vstinitiids.cpp',
    'third_party\vst3sdk\public.sdk\source\common\commoniids.cpp'
) | ForEach-Object { Join-Path $root $_ }

$commonFlags = '/nologo /std:c++20 /EHsc /W4 /O2 /MD /DNDEBUG /Isrc /Ithird_party\clap\include /Ithird_party\vst3sdk'
$targets = @(
    @{ Src = @('src\main.cpp'); Out = 'build\daw.exe'; Extra = '' },
    @{ Src = @('tests\tests.cpp'); Out = 'build\daw_tests.exe'; Extra = '' },
    @{ Src = @('tests\clap_test_plugin.cpp'); Out = 'build\daw-test.clap'; LibOnly = $true },
    @{ Src = @('src\gui_main.cpp'); Out = 'build\daw-gui.exe' },
    @{ Src = @('tests\vst3_test_plugin.cpp'); Out = 'build\daw-test-vst.vst3'; LibOnly = $true; Sdk = $true }
)

$cmdPath = Join-Path $build 'build.cmd'
$lines = @('@echo off', "call `"$vcvars`" >nul 2>&1", "cd /d `"$root`"")
foreach ($t in $targets) {
    if ($t.LibOnly) {
        $extraSrcs = @()
        if ($t.Sdk) {
            $sdkFiles = @(
                'public.sdk\source\vst\vstaudioeffect.cpp','public.sdk\source\vst\vstbus.cpp',
                'public.sdk\source\vst\vstcomponent.cpp','public.sdk\source\vst\vstcomponentbase.cpp',
                'public.sdk\source\vst\vsteditcontroller.cpp','public.sdk\source\vst\vstinitiids.cpp',
                'public.sdk\source\vst\vstnoteexpressiontypes.cpp','public.sdk\source\vst\vstparameters.cpp',
                'public.sdk\source\vst\vstpresetfile.cpp','public.sdk\source\vst\vstrepresentation.cpp',
                'public.sdk\source\common\commoniids.cpp','public.sdk\source\common\commonstringconvert.cpp',
                'public.sdk\source\common\memorystream.cpp','public.sdk\source\common\openurl.cpp',
                'public.sdk\source\common\pluginview.cpp',
                'pluginterfaces\base\funknown.cpp','pluginterfaces\base\coreiids.cpp',
                'pluginterfaces\base\ustring.cpp','pluginterfaces\base\conststringtable.cpp',
                'public.sdk\source\common\readfile.cpp','public.sdk\source\common\systemclipboard_win32.cpp',
                'public.sdk\source\common\threadchecker_win32.cpp',
                'public.sdk\source\vst\utility\stringconvert.cpp','public.sdk\source\vst\utility\dataexchange.cpp',
                'base\source\baseiids.cpp','base\source\fbuffer.cpp','base\source\fdebug.cpp',
                'base\source\fdynlib.cpp','base\source\fobject.cpp','base\source\fstreamer.cpp',
                'base\source\fstring.cpp','base\source\timer.cpp','base\source\updatehandler.cpp',
                'base\thread\source\flock.cpp','base\thread\source\fcondition.cpp'
            )
            $extraSrcs = @($sdkFiles | ForEach-Object { Join-Path (Join-Path $root 'third_party\vst3sdk') $_ })
        }
        $srcs = (@($t.Src | ForEach-Object { Join-Path $root $_ }) + $extraSrcs) -join ' '
        $out = Join-Path $root $t.Out
        $lines += "cl $commonFlags /DNDEBUG /LD /Ithird_party\vst3sdk /Fe:`"$out`" $srcs user32.lib gdi32.lib shell32.lib ole32.lib"
    } else {
        $srcs = ($t.Src + $libSources) -join ' '
        $out = Join-Path $root $t.Out
        $lines += "cl $commonFlags /Fe:`"$out`" $srcs /link ole32.lib avrt.lib uuid.lib user32.lib gdi32.lib comdlg32.lib ws2_32.lib mfplat.lib mfuuid.lib"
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
