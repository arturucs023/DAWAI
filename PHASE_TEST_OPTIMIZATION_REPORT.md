# PHASE_TEST_OPTIMIZATION_REPORT — Sistema incremental de pruebas y build

## 1. Auditoría inicial (línea base medida)

| Medición | Antes |
|---|---|
| `scripts/build.ps1` (limpio de artefactos útiles) | **566,5 s** — recompilaba las ~20 fuentes de la librería **por cada target** (daw.exe, tests, gui) y ~37 del SDK por fixture, sin reutilizar ni un objeto |
| Suite completa secuencial | **20,4 s**, 348 checks (tras arreglar la aceptación MCP heredada de Fase 4) |
| CMake | Ya era incremental (objetos por target), pero el flujo diario era `build.ps1` |
| Informe de tiempos | Inexistente |

## 2. Arquitectura implementada

```
daw_tests.exe --list ──► nombre \t nivel \t dependencias (registro en tests/tests.cpp)
        │
scripts/run_tests.py ──┬─ seleccion (--level / --only / --changed con git diff)
        │              ├─ mapa fichero→módulo→suites (conservador: desconocido = FULL)
        │              ├─ shards paralelos (recording siempre en solitario)
        │              ├─ caché por hash (binario + fixtures) solo si --use-cache y exit 0
        │              └─ informe JSON (build/test-report.json)
scripts/build.ps1 ──── objetos en build/obj (+build/obj-sdk), /MP, sin recompilar
                       lo que no cambió; invalidación por fecha de cualquier cabecera
```

**Mapa de dependencias suites↔módulos**: cada suite declara sus módulos
(`--list` lo expone: json, core, commands, audio, render, storage,
audio-effects, audio-pdc, audio-loudness, audio-mp3, audio-recording,
wasapi, analysis, plugins-vst3, plugins-clap, ai-mcp, extensions,
scripting). `run_tests.py --changed` cruza `git diff` con ese mapa.

**Niveles**: smoke (json, validation, transport — 29 checks, ~0,1 s) ⊂
integration (26 suites, 300 checks) ⊂ full (29 suites, 348 checks;
`recording`, `backup-stress` y `jobs` solo en full por coste/dispositivo).
Sin argumentos, `daw_tests.exe` sigue ejecutando FULL (compatibilidad).

## 3. Cambios realizados

- `tests/tests.cpp`: registro de suites con nivel/dependencias, selección
  `--level/--only`, `--list`, error duro ante nombres desconocidos (nunca
  selección vacía silenciosa), temp por PID (paralelismo sin colisiones).
- `scripts/build.ps1` reescrito: objetos únicos por fuente en
  `build/obj` (+ `build/obj-sdk` para fixtures), compilación `/MP` solo de
  lo obsoleto (fuente o **cualquier** cabecera más nueva ⇒ recompila, es
  conservador a propósito), `-Full` para forzar, ccache oportunista si
  está en PATH (no está en esta máquina ni en el runner por defecto: no se
  introduce dependencia nueva), registro de tiempos en `build/build-times.txt`.
- `scripts/run_tests.py` (nuevo): selección automática por cambios,
  sharding paralelo con equilibrado por coste, `recording` aislado,
  caché de resultados **solo** con `--use-cache` y clave = SHA256 de
  (binario + fixtures + selección) — un cambio de código invalida solo;
  los fallos nunca se cachean; informe JSON con tiempos/checks/omitidas.
- CI (`.github/workflows/ci.yml`): en PRs corre selectivo
  (`--changed <base> --use-cache` con `actions/cache` sobre
  `build/test-cache`); en push a `main`, FULL. El YAML se valida antes de publicar.

## 4. Comparación antes/después (medido en esta máquina)

| Operación | Antes | Después |
|---|---|---|
| Build desde cero (`build.ps1`) | **566,5 s** | **170,3 s** (cada fuente una vez + `/MP`) |
| Build sin cambios | (recompilaba todo) | **2,8 s** (0 objetos, solo enlaza) |
| Build con 1 `.cpp` tocado | (todo) | **3,7 s** (1 objeto) |
| Build con 1 cabecera tocada | (todo) | 183,5 s (recompila todo: invalidación conservadora) |
| Suite FULL secuencial | 20,4 s | 18,9 s en paralelo (el shard largo —loudness— manda) |
| Suite integration (300 checks) | ~17 s secuencial | **6,9 s** paralelo |
| Suite integration repetida con caché | ~17 s | **0,0 s** (CACHED, hash idéntico) |
| Smoke | — | <0,1 s + arranque de procesos |

## 5. Cobertura y garantías

- FULL sigue ejecutando las **348** comprobaciones existentes (ninguna
  borrada ni debilitada); smoke/integration son subconjuntos explícitos.
- Selección por impacto verificada: cambio en `tests/` ⇒ FULL;
  `--only` con nombre inventado ⇒ error (exit 2), nunca «0 suites OK».
- Paralelismo reproducible: temp por PID; `recording` nunca comparte shard
  (dispositivo de audio); los workers de escaneo son procesos separados.
- El informe JSON registra suites ejecutadas/omitidas, duración por shard,
  wall time, caché y el SHA del binario usado.

## 6. Limitaciones

- La granularidad de paralelismo es la suite: la más lenta (`loudness`,
  ~7 s por sus señales de 20 s y el sobremuestreo 4×) marca el suelo de
  la pasada FULL (~19 s). Trocear suites internas queda fuera de alcance.
- Invalidación por cabeceras: cualquier cambio en un `.hpp` recompila toda
  la librería (seguro, pero lento). Dependencias por objeto vía
  `/showIncludes` sería la mejora siguiente.
- Caché de tests: en CI solo puede acertar si el binario se reproduce
  byte a byte entre runs (MSVC no garantiza reproducibilidad total); la
  clave incluye el hash, así que un miss es seguro, solo más lento.
- ccache no está en este entorno ni en el runner por defecto: si se
  instala, `build.ps1` lo usa automáticamente (con `/Z7` sería necesario
  para MSVC según su documentación; no verificado aquí).
- CMake ya era incremental; no se tocó su estructura (solo se reutiliza
  tal cual en CI).

## 7. Comandos por nivel

```powershell
.\build\daw_tests.exe                      # FULL (348 checks, secuencial) — compatibilidad
.\build\daw_tests.exe --level smoke        # humo (~0,1 s)
.\build\daw_tests.exe --level integration  # 300 checks
.\build\daw_tests.exe --only pdc,loudness  # selectivo nominal
.\build\daw_tests.exe --list               # suites, niveles, dependencias
python scripts\run_tests.py                # FULL en paralelo + informe
python scripts\run_tests.py --level integration --use-cache
python scripts\run_tests.py --changed HEAD # impacto real (git diff)
.\scripts\build.ps1                        # incremental (objetos en build/obj)
.\scripts\build.ps1 -Full                  # forzar recompilacion total
```

Sin cambios de comportamiento del motor: solo infraestructura de build/tests.
