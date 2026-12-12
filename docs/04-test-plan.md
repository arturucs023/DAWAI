# 04 — Plan de pruebas y criterios de aceptación

Regla (§23): una fase no termina por compilar ni por tener UI. Debe incluir
funcionalidad real, pruebas ejecutadas, resultados verificables, limitaciones
conocidas e informe de validación (`docs/VALIDATION-*.md`).

## Niveles

1. **Unitarias** (`tests/unit_*.cpp`): JSON roundtrip y errores de parseo,
   validación de entidades, conversión ticks↔segundos exacta, WAV
   lector/escritor bit-exacto en PCM16.
2. **Integración** (`tests/integration_*.cpp`): dispatcher (permisos,
   dry-run, batch atómico, undo/redo), persistencia guardar/cargar con ids
   estables, render offline (peak/RMS no cero, silencio real en proyecto
   vacío, normalización), MCP `initialize→tools/list→tools/call` en proceso
   y por subprocess stdio.
3. **Aceptación** (`tests/acceptance_*.cpp`): la prueba principal de §21 —
   agente externo crea producción básica desde proyecto vacío por API:
   pista → instrumento interno → MIDI → render → análisis → guardado →
   recarga → verificación del WAV y del estado. Sin GUI ni coordenadas.
4. **Dispositivo real** (manual/CI con hardware): WASAPI enumera, reproduce
   y para sin cuelgues; se registra en VALIDATION con el dispositivo usado.
   En CI sin audio, la prueba se salta con motivo explícito (nunca verde falso).

## Pruebas críticas de la especificación (§21) — cobertura Fase 1

| Prueba | Dónde |
|---|---|
| Crear/guardar/cerrar/recuperar proyecto | integración persistencia |
| Crear pistas, editar MIDI | integración + aceptación |
| Reproducir audio | WASAPI (hardware) + render offline equivalente |
| Cargar plugin / cambiar parámetros | Fase 3 (no en Fase 1) |
| Automatizaciones, routing | Fase 4 |
| Exportar audio | render offline (WAV) |
| Deshacer operaciones | integración historial |
| Recuperar tras fallo | escritura atómica + test de fallo inyectado (Fase 9 journal) |

## Ejecución

```powershell
.\scripts\build.ps1        # compila build\daw.exe y build\daw_tests.exe
.\build\daw_tests.exe      # código de salida != 0 si algo falla
```
