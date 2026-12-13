# PHASE_3_REPORT — Host profesional de plugins (VST3 + CLAP)

Commits (main, publicados): vendoring SDK (`f3a9597`, `3db6930`) →
`1335821` B1 fixture VST3 → `1304ef6` B2 host → `9f5cfa6` B3 integración →
este cierre. Suite: **281 checks, 0 fallos** (Release y Debug, ambas rutas
de build) + CI de GitHub en verde por commit.

## 1. Funcionalidades implementadas y verificadas

| Área | Qué hace de verdad | Evidencia |
|---|---|---|
| **Descubrimiento VST3** | Escaneo recursivo instanciando cada clase: nombre, latencia, buses, parámetros, editor, instrumento; errores por clase sin tumbar el scan | `plugin.scan`: 2 clases del fixture con lat=256/editor=1 |
| **Host VST3** | Carga por fábrica (IPluginFactory3), ciclo de vida completo (initialize→buses→setupProcessing→setProcessing→process→terminate→FreeLibrary), stubs de host (IHostApplication con IBStream, IComponentHandler, IPlugFrame, listas de eventos/parámetros propias) | Tests directos + integración |
| **Audio VST3** | Instrumentos (eventos de nota sample-accurate) y efectos en cadena en serie por pista/bus, estéreo, con contexto de transporte (tempo/signatura/posición) | Sine peak 0.8; impulso por efecto de latencia en la muestra 256 exacta |
| **Host CLAP** (previo, reforzado) | Como instrumento y ahora también como **efecto en cadena** (con entrada real y parámetro de ganancia verificado: 0.2→señal, 0→silencio) | Tests de integración |
| **Parámetros** | IDs estables: VST3 normalizados (0..1, validados contra el plugin), CLAP en su rango real convertido; persistidos en el proyecto (`pluginParams`/`params`) | set_param 0/0.2/0.8/1.0 cambian el audio en proporción |
| **Automatización** | Lanes `fxParam` (efecto o instrumento) evaluadas por bloque en el renderer; rampa 0→1 medida: peak 0.06 → 0.66 | Test de integración |
| **Estado** | `getState/setState` VST3 vía IBStream en memoria, empaquetado [comp][ctrl] en base64 dentro del proyecto; restauración verificada (gain 0.3 exacto tras recargar) | Tests directos + persistencia |
| **Editores nativos** | `IPlugView` alojado en ventana Win32: con padre (GUI/pruebas) o ventana propia top-level por comando; cierre al republicar el grafo | Test con ventana y bombeo de mensajes; `verify_editor.py` por `serve`: ventana «DAW Test Sine» abierta y cerrada por comandos |
| **PDC** | Latencia declarada por plugins (VST3 `getLatencySamples`, CLAP ext/latency) entra en el cálculo de rutas (con caché de escaneo); alineación L/R exacta (281=281) con efecto VST3 de 256 | Test de integración |
| **Estabilidad** | Errores de carga por clase con motivo; `setProcessing=kNotImplemented` tolerado; proceso que devuelve error no tumba el render (canal en silencio + `lastError`); RAII en todo el ciclo de vida | Scan con clase rota simulada por fixture ausente → entrada con error |

## 2. Plugins probados (honesto)

- **Propios (fixtures):** `daw-test-vst.vst3` (instrumento senoidal con
  editor + efecto con latencia 256) y `daw-test.clap` (seno con gain).
  Son la única evidencia de compatibilidad hasta la fecha.
- **De terceros: ninguno.** No hay plugins instalados en esta máquina y no
  se descargan binarios propietarios sin licencia del usuario.
- **Nexus 2**: sigue **no soportado y no probado** — es VST2 (SDK legacy sin
  vía de distribución libre); Nexus 3+ (VST3) queda como objetivo de la
  batería de compatibilidad cuando exista licencia/instalación. Nada se
  afirma sobre él.

## 3. Licencias

- **VST3 SDK 3.8: MIT** (Steinberg, oct-2025). Vendorizado un subconjunto
  (pluginterfaces + base + fuentes helper necesarias, ~2,8 MB) con su
  `LICENSE.txt` conservada en `third_party/vst3sdk/`. Sin fees ni firmas.
  El uso de la marca «VST» sigue sujeto a las guidelines de Steinberg.
- **CLAP**: MIT (vendorizado en Fase 1).
- El host **no enlaza JUCE** ni ningún framework adicional de pago/AGPL.

## 4. Arquitectura

```
plugin.scan ─► scanVst3Classes/scanClapPlugin (instancia efímera de verificación)
instrument.set_vst3 / set_clap ─► InstrumentRef{kind:"vst3:<path>", pluginClassId, params, state}
effects.add_plugin ─► EffectDef{kind:"vst3|clap", pluginPath, pluginClassId, pluginParams}
BlockRenderer ─► pluginTracks (instrumentos) + EffectChain wrappers (efectos)
              └► PDC: chainLatencySamples() con escaneo cacheado por ruta+clase+sr
WasapiEngine ─► openEditorFor() sobre el renderer vivo (hooks al dispatcher)
```

Formato de proyecto: **v4** (migra v1/v2/v3). Sin cambios de comportamiento
en lo anterior: 241 checks heredados siguen verdes dentro de los 281.

## 5. Limitaciones (declaradas)

- **Sin aislamiento por proceso**: un plugin que crashee en `process()`
  tumba el DAW. El escaneo también instancia en proceso. Es el riesgo nº1
  para la Fase 4 (sandbox por proceso con IPC de audio).
- Editores: se cierran al republicar el grafo (cualquier mutación del
  proyecto reconstruye el renderer); editor CLAP (`ext/gui`) no implementado
  (error honesto por API): el fixture CLAP no tiene GUI.
- Multi-bus: se usa el primer bus de audio de entrada/salida; canales >2
  de salida se ignoran (mezcla a estéreo). Buses de evento secundarios: no.
- Estado CLAP de plugin: se persisten los parámetros fijados por el usuario
  (se reaplican al cargar), no el stream opaco `ext/state` (pendiente).
- Latencia de instrumento VST3/CLAP: no entra aún en el cálculo PDC de la
  pista (solo la de efectos en cadena); la del instrumento se declara en
  `get_params` pero no compensa rutas (a corregir cuando haya instrumentos
  con latencia real frente a los que probarla).
- Presets de fábrica de terceros: no se enumeran (depende de cada plugin;
  el estado sí se guarda/restaura completo en VST3).
- Cola de parámetros de salida del plugin: se descarta (no se refleja en
  automatización inversa); los cambios de editor sí llegan al audio vía
  cola al siguiente bloque.

## 6. Estado por criterio de la fase

| Criterio | Estado |
|---|---|
| Descubrimiento VST3 con metadatos | ✅ verificado (scan real) |
| Host VST3 ciclo de vida + audio | ✅ verificado con fixture |
| Parámetros + automatización preparada | ✅ normalizados, persistidos y automatizados (fxParam) |
| Estado/presets con el proyecto | ✅ VST3 completo; CLAP por parámetros |
| Editores nativos | ✅ VST3 (ventana real por comando y en GUI); CLAP pendiente declarado |
| Integración buses/PDC/render | ✅ alineación medida |
| Estabilidad/errores | ✅ parcial: errores controlados; aislamiento pendiente |
| Extensible a otros formatos / VST2-Nexus evaluados | ✅ CLAP ya integrado; VST2/Nexus2 documentados sin asumir soporte |

Fase 3 cerrada. Se detiene aquí a la espera de autorización para la Fase 4.
