# Evidencia Fase 2B.4 — Modular Graph Engine

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Estado:** Fase 2B.4 ejecutada, pendiente de aprobación explícita. No se inicia 2B.5+ ni Fase 3.
- **Informe principal:** `../PHASE_2B4_REPORT.md`
- **Guía didáctica:** `../LEARNING_GUIDE_PHASE_2B4.md`

## Reproducción

Desde la raíz del repositorio (Windows x64, VS 2022):

```powershell
cmake --build --preset core-release --target tst_graph dawgraph-demo --parallel 8
.\build\core-release\Release\tst_graph.exe
python scripts\phase2b4_demo.py
python scripts\phase2b4_validate.py --stage all --demo
```

- `tst_graph.exe` imprime `RESULTADO: 309 ok, 0 fallos` (Release y Debug).
- `phase2b4_demo.py` ejecuta `dawgraph-demo.exe --out docs/qt6-migration/phase2b4`, verifica 17 checks obligatorios/artefactos y copia los scripts reproducibles en `scripts/`.
- `phase2b4_validate.py` compila core-only/Qt Release y Debug, ejecuta CTest completos y `daw_tests` FULL, y guarda logs en `logs/`.
- Las métricas exactas de la corrida registrada están en `PHASE_2B4_REPORT.md`, `demo_report.json`, `analysis/report.json`, `benchmarks/perf_graph.json` y `benchmarks/rt_instrumentation.json`.

## Contenido

| Ruta | Contenido |
|---|---|
| `graphs/demo_main.graph.json` | Grafo principal obligatorio (fuente→splitter; A gain modulado→mixer; B delay→gain→mixer; mixer→analyzer→output; event source/sink). |
| `graphs/pdc_impulse.graph.json` | Grafo de compensación de latencia (rama 0 vs lookahead 16). |
| `graphs/feedback.graph.json` | Feedback de audio por bloque (0.25 → 0.375 → 0.4375 → 0.46875). |
| `graphs/subgraph_demo.graph.json` | Subgrafo reutilizable con puerto/parámetro expuesto. |
| `graphs/invalid_cycle.graph.json` | Grafo inválido rechazado con `GRAPH_CYCLE_NOT_ALLOWED`. |
| `presets/demo_bright_preset.json` | Preset versionado (`schemaVersion: 1`). |
| `wav/demo_main.wav` | Salida Float32 estéreo 48 kHz de la demo (0,5 s). |
| `wav/pdc_impulse.wav` | Impulso alineado por PDC (valor 1,5 en muestra 16). |
| `analysis/report.json` | Métricas reales del analyzer y del WAV; **no es el Musical Intelligence Engine completo**. |
| `benchmarks/perf_graph.json` | Benchmarks 16/64/256/1024 nodos, matriz sample rate/block size y publicación. |
| `benchmarks/rt_instrumentation.json` | Telemetría RT, detector de allocations, overflow de eventos y cola de parámetros. |
| `contracts/graph_document.schema.json` | JSON Schema 2020-12 del `GraphDocument` v1. |
| `contracts/graph_tool_contracts.json` | Contratos de herramientas: lectura real expuesta; mutantes preparadas no expuestas. |
| `contracts/node_descriptors.json` | Catálogo paginado real de los 23 descriptores nativos. |
| `diagrams/*.mmd` | Diagramas Mermaid de arquitectura, buffer planner, PDC, publicación y feedback. |
| `scripts/` | Copias reproducibles de `phase2b4_demo.py` y `phase2b4_validate.py`. |
| `logs/` | Logs de compilación Release/Debug, CTest, suite núcleo, demo, `tst_graph` y suites legacy. |
| `expected_results.json` | Valores esperados calculados independientemente (PDC, delay creativo, feedback, automatización, eventos, demo principal, publicación, límites RT). |
| `demo_report.json`, `demo.log` | Informe de checks y log de la demo. |

## Limitaciones honestas

- Validación con callback simulado, **no WASAPI real**; no se integra aún en `dawai-core`/`Project` v8/`BlockRenderer`/MCP/API.
- `dawdsp` es mínimo; los 18 efectos/instrumentos legacy no se migraron.
- Feedback solo audio y por bloque; sin crossfade ni transferencia automática de estado entre planes.
- `analysis.passthrough` solo mide Peak/RMS; no es un analizador completo ni Musical Intelligence.
- GitHub Actions no se ejecutó en este entorno; CI actualizada para incluir `tst_graph`.
