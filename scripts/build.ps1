# Build incremental (optimizacion de compilacion, ver PHASE_TEST_OPTIMIZATION_REPORT.md).
# Compila cada .cpp UNA vez a build/obj y enlaza los targets reutilizando objetos.
# Invalidacion conservadora: un objeto se recompila si su fuente o CUALQUIER
# cabecera del proyecto es mas reciente que el objeto. -Full fuerza todo.
# Uso: .\scripts\build.ps1 [-RunTests] [-Full]
param([switch]$RunTests, [switch]$Full)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'
$objDir = Join-Path $build 'obj'
$objSdkDir = Join-Path $build 'obj-sdk'
New-Item -ItemType Directory -Force -Path $build, $objDir, $objSdkDir | Out-Null
$sw = [System.Diagnostics.Stopwatch]::StartNew()

if ($Full) {
    Remove-Item -Recurse -Force $objDir, $objSdkDir -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $objDir, $objSdkDir | Out-Null
}

# Localizar vcvars64.bat (vswhere o busqueda estandar)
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
    throw 'No se encontro Visual Studio 2022 (vcvars64.bat). Instala "Build Tools" con la carga C++ o define VCVARS64.'
}

$libSources = @(
    'src\json\Json.cpp',
    'src\core\Project.cpp',
    'src\core\Commands.cpp',
    'src\audio\Wav.cpp',
    'src\audio\Render.cpp',
    'src\audio\Wasapi.cpp',
    'src\audio\Analysis.cpp',
    'src\audio\Effects.cpp',
    'src\audio\NativeInstruments.cpp',
    'src\audio\TimeStretch.cpp',
    'src\audio\AudioFile.cpp',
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
)
$mainSources = @('src\main.cpp', 'src\gui_studio_main.cpp', 'tests\tests.cpp')
$allLibCpp = @($libSources) + @($mainSources)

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
$fixtureCpp = @('tests\clap_test_plugin.cpp', 'tests\vst3_test_plugin.cpp')

# Tiempo mas reciente de cualquier cabecera (invalidacion conservadora).
$headerRoots = @(
    (Join-Path $root 'src'),
    (Join-Path $root 'third_party\clap\include'),
    (Join-Path $root 'third_party\vst3sdk\pluginterfaces'),
    (Join-Path $root 'third_party\vst3sdk\base'),
    (Join-Path $root 'third_party\vst3sdk\public.sdk\source')
)
$newestHeader = (Get-ChildItem $headerRoots -Recurse -Include *.h, *.hpp -File |
    Measure-Object LastWriteTime -Maximum).Maximum

function Get-ObjPath($srcRel, $objDirPath) {
    $base = [System.IO.Path]::GetFileNameWithoutExtension($srcRel)
    return (Join-Path $objDirPath "$base.obj")
}
function Test-Stale($srcAbs, $objPath) {
    if (-not (Test-Path $objPath)) { return $true }
    $objTime = (Get-Item $objPath).LastWriteTime
    if ((Get-Item $srcAbs).LastWriteTime -gt $objTime) { return $true }
    if ($newestHeader -gt $objTime) { return $true }
    return $false
}

# Basenames unicos (cl /Fo nombra por basename): abortar si hay colision.
function Assert-UniqueBasenames($rels, $label) {
    $groups = $rels | Group-Object { [System.IO.Path]::GetFileName($_) }
    $dups = $groups | Where-Object Count -gt 1
    if ($dups) { throw "Basenames duplicados en $label (`cl /Fo colisionaria): $($dups.Name -join ', ')" }
}
Assert-UniqueBasenames $allLibCpp 'lib'
Assert-UniqueBasenames (@($fixtureCpp) + $sdkFiles) 'fixtures-sdk'

$staleLib = @($allLibCpp | Where-Object { Test-Stale (Join-Path $root $_) (Get-ObjPath $_ $objDir) })
$staleSdk = @((@($fixtureCpp) + $sdkFiles) | Where-Object {
    $rel = $_
    $obj = Get-ObjPath $rel $objSdkDir
    $abs = if ($rel -like 'tests\*') { Join-Path $root $rel } else { Join-Path (Join-Path $root 'third_party\vst3sdk') $rel }
    Test-Stale $abs $obj
})

$commonFlags = '/nologo /std:c++20 /EHsc /W4 /O2 /MD /DNDEBUG /Isrc /Ithird_party\clap\include /Ithird_party\vst3sdk'

# ccache opcional: solo si esta en PATH (no se introduce dependencia nueva).
$ccachePrefix = ''
if (Get-Command ccache -ErrorAction SilentlyContinue) {
    $ccachePrefix = 'ccache '
    Write-Host 'ccache detectado: se usara como prefijo de cl'
}

$lines = @('@echo off', "call `"$vcvars`" >nul 2>&1", "cd /d `"$root`"")
if ($staleLib.Count -gt 0) {
    $srcs = ($staleLib | ForEach-Object { '"' + (Join-Path $root $_) + '"' }) -join ' '
    $lines += "${ccachePrefix}cl $commonFlags /MP /c /Fo`"$objDir/`" $srcs"
    $lines += 'if errorlevel 1 goto :error'
}
if ($staleSdk.Count -gt 0) {
    $srcs = ($staleSdk | ForEach-Object {
        $abs = if ($_ -like 'tests\*') { Join-Path $root $_ } else { Join-Path (Join-Path $root 'third_party\vst3sdk') $_ }
        '"' + $abs + '"'
    }) -join ' '
    $lines += "${ccachePrefix}cl $commonFlags /MP /c /Fo`"$objSdkDir/`" $srcs /D_WINDOWS"
    $lines += 'if errorlevel 1 goto :error'
}

function ObjList($rels, $dir) { ($rels | ForEach-Object { '"' + (Get-ObjPath $_ $dir) + '"' }) -join ' ' }
$libObjs = ObjList $libSources $objDir
$mainObj = Get-ObjPath 'src\main.cpp' $objDir
$guiObj = Get-ObjPath 'src\gui_studio_main.cpp' $objDir
$testsObj = Get-ObjPath 'tests\tests.cpp' $objDir
$clapFixtureObj = Get-ObjPath 'tests\clap_test_plugin.cpp' $objSdkDir
$vst3FixtureObjs = ObjList (@('tests\vst3_test_plugin.cpp') + $sdkFiles) $objSdkDir

$linkLibs = 'ole32.lib avrt.lib uuid.lib user32.lib gdi32.lib comdlg32.lib ws2_32.lib mfplat.lib mfuuid.lib'
$lines += "cl $commonFlags /Fe:`"$(Join-Path $build 'daw.exe')`" `"$mainObj`" $libObjs /link $linkLibs"
$lines += 'if errorlevel 1 goto :error'
$lines += "cl $commonFlags /Fe:`"$(Join-Path $build 'daw_tests.exe')`" `"$testsObj`" $libObjs /link $linkLibs"
$lines += 'if errorlevel 1 goto :error'
$lines += "cl $commonFlags /Fe:`"$(Join-Path $build 'daw-gui.exe')`" `"$guiObj`" $libObjs /link $linkLibs"
$lines += 'if errorlevel 1 goto :error'
$lines += "cl $commonFlags /LD /Fe:`"$(Join-Path $build 'daw-test.clap')`" `"$clapFixtureObj`""
$lines += 'if errorlevel 1 goto :error'
$lines += "cl $commonFlags /LD /Fe:`"$(Join-Path $build 'daw-test-vst.vst3')`" $vst3FixtureObjs /link user32.lib gdi32.lib shell32.lib ole32.lib"
$lines += 'if errorlevel 1 goto :error'
$lines += 'goto :done'
$lines += ':error'
$lines += 'echo BUILD FAILED'
$lines += 'exit /b 1'
$lines += ':done'
$lines += 'echo BUILD OK'
$cmdPath = Join-Path $build 'build.cmd'
Set-Content -Path $cmdPath -Value $lines -Encoding Ascii

Write-Host "vcvars64: $vcvars"
Write-Host "objetos lib a recompilar: $($staleLib.Count)/$($allLibCpp.Count); sdk/fixtures: $($staleSdk.Count)/$(@($fixtureCpp).Count + $sdkFiles.Count)"
& cmd /c $cmdPath
$code = $LASTEXITCODE
$sw.Stop()
$info = "build_seconds=$([math]::Round($sw.Elapsed.TotalSeconds,1)) lib_recompiled=$($staleLib.Count) sdk_recompiled=$($staleSdk.Count) full=$Full exit=$code"
Write-Host $info
$info | Out-File -Append (Join-Path $build 'build-times.txt') -Encoding ascii
if ($code -ne 0) { throw "La compilacion fallo (codigo $code). Revisa build\build.cmd / la salida." }

if ($RunTests) {
    & (Join-Path $build 'daw_tests.exe')
    if ($LASTEXITCODE -ne 0) { throw "Tests con fallos (codigo $LASTEXITCODE)." }
}
