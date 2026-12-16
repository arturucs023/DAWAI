# Integración futura de IA (LLM) en DAWAI Studio — documentación de diseño

- **Estado:** documentación para una fase futura. **No implementado en la Fase 1 ni en la Fase 2** ni previsto en las Fases 2–8 salvo lo indicado (el panel AI Producer de la Fase 7 usa el tutor local basado en reglas y comandos reales del dispatcher, no un LLM).
- **Carácter opcional (Model-Agnostic):** la integración nativa de proveedores LLM no será una dependencia obligatoria; el núcleo, la GUI, MCP/API/SDK y la producción funcionan sin proveedor ni modelo LLM. Cualquier proveedor externo o local es un adaptador opcional que consume las mismas herramientas del dispatcher (ver `PRODUCT_ARCHITECTURE_PRINCIPLES.md`).
- **Motivo:** DAWAI es una infraestructura *AI-Native*: el objetivo a medio plazo no es una pestaña de chat añadida, sino un asistente que entiende el proyecto, propone cambios verificables y los ejecuta con el mismo contrato seguro que la UI/MCP/API.

## 1. Estado actual (para no confundir)

| Pieza | Qué es | Qué no es |
|---|---|---|
| `tutor.ask` / `tutor.apply` | Tutor contextual **basado en reglas** deterministas: explica/recomienda a partir del estado real (`mode`, `context`, `problems`) y aplica una propuesta llamando al dispatcher con los permisos del llamante (actor `tutor`). | No hay modelo de lenguaje, ni comprensión abierta, ni generación libre. |
| `music.evaluate`, `analysis.project_summary`, `midi.detect_key/chords`, `sound.analyze_samples` | Diagnóstico y análisis **medido** sobre el proyecto/audio. | No son inferencia generativa. |
| `midi.generate_chords/melody/bass/drums/arpeggiate`, `midi.groove_humanize` | Generación **procedural determinista** (semillas fijas) vía dispatcher. | No es un LLM componiendo. |
| Panel AI Producer (Fase 7) | UI sobre `tutor.*` + comandos reales + `activity.*` + `jobs.*`. | No es un chat con proveedor externo. |

Cualquier integración real con LLM debe presentarse en la UI como tal (proveedor/modelo visibles, coste/consumo, propuestas) y no reutilizar el nombre «tutor» para ocultar que hay un modelo externo.

## 2. Objetivos de la integración futura

1. **Proveedores de modelos externos mediante API:** interfaz `AiProvider` enchufable (p. ej. API compatibles con chat completions/tool calling y proveedores con SDK HTTP propio). Configuración por endpoint HTTPS, modelo, cabeceras, timeout y límites. Sin dependencias obligatorias: el proveedor se activa solo si el usuario lo configura.
2. **Compatibilidad con modelos locales:** proveedor para servidores locales compatibles con API HTTP en `127.0.0.1` (p. ej. llama.cpp server / Ollama-like) y, opcionalmente, backend embebido (p. ej. llama.cpp) evaluado por licencia, tamaño y rendimiento antes de adoptarlo. Detección de modelos instalados, configuración de contexto y advertencia si el modelo no soporta *tool calling*.
3. **Selección de proveedor y modelo:** catálogo de proveedores/modelos con capacidades declaradas (contexto, herramientas, visión, coste por token), selección por proyecto/espacio de trabajo, prueba de conexión y modo «solo lectura» por defecto.
4. **Tool calling sobre el Dispatcher existente:** las herramientas del LLM se generan **desde el registro del `Dispatcher`** (`specs()`, `specToInputSchema`, permisos, flags `mutating`/`destructive`). Ninguna herramienta accede al `Project` por otra vía; toda llamada del modelo es un comando `categoria.accion` con parámetros validados y `CallContext` propio. Las herramientas no expuestas por el dispatcher no existen para el modelo.
5. **Contexto musical y del proyecto:** construcción de contexto **estructurado y mínimo** mediante comandos de lectura (`project.get`/resúmenes, `track.list`, `clip.list`, `analysis.project_summary`, `music.evaluate`, `midi.get_clip`, `effects.list`, `automation.list`, selección y vista activa): resumen de pistas/clips/notas (no volcar miles de notas), tonalidad/BPM/compases, problemas detectados, elemento seleccionado, historial reciente. Presupuesto de tokens, truncado determinista y redacción de rutas sensibles.
6. **Propuestas antes de ejecutar:** el modelo **propone** (texto + lista de comandos del dispatcher, p. ej. un `system.batch`), nunca ejecuta directamente herramientas mutantes en la misma respuesta. La UI muestra la propuesta en lenguaje claro y el diff/efecto previsto.
7. **Dry-run y aprobación del usuario:** cada propuesta se valida en seco con `simulate:true` (el dispatcher ya soporta dry-run sobre copia) y se muestra el resultado/errores sin mutar el proyecto. Botones: Aplicar, Editar, Rechazar. Los comandos destructivos exigen confirmación explícita adicional; el permiso `delete` solo se concede tras aprobación.
8. **Undo de operaciones de agentes:** toda aplicación se ejecuta como uno o varios `system.batch` atómicos (una entrada de historial) y queda en la bitácora con actor `ai:<provider>/<model>`. La UI ofrece «Deshacer acción de IA» (`history.undo`) y muestra la profundidad de undo. Si el usuario deshace total o parcialmente, la conversación se actualiza con el estado real (`stateVersion`).
9. **Historial de acciones de IA:** registro persistente por proyecto/sesión: prompt/resumen enviado (sin secretos), proveedor/modelo, propuesta, dry-run, aprobación, comandos ejecutados, resultado, `stateVersion`, tokens y coste estimado. Reutiliza/amplía `activity.list` (actor, categoría) y se muestra en el panel de IA y en una vista de auditoría. Exportable.
10. **Control de permisos y costes:**
    - Perfiles de permisos del agente: **Asesor** (solo `read`), **Copiloto** (`read,edit`, `file` con rutas aprobadas; destructivos requieren confirmación), **Personalizado**. Nunca `delete`/`export` implícitos.
    - Presupuesto por sesión/proyecto: límite de tokens/coste, número máximo de llamadas, aviso y corte; registro de consumo real si el proveedor lo reporta.
    - Clasificación de riesgo por herramienta (a partir de `specs()`), límites de comandos por propuesta y prohibición de comandos no registrados.
    - Kill switch global y por proveedor; cancelación de llamadas en curso.
11. **Almacenamiento seguro de credenciales:** claves API **nunca** en `QSettings`, archivos de proyecto, logs, bitácora ni prompts. Se guardan en el almacén de credenciales del sistema operativo (Windows Credential Manager/DPAPI vía `CredWrite`/`CredRead` o QtKeychain si se aprueba su licencia), con referencia por proveedor; enmascarado en UI; borrado explícito. Para endpoints locales, token opcional y comprobación de que el host es loopback.
12. **Seguridad y robustez adicionales:** HTTPS con validación de certificados, timeouts y reintentos acotados; tratar salidas de herramientas y contenido del proyecto como **datos no confiables** frente a *prompt injection* (el modelo no puede saltarse la aprobación ni ampliar permisos); no ejecutar código arbitrario sugerido por el modelo (solo comandos del dispatcher); límite de tamaño de contexto y de respuesta; registro de errores del proveedor sin filtrar secretos; consentimiento informado sobre envío de datos a servicios externos (los modelos locales no salen de la máquina).

## 3. Arquitectura propuesta (cuando se apruebe la fase)

```
UI (panel IA + diálogo de propuesta/diff + ajustes de proveedores)
   │
AiOrchestrator (QObject, hilo GUI/control)
   ├── ContextBuilder  ── lectura vía Dispatcher (read-only, presupuesto de tokens)
   ├── AiProvider      ── HTTP(S) a proveedor externo o local (QNetworkAccessManager)
   ├── ToolRegistry    ── generado desde Dispatcher::specs() + perfil de permisos
   ├── ProposalEngine  ── system.batch + simulate:true + diff + aprobación
   ├── CostGuard       ── contadores tokens/coste, límites, kill switch
   └── CredentialStore ── Windows Credential Manager / DPAPI
   │
Dispatcher (único camino de mutación; actor "ai:<provider>/<model>"; bitácora/undo)
```

- El orquestador vive fuera del hilo de audio y fuera de QML; el panel QML solo muestra estado y propuestas.
- Las llamadas de red nunca bloquean el hilo GUI (Qt Network asíncrono o hilo propio) ni el hilo de control del dispatcher; las aprobaciones se ejecutan por el mismo puente serializado de la Fase 2.
- Los proveedores son plugins de configuración (no de código de terceros en proceso) con contrato común: `complete(messages, tools, options) -> text + toolCalls + usage`.
- Los prompts del sistema, plantillas de contexto y formato de propuestas se versionan y se testean con proveedores simulados (sin red) en la suite.

## 4. Fases sugeridas (posteriores a la migración)

1. **Investigación y proveedor simulado:** `AiProvider` + `ToolRegistry` + `ProposalEngine` con pruebas deterministas sin red; contexto y dry-run.
2. **Proveedor externo API + credenciales seguras + panel de propuestas/aprobación + undo/historial + control de costes** (perfil Asesor y Copiloto).
3. **Proveedor local** (servidor localhost y evaluación de backend embebido), detección de capacidades de tool calling y modo sin red.
4. **Endurecimiento:** auditoría de seguridad, pruebas de inyección de prompts, medición de costes, accesibilidad del panel y documentación de usuario.

**Nada de esto se implementa en la Fase 1**; este documento solo fija requisitos y límites para que la arquitectura Qt/dispatcher de la migración no los obstaculice.
