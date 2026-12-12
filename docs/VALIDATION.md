# Informe de validación — todas las fases (ejecutado en esta máquina)

Entorno: Windows 11, MSVC 14.44 (VS Build Tools 2022 en ruta no estándar),
dispositivo de salida WASAPI «Speaker (Realtek(R) Audio)» @ 48 kHz.

## Comandos ejecutados (salidas reales)

```
.\scripts\build.ps1            -> BUILD OK (daw.exe, daw_tests.exe, daw-gui.exe, daw-test.clap)
.\build\daw_tests.exe          -> RESULTADO: 170 ok, 0 fallos   (exit 0)
python build\verify_subprocess.py -> FALLOS: ninguno            (MCP stdio, serve JSONL, CLI render, WASAPI play real)
python examples\agents.py      -> OK … peak=0.605 notas=40 pistas=2 (proyecto+mezcla+stems+informe reales)
daw-gui.exe                    -> ventana capturada (build/gui-shot3.png): listas, piano roll con 4 notas, estado del transporte
```

## Cobertura por prueba (tests/tests.cpp)

| Área | Qué se verifica de verdad |
|---|---|
| JSON | Parseo estricto, unicode/surrogados, roundtrip, rechazo de truncados |
| Validación | Rangos pitch/velocity/tempo/ganancia/pan, campos desconocidos, tipos |
| Permisos | Sin permiso edit → PERMISSION_DENIED; delete sin confirm/permiso; simulate no muta |
| MIDI | CRUD, notas que exceden clip → CONFLICT, cuantizar a rejilla, transponer con rollback, escalar velocity |
| Clips | split (con recorte de nota a caballo), move, duplicate (ids nuevos), delete |
| Historial | Undo/redo reales; batch = 1 entrada; batch fallido = rollback + failedIndex |
| Persistencia | Roundtrip con ids estables; nextId inválido y formatVersion futura rechazados; **migración v1→v2** verificada byte a byte; rutas fuera del árbol denegadas; `.bak` restaura la versión anterior |
| Render | Proyecto vacío = silencio exacto; notas = señal real (peak/RMS); mute = 0; frames exactos a 120 BPM; normalize = 0.999; WAV releído con mismo peak |
| Buses/automatización | Send a bus suma señal (peak con bus > sin bus); duplicados/a sí misma rechazados; puntos fuera de rango y duplicados rechazados |
| Audio clips | WAV generado → clip → duración por defecto en ticks → suena en render; inexistente → IO_ERROR |
| Stems/análisis | Un WAV por pista; dominante FFT ~110 Hz (pitch 45) y ~880 Hz (pitch 81); LUFS presente y etiquetado como estimación |
| Transporte | Sin motor → TRANSPORT_ERROR honesto (nunca éxito fingido); tempo/posición persisten y se consultan |
| MCP (en proceso + subprocess) | initialize, tools/list (60+ herramientas con inputSchema), tools/call con efecto visible en el dispatcher, isError en errores, rechazo antes de initialize |
| CLAP (end-to-end) | Scan instancia el fixture y lo marca loadable; descriptor+parámetro Gain expuestos; set_param 0/0.2/1.0 cambia el render en proporción real; paramId/rango inválidos rechazados; kind+params persisten tras guardar/recargar y el render se reproduce |
| Aceptación §21 | Agente por API: vacío→pista→clip→8 notas→render→guardar→recargar en dispatcher nuevo→mismo peak, WAV legible |
| Estrés | 24 pistas × 32 notas = 768 notas, render 8 s normalizado sin fallos |
| Biblioteca | Indexa WAVs, busca por nombre, sin índice → INVALID_OPERATION |

## WASAPI en dispositivo real (verificado por subprocess)

`daw serve` arrancó el motor contra el Realtek a 48 kHz:
`transport.play` → ok:true, `transport.get` → playing:true.
La verificación audible (micrófono) no es posible en esta sesión; sí que el
stream se inició, los buffers ciclaron sin error y el proceso terminó limpio.
Bug real encontrado y corregido en el proceso: `AvSetMmThreadCharacteristicsW`
con puntero null (crash) y `IAudioRenderClient` vía `GetService` (no `Activate`).

## No verificado / pendiente (declarado, no simulado)

- Carga de plugins CLAP/VST3 **de terceros** (ninguno instalado aquí).
- Host VST3 (solo escaneo/indexación con loadable=false).
- Exportación MP3, grabación, aislamiento de plugins por proceso, ASIO.
- LUFS BS.1770 completo (solo estimación etiquetada).
