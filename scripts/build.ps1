# Wrapper CMake de DAWAI (Fase 1 - migracion Qt 6).
# Sustituye al build artesanal por CMake + CMakePresets.json; mantiene los
# parametros historicos -RunTests y -Full.
#
# Uso:
#   .\scripts\build.ps1                         # auto: Qt si esta instalado; si no, core-only
#   .\scripts\build.ps1 -Mode core              # solo nucleo (sin Qt)
#   .\scripts\build.ps1 -Mode qt -RunTests      # DAWAI Studio Qt + tests
#   .\scripts\build.ps1 -Mode qt -Deploy        # instala con windeployqt en build\qt-release\clean
#   .\scripts\build.ps1 -Full -RunTests         # rebuild limpio + tests (compatible)
#   .\scripts\build.ps1 -Preset windows-qt-debug -Config Debug -RunTests
param(
    [ValidateSet('auto', 'qt', 'core')]
    [string]$Mode = 'auto',
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [string]$Preset = '',
    [switch]$RunTests,
    [switch]$Full,
    [switch]$Clean,
    [switch]$Deploy
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

function Find-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $candidates = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\Scripts\cmake.exe'),
        (Join-Path $env:APPDATA 'Python\Python312\Scripts\cmake.exe')
    )
    foreach ($c in $candidates) { if (Test-Path $c) { return $c } }
    throw "CMake >= 3.25 no encontrado. Instala con: python -m pip install cmake==4.4.4"
}

function Find-CTest([string]$cmakeExe) {
    $ctest = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'
    if (Test-Path $ctest) { return $ctest }
    $cmd = Get-Command ctest -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    throw "ctest no encontrado junto a CMake ($cmakeExe)"
}

$cmake = Find-CMake
$ctest = Find-CTest $cmake
$versionLine = (& $cmake --version | Select-Object -First 1)
Write-Host "[build] $versionLine"

if (-not $Preset) {
    $useQt = $false
    if ($Mode -eq 'qt') {
        $useQt = $true
    } elseif ($Mode -eq 'auto') {
        $qtRoot = $env:QT_ROOT
        if (-not $qtRoot) { $qtRoot = 'C:\Qt\6.12.1\msvc2022_64' }
        $useQt = (Test-Path (Join-Path $qtRoot 'lib\cmake\Qt6\Qt6Config.cmake'))
        if (-not $useQt) {
            Write-Host "[build] Qt 6.12.1 no detectado (QT_ROOT ni C:\Qt\6.12.1\msvc2022_64); usando build core-only."
        }
    }
    $kind = if ($useQt) { 'qt' } else { 'core' }
    $cfg = $Config.ToLowerInvariant()
    $Preset = "windows-$kind-$cfg"
}

if ($Preset -notmatch '^windows-(qt|core)-(release|debug)$') {
    throw "Preset no soportado por el wrapper: '$Preset'. Usa windows-{qt|core}-{release|debug} de CMakePresets.json."
}
$kind = $Matches[1]
$cfgName = if ($Matches[2] -eq 'debug') { 'Debug' } else { 'Release' }
$buildPreset = "$kind-$($Matches[2])"
$binDir = Join-Path $root "build\$kind-$($Matches[2])"

if ($Clean -and (Test-Path $binDir)) {
    Write-Host "[build] Eliminando $binDir (-Clean)"
    Remove-Item -Recurse -Force $binDir
}

Write-Host "[build] configure: cmake --preset $Preset"
& $cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$buildArgs = @('--build', '--preset', $buildPreset)
if ($Full) { $buildArgs += '--clean-first' }
Write-Host "[build] build: cmake $($buildArgs -join ' ')"
& $cmake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Deploy) {
    if ($kind -ne 'qt') { throw "-Deploy solo aplica a presets Qt (windows-qt-*)." }
    $prefix = Join-Path $binDir 'clean'
    Write-Host "[build] deploy: cmake --install $binDir --config $cfgName --prefix $prefix"
    # windeployqt --compiler-runtime necesita VCINSTALLDIR para copiar el runtime VC++;
    # si no estamos en un entorno de VS, se localiza vcvars64.bat y se ejecuta el install dentro.
    $vcvars = $null
    if (-not $env:VCINSTALLDIR) {
        if ($env:VCVARS64 -and (Test-Path $env:VCVARS64)) { $vcvars = $env:VCVARS64 }
        if (-not $vcvars) {
            $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
            if (Test-Path $vswhere) {
                $vsPath = & $vswhere -latest -products * -property installationPath 2>$null
                if ($vsPath) {
                    $cand = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
                    if (Test-Path $cand) { $vcvars = $cand }
                }
            }
        }
    }
    if ($env:VCINSTALLDIR) {
        & $cmake --install $binDir --config $cfgName --prefix $prefix
        $installCode = $LASTEXITCODE
    } elseif ($vcvars) {
        & cmd /c "call `"$vcvars`" >nul 2>&1 && `"$cmake`" --install `"$binDir`" --config $cfgName --prefix `"$prefix`""
        $installCode = $LASTEXITCODE
    } else {
        Write-Warning "vcvars64.bat no encontrado; windeployqt podria no copiar el runtime VC++."
        & $cmake --install $binDir --config $cfgName --prefix $prefix
        $installCode = $LASTEXITCODE
    }
    if ($installCode -ne 0) { exit $installCode }
    Write-Host "[build] carpeta desplegada: $prefix"
}

if ($RunTests) {
    Write-Host "[build] tests: ctest --test-dir $binDir -C $cfgName --output-on-failure"
    & $ctest --test-dir $binDir -C $cfgName --output-on-failure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "[build] OK ($Preset, $cfgName)"
exit 0
