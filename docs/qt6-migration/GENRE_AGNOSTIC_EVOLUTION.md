# GENRE_AGNOSTIC_EVOLUTION — De un productor de reggaetón a herramientas musicales universales

- **Estado:** línea de desarrollo independiente de la migración gráfica. **No se implementa en la Fase 2** (solo se documenta el diseño y el plan de evolución). Cualquier cambio de núcleo futuro será aditivo, aprobado y con pruebas.
- **Principio rector (ver `PRODUCT_ARCHITECTURE_PRINCIPLES.md`):** DAWAI es *Genre-Agnostic*. El conocimiento creativo y estilístico debe proceder principalmente del modelo/agente elegido por el usuario; DAWAI aporta **herramientas musicales parametrizables** y deterministas, no una colección de productores por género.

---

## 1. Qué se conserva: el productor de reggaetón como prueba de concepto y banco de pruebas

`examples/reggaeton_producer.py` (cliente MCP externo, sin GUI) y su base de conocimiento opcional de patrones CC0 se conservan **sin convertirlos en el centro de la arquitectura**. Su valor es haber demostrado end-to-end:

- flujo real **por MCP** sobre el dispatcher: biblioteca del usuario → selección de samples por **rasgos medidos** (`sound.analyze_samples`) → patrones rítmicos por secciones → bajo coordinado → melodía por motivo → bucle **render/evaluar/corregir** (`render.master`, `music.evaluate`) → proyecto editable + informe;
- que un agente externo puede operar el DAW completo con las mismas herramientas que la UI/MCP/API, sin lógica musical duplicada en la GUI;
- que la evaluación y corrección automática son posibles con métricas objetivas y comandos reales.

Ese script queda como **banco de pruebas de regresión** (fixture de integración MCP/SDK y referencia de flujo agente→proyecto→render). No debe obligar a que exista un productor dedicado por cada género ni a empaquetar bases de conocimiento enormes.

### 1.1 Componentes reutilizables extraíbles del PoC

| Componente del PoC | Qué es hoy | Extracción universal propuesta |
|---|---|---|
| Selección de samples por rol y rasgos | `audio_features`/`role_of`/`score_candidate` en el script + `sound.analyze_samples` en el núcleo | Servicio de recursos (`RESOURCE_INTELLIGENCE_ARCHITECTURE.md`): consultas por rasgos/rol/similitud con ranking local y presupuesto de tokens |
| Patrones rítmicos por secciones | Plantillas dembow/knowledge base en el script | **Representación simbólica de patrones** (pasos, subdivisión, roles de instrumento, velocidades, probabilidad, curvas de densidad) aportada por el agente o por un pequeño preset opcional; herramientas de transformación (variación, swing, humanización, polirritmia, fill) |
| Coordinación bajo/acordes/melodía | Funciones `build_arrangement`, `kb_arrangement`, generadores MIDI del núcleo | Herramientas de composición/armonía/ritmo parametrizables e independientes de estilo (progresiones, conducción de voces, motivos, desarrollo, contrapunto básico, arreglos) |
| Bucle render-evaluar-corregir | Lógica en el script + `music.evaluate`/`analysis.*` | Tool genérico `producción dirigida por métricas`: evaluar → diagnosticar → proponer correcciones parametrizadas → dry-run → aplicar lote → re-evaluar |
| Mezcla/mastering del PoC | `render.master` y ajustes del script | Herramientas de mezcla/mastering basadas en medición (ganancia, eq, compresión, sends, loudness/true-peak, dinámica) con parámetros y presupuestos, no recetas de género |
| Informe/justificaciones | Log del script | Salida estructurada y compacta de todas las herramientas (métricas, cambios, razones) útil para humanos y agentes |

---

## 2. Qué NO se quiere

- Un productor independiente por cada género (reggaetón, trap, techno, cumbia, rock…).
- Grandes datasets obligatorios o entrenamiento de modelos como requisito para usar DAWAI.
- Bases de conocimiento gigantes sobre estilos musicales empaquetadas en el producto.
- Miles de patrones musicales hardcodeados como única vía de creación.
- Dependencias obligatorias de modelos de IA (LLM, audio, embeddings) para producir.
- Descargas masivas de recursos para instalar o utilizar el programa: el producto funciona con lo que el usuario tenga localmente.

La base de conocimiento opcional del PoC (patrones CC0) permanece como material de ejemplo/pruebas, **no** como dependencia de producción ni como plantilla a replicar por género.

---

## 3. Herramientas universales parametrizables (evolución objetivo)

DAWAI debe ofrecer primitivas musicales **agnósticas de estilo**, componibles por agentes o por la UI, cada una con esquema de parámetros validado, determinismo por semilla cuando aplique, `simulate`, resultados compactos y pruebas. Las herramientas de alto nivel se construyen sobre los comandos atómicos existentes (no duplican lógica) y pueden ejecutarse en lote.

| Dominio | Herramientas universales (ejemplos) | Parámetros típicos | Estado actual (base) |
|---|---|---|---|
| **Composición / forma** | Generar/editar estructura por secciones, curvas de energía, densificación/ralentización, transiciones, desarrollo de motivos | Secciones (compases/ticks), roles activos por sección, densidad, intensidad, semilla, restricciones | Piezas en `midi.generate_*`, `region.*`, `clip.*`; falta capa paramétrica de alto nivel |
| **Ritmo** | Patrón simbólico (pasos/subdivisión/velocidad/probabilidad), variación, sincopa, swing, humanización por función rítmica, fills, polirritmia, groove | Rejilla, densidad, acentos, probabilidad, desplazamiento, compases, mapa de roles | `midi.generate_drums`, `midi.quantize`, `midi.swing_notes`, `midi.humanize`, `midi.groove_humanize` |
| **Armonía** | Progresiones por grados/calidades, voicings/conducción, rearmonización, inversiones, detección de tonalidad/acordes, modulación básica | Tonalidad, escala, grados, duración por acorde, rango, voicing, semilla | `midi.generate_chords`, `midi.detect_key`, `midi.detect_chords` |
| **Melodía** | Motivos y desarrollo (repetición, secuencia, inversión, variación rítmica), contorno, densidad, rango, llamada-respuesta | Escala, rango, motivo semilla, densidad, duración, compases, semilla | `midi.generate_melody`, `midi.duplicate_notes`, `midi.transpose` |
| **Bajo** | Líneas por fundamentales/quintas/octavas/aproximaciones, coordinación con bombo/acordes, patrones simbólicos | Raíz, patrón, sincronía con kick, rango, densidad, semilla | `midi.generate_bass`, `midi.generate_drums` |
| **Diseño sonoro** | Parametrizar instrumentos nativos (osciladores, envolventes, filtros, LFO, sampler), selección de presets/plugins, capas y mapeos de samples | Instrumento, parámetros numéricos con rangos, preset, sample, capa, rango de notas | `instruments.list`, `instrument.set_*`, `instrument.set_params`, `instrument.get_params`, `plugin.presets` |
| **Arrangement / edición** | Colocación y transformación de clips, fades, split/duplicate, automatizaciones, marcadores/regiones, organización de pistas | Ticks, longitudes, curvas, targets, valores | `clip.*`, `audio.*`, `midi.*`, `automation.*`, `marker.*`, `region.*` |
| **Mezcla** | Niveles/pan, ruteo a buses/sends, cadenas de efectos con parámetros reales, sidechain, análisis de enmascaramiento, presets de canal | Ganancia dB, pan, envíos, efecto/parámetros, umbrales/ratio/attack/release, bandas | `mixer.*`, `effects.*`, `pdc.*`; faltan herramientas de alto nivel y medición de masking |
| **Mastering** | Normalización LUFS, true-peak/limiter, dither, dinámica, análisis de rango, cadenas de master | LUFS objetivo, techo dBTP, bit depth, límites | `render.master`, `render.offline/mp3/stems`, `analysis.wav`, `jobs.*` |
| **Análisis / evaluación** | Loudness, espectro, estéreo, transitorios, tonalidad/acordes, densidad musical, solape kick-bajo, clipping, comparación entre renders | Ruta/proyecto, ventanas, métricas, umbrales | `analysis.*`, `music.evaluate`, `sound.analyze_samples` |
| **Recursos** | Búsqueda y selección local por filtros/rasgos/similitud, carga por lote en playlist/sampler, metadatos | Filtros, top-K, presupuesto, formato, duración, BPM/key | `library.*`, `instruments.list`, `plugin.*` (ver documento de recursos) |

### 3.1 Contrato de herramientas musicales de alto nivel

- **Entrada tipada y validada** (rangos/enums/unidades) con valores por defecto sensatos y `seed` para reproducibilidad; el agente no necesita conocer miles de microparámetros.
- **Salida compacta y verificable:** ids creados/modificados, resumen de métricas (no el proyecto completo), advertencias; soporte `simulate` (dry-run) y ejecución como lote atómico con una entrada de undo.
- **Parametrización, no recetas:** una herramienta no debe esconder una estética fija de género; los valores de estilo los aporta quien la invoca (agente/modelo/humano) como parámetros o como **datos simbólicos pequeños** (patrones, progresiones, motivos).
- **Determinismo y medición:** mismas entradas + semilla → mismos resultados; evaluación objetiva disponible para cerrar el bucle generar → medir → corregir.
- **Sin acoplamiento al LLM:** las herramientas funcionan igual desde la UI, MCP, API, CLI o un agente local; el modelo solo elige parámetros/planes.
- **Reducción de tokens:** herramientas de alto nivel y operaciones por lotes evitan que un agente envíe cientos de comandos y notas individuales; devuelven resúmenes y handles.

### 3.2 De dónde viene el conocimiento creativo

1. El **agente/modelo** (o el usuario) aporta intención, estructura, patrones simbólicos, progresiones, motivos, presets y decisiones estéticas.
2. Las **herramientas deterministas** de DAWAI validan, aplican, miden y permiten corregir con precisión.
3. Opcionalmente, el usuario puede instalar/cargar **presets/plantillas pequeñas** (incluida la base de conocimiento del PoC) como datos externos; nunca son obligatorias ni se descargan automáticamente.
4. El **índice de recursos local** informa de qué samples/instrumentos/plugins tiene realmente el usuario para que las decisiones sean ejecutables (Resource-Aware).

---

## 4. Plan de evolución (línea independiente de la migración gráfica; no ejecutado)

| Etapa | Objetivo | Entregables / criterios |
|---|---|---|
| **R0 — Inventario y extracción (documental)** | Mapear qué partes del PoC son conocimiento de estilo y cuáles son lógica reutilizable; congelar el PoC como banco de pruebas | Este documento; lista de funciones/parámetros; pruebas de regresión del PoC conservadas; sin cambios de comportamiento |
| **R1 — Base de herramientas paramétricas** | Formalizar las primitivas existentes (`midi.*`, `mixer.*`, `effects.*`, `analysis.*`, `render.*`) con metadatos/parametrización y cubrir huecos con comandos aditivos probados (p. ej. patrones simbólicos, desarrollo de motivos, automatización por curvas paramétricas) | Comandos nuevos solo por aprobación; esquemas/validación/dry-run/lotes/tests; documentación de cada tool con ejemplos |
| **R2 — Patrones y estructuras como datos, no código** | Representación simbólica interoperable (JSON) para ritmo/motivo/progresión/sección; importación/exportación opcional; pequeñas plantillas solo como ejemplos | Un agente puede enviar un patrón simbólico arbitrario y aplicarlo; sin bases de conocimiento obligatorias; el PoC puede reexpresarse con estas herramientas como prueba |
| **R3 — Bucle medir → proponer → corregir** | Herramienta genérica de evaluación/corrección con presupuestos (p. ej. “mejorar densidad/energía sin clipping”, “equilibrar máscara kick-bajo”), usando métricas reales y dry-run | Propuestas aplicables como lote atómico, re-medición y comparación antes/después; sin depender de un género fijo |
| **R4 — Integración con recursos e IA opcional** | Conectar herramientas con `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` y con el flujo de propuestas de `AI_INTEGRATION_FUTURE.md` (tool calling sobre el dispatcher, aprobación, undo) | Agentes/modelos externos o locales pueden componer producción completa usando herramientas universales; el núcleo sigue funcionando sin IA |
| **R5 — Validación multi-estilo** | Probar las mismas herramientas con varios estilos (no un productor por estilo) usando bancos de prueba pequeños y controlados | Evidencia de que el estilo proviene de parámetros/datos del agente y no de código específico por género |

**No objetivos de esta línea:** empaquetar datasets masivos, entrenar modelos propios obligatorios, crear un productor por género, descargar bibliotecas automáticamente o mover lógica de estilo al núcleo.

**Estado actual:** R0 es este documento; R1–R5 quedan pendientes de priorización y aprobación. La Fase 2 de la migración Qt no modifica el núcleo ni implementa estas herramientas.
