# ARCHITECTURE — auditoría del repo y arquitectura objetivo

## 1. Auditoría del estado actual (diciembre 2026)

**Inventario.** Sin repositorio git. ~7.100 líneas (src+tests). Artefactos
`.obj` sueltos en la raíz (13) — ruido de compilación sin `.gitignore`.
Carpeta `build/` con binarios y scripts de verificación ad-hoc.

| Pieza | Estado auditado | Evidencia |
|---|---|---|
| Núcleo C++20 sin framework (JSON propio, modelo, dispatcher) | Funciona | `src/json`, `src/core`; 170 checks en verde |
| Motor WASAPI compartido + MMCSS, render offline misma pila | Funciona en dispositivo real (Realtek 48 kHz) | `build/verify_subprocess.py`; bugs MMCSS-null y GetService corregidos |
| Formato proyecto v2 JSON + migración v1 | Funciona, atómico + `.bak` | tests persistencia/migración |
| Dispatcher: 78 herramientas, permisos, dry-run, batch atómico, undo snapshots | Funciona | tests + MCP subprocess |
| MCP stdio + API JSONL + CLI | Funciona | subprocess verificado |
| Host CLAP (carga, params por eventos, process) | Funciona **solo con fixture propio** | `tests/clap_test_plugin.cpp`, sin plugins de terceros en la máquina |
| VST3 | Solo escaneo de archivos (`loadable:false`) | `plugin.scan` |
| GUI Win32 base (transporte, listas, piano roll) | Funciona; mínima | captura `build/gui-shot3.png` |
| Agentes de ejemplo (Python) | Funcionan sobre la API | `examples/agents.py`, mezcla real peak 0.605 |
| Análisis | FFT/Hann, RMS, clipping; LUFS estimado etiquetado | tests stems/análisis |
| Grabación, MP3, PDC, Learning System, SDK de extensiones | **No existen** | — (diseñados en este paquete) |

**Deuda técnica detectada en auditoría:** sin git ni CI; snapshots completos
de historial (no incremental); el renderer se reconstruye tras cada mutación
(recarga CLAP); publicación de grafo con copia completa; undo por JSON;
sin aislamiento de plugins; GUI sin DPI scaling ni accesibilidad.

## 2. Arquitectura objetivo (15 módulos de la spec §5)

```
┌─────────────────────────────── AI Control Layer ───────────────────────────────┐
│  Dispatcher único (78+ herramientas) · MCP · API nativa · Scripting · SDK      │
└──────────────▲──────────────────────────────────▲───────────────────────────────┘
               │ mismo camino                      │ (sin atajos internos)
┌──────────────┴───────────────┐      ┌────────────┴──────────────────────────────┐
│ User Interface               │      │ Learning System                           │
│ (espacios de trabajo,        │      │ (tutoriales reactivos, progreso, Tutor IA)│
│  modos principiante/avanzado)│      └───────────────────────────────────────────┘
└──────────────▲───────────────┘
   ┌───────────┴─────────────────────────────────────────────────────────────┐
   │ Project Engine (única fuente de verdad) · Arrangement · MIDI · Mixer    │
   │ Automation · Recording · Analysis · Rendering · Storage & Recovery      │
   └───────────▲──────────────────────────────────────────────────▲───────────┘
               │ snapshot inmutable (sin tocar en caliente)       │
        Audio Engine (WASAPI/ASIO, hilo RT)        Plugin Host (VST3/CLAP,         │
                                                   por proceso: crash ≠ pérdida)  │
        Plugin & Extension SDK ── permisos + aislamiento para terceros ──────────┘
```

Reglas que ya cumple el prototipo y se mantienen: paridad GUI/API por el
dispatcher; el hilo de audio no toca disco/red/JSON/IA; validación total
antes de mutar; errores con código estable; `system.capabilities` honesto.

Cambios de diseño respecto al prototipo (a implementar por fases):

1. **Plugin Host en procesos separados** con IPC de audio: hoy el plugin
   vive en el proceso DAW; un crash lo tumba todo.
2. **PDC y grafo con latencias por nodo** (hoy: mezcla sin compensación).
3. **Historial incremental** y journal/autosave (hoy: snapshots + .bak).
4. **Recording Engine** (captura WASAPI/ASIO, tomas, comping).
5. **Learning System** como módulo del núcleo: los tutoriales son
   secuencias de comandos del dispatcher con postcondiciones comprobables
   (un tutorial «avanza» solo si el estado real cumple el paso).
6. **GUI nueva** sobre el dispatcher (la actual Win32 es andamiaje).
7. AudioEngine desacoplado del formato de proyecto: tasas/buffers de
   dispositivo independientes, conversión con resampler de calidad.

## 3. Hilos y tiempo real

| Hilo | Puede | No puede |
|---|---|---|
| Audio (RT) | Renderizar bloques desde snapshot inmutable; `process()` de plugins ya cargados | Alocar (-salvo crecimiento acotado-), disco, red, locks largos, JSON, IA |
| Control | Dispatcher, validación, historial, guardado, escaneo | Tocar el grafo en caliente (publica snapshot) |
| Plugin-host (por proceso) | Ejecutar el plugin AISLADO, IPC por memoria compartida | Acceder al modelo del proyecto |

## 4. Persistencia

Formato propio versionado (hoy `.daw.json` v2, migraciones probadas).
Objetivo: contenedor con manifiesto + recursos, versiones de proyecto
(y diff entre versiones), journal de recuperación. Migración v1→v2 ya
verificada es el patrón obligatorio para todo cambio de esquema.
