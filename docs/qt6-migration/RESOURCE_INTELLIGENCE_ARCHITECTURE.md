# RESOURCE_INTELLIGENCE_ARCHITECTURE — Descubrimiento e indexación local de recursos

- **Estado:** diseño futuro (no implementado en Fase 2 ni 2B.1–2B.4). Complementa `PRODUCT_ARCHITECTURE_PRINCIPLES.md` (Resource-Aware / Local-First / Model-Agnostic) y `GENRE_AGNOSTIC_EVOLUTION.md`. La auditoría/plan 2B.0 (`PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`) confirma el punto de partida real y programa la ampliación acústica (Sound Intelligence), presets on-demand y compatibilidad sonora como documentos futuros en 2B.10/Fase 9, sin implementarlos ahora. La Fase 2B.4 añade contratos base reutilizables (`GraphDocument::resources` con autorización explícita, presets de grafo versionados, descriptores de nodos para agentes y `GraphApi` de lectura) pero **no** indexa recursos ni implementa Resource/Sound/Vocal Intelligence; ver actualización al final.
- **Objetivo:** que una IA (o la UI) pueda descubrir, entender y seleccionar recursos locales —samples y loops, instrumentos nativos, plugins VST3/CLAP, presets, efectos, recursos MIDI, características acústicas y capacidades reales del motor— mediante **filtros, rasgos medidos, similitud y búsquedas selectivas**, sin enviar bibliotecas completas al contexto del LLM y con operaciones por lotes/herramientas de alto nivel que reduzcan el consumo de tokens.

---

## 1. Punto de partida real (comandos existentes)

El núcleo ya ofrece piezas aprovechables (todas por el dispatcher, sin cambios en Fase 2):

| Área | Comandos/recursos actuales | Limitaciones para inteligencia de recursos |
|---|---|---|
| Bibliotecas de samples/loops | `library.add/scan/remove/list/search`, `library.get_metadata`, `set_tags`, `set_favorite`, `set_metadata`, colecciones, `library.preview/stop_preview`, `library.load_sample` | Catálogo pensado para muestras; sin búsqueda por similitud acústica/embeddings; metadatos BPM/key estimados; formatos FLAC/MP3/OGG con `readable=false`; sin índice unificado con instrumentos/plugins/presets/efectos |
| Características acústicas | `sound.analyze_samples` (ataque, decaimiento, bandas, crest, transitorios, ZCR, rol sugerido por función), `analysis.*` | Se calculan bajo petición; no se persiste un vector de rasgos consultable ni similitud ni rankings locales; sin caché incremental por hash |
| Instrumentos nativos | `instruments.list` (catálogo con params/presets/categoría), `instrument.set_native`, `get_params` | Catálogo fijo del motor; sin descripción semántica ampliable ni búsqueda por “adecuación a intención” |
| Plugins VST3/CLAP | `plugin.scan` (workers aislados), `plugin.list`, `plugin.presets`, `plugin.*_state`, `effects.add_plugin`, `instrument.set_clap/vst3` | `plugin.list` refleja el último escaneo de la sesión; sin índice persistente entre sesiones, sin latencia/capacidades/historial de fallos ni parámetros/presets indexados de forma consultable |
| Efectos | `effects.list/add/add_plugin/update/response`, catálogo nativo de efectos | Sin catálogo de “qué efecto/parámetro sirve para qué objetivo medible” más allá de las specs |
| Recursos MIDI | Modelo `MidiClip`/`MidiNote` del proyecto, generadores | No hay biblioteca/indexación de archivos MIDI externos ni rasgos musicales indexados (densidad, rango, swing, roles) |
| Capacidades del motor | `system.capabilities`, `system.info`, `pdc.get`, `recording.list_devices`, `analysis.*` | Manifiesto disperso; un agente debe consultar varios comandos para saber qué puede hacer de verdad |

La Fase 2 no modifica nada de esto; el diseño siguiente es una evolución aditiva del núcleo/servicio (con las mismas reglas de permisos, dry-run, jobs y headless).

---

## 2. Arquitectura futura: Resource Hub local

```mermaid
flowchart LR
    subgraph Fuentes["Fuentes locales (solo lectura)"]
        S1["Carpetas de samples/loops"]
        S2["Instrumentos nativos y efectos del motor"]
        S3["Plugins VST3/CLAP (scan aislado)"]
        S4["Presets / estados de plugin"]
        S5["Archivos MIDI externos (opcional)"]
        S6["Capacidades reales del motor"]
    end

    subgraph Indexador["Resource Hub (proceso de fondo, nunca hilo GUI/RT)"]
        SCAN["Conectores + escaneo incremental por hash/mtime<br/>(jobs con progreso/cancelacion)"]
        FEAT["Extractores de rasgos<br/>acusticos (medidos), musicales MIDI, metadatos de plugin"]
        NORM["Normalizador -> ResourceDescriptor"]
        STORE["Indice local persistente<br/>filtros + FTS + vectores de rasgos (opcional)")
        QUERY["API de consulta local<br/>search / similar / describe / pick / stats"]
        SCAN --> NORM --> FEAT --> STORE --> QUERY
    end

    subgraph Consumo["Consumidores (mismos comandos del dispatcher)"]
        UI["GUI / catalogo visual"]
        AG["Agente/LLM (top-K compacto, handles)"]
        TOOLS["Herramientas musicales de alto nivel"]
    end

    S1 --> SCAN
    S2 --> NORM
    S3 --> SCAN
    S4 --> SCAN
    S5 --> SCAN
    S6 --> NORM
    QUERY --> UI
    QUERY --> AG
    QUERY --> TOOLS
```

### 2.1 Conectores y escaneo incremental

- **Samples/loops:** reutiliza `library.*` y su DB (actualmente `library-db.json` en `AppData`/`DAWAI_LIBRARY_DB`); el escaneo incremental por hash/tamaño/mtime ya existe y se amplía con rasgos persistidos y vectores.
- **Plugins VST3/CLAP:** el escaneo sigue en **procesos worker aislados** (un crash de plugin no tumba el anfitrión); sus resultados se persisten en un índice duradero con formato/ruta/clase/nombre/capacidades (puertos, parámetros, presets, latencia aproximada, `loadable`, último error) y se refrescan por `jobs` incrementales. Nunca se instancia código de terceros en el hilo RT ni en el GUI.
- **Instrumentos/efectos/capacidades nativas:** se derivan del catálogo real del motor (`instruments.list`, specs de efectos, `system.capabilities`) sin duplicar definiciones; si el motor añade un instrumento, aparece al reindexar.
- **Presets:** nativos (`instruments.list`), de plugins (`plugin.presets`) y estados guardados (`plugin.get_state`/proyectos); se indexan por nombre, plugin, parámetros clave y etiquetas.
- **MIDI externo (opcional):** si el usuario registra carpetas MIDI, se indexan metadatos y rasgos musicales (compases, rango de pitch, densidad, swing, tonalidad probable) sin modificar archivos.
- **Privacidad/permisos:** todo es local y de solo lectura sobre las fuentes; solo se indexan rutas concedidas explícitamente (`allowDir`/bibliotecas registradas); nada se sube a red; el índice vive en `AppData` y es reconstruible.

### 2.2 `ResourceDescriptor` (esquema unificado, compacto)

Cada recurso se describe con un registro normalizado y pequeño, consultable y serializable:

- **Identidad/ubicación:** `resourceId` estable (tipo + hash/ruta/clase), `type` (`sample|loop|instrument|plugin|preset|effect|midi|capability`), nombre, ruta/ref de carga, formato, disponibilidad (`available`, `readable`, `loadable`), permisos requeridos, coste de carga (ms/memoria estimada si se conoce).
- **Metadatos técnicos:** duración, sample rate, canales, bit depth, tamaño, fabricante/versión/categoría del plugin, puertos/canales, si es instrumento/efecto.
- **Rasgos acústicos medidos** (samples/loops, con método y versión): pico, RMS/LUFS, crest, ataque/decay/sostenido aproximado, centroide/espectro por bandas, rolloff, flatness, ZCR, transitorios/onsets, correlación estéreo, periodicidad, rol sugerido por función (con confianza), BPM/tempo estimado y confianza, tonalidad estimada y confianza; correcciones manuales marcadas como no estimadas.
- **Rasgos musicales** (MIDI): compases, ticks/negra, rango de pitch, densidad de notas, distribución por roles GM, swing, tonalidad/acordes probables, rango dinámico de velocities.
- **Etiquetas del usuario:** tags, colecciones, favorito, notas, BPM/key corregidos.
- **Vector de similitud:** vector numérico normalizado por recurso para búsqueda `similar` (distancias coseno/euclídea); el extractor es **plug-in local opcional** (rasgos acústicos clásicos por defecto; embeddings locales opcionales si el usuario los instala; nunca un servicio externo obligatorio).
- **Procedencia/confianza:** `measured`, `estimated(confidence)`, `manual`; versión de extractor para invalidar/recalcular incrementalmente.

### 2.3 Almacenamiento e indexación

- Índice local persistente (implementación a decidir en fase de núcleo: archivo JSON/binario versionado junto a la DB de biblioteca o almacén embebido con índice invertido + vectores; **sin dependencias externas obligatorias**).
- **Incremental:** solo se reprocesan archivos nuevos/modificados (hash/mtime); borrado marca `available=false` sin tocar originales; reindexado completo como `jobs.*` cancelable con progreso.
- **Rendimiento:** extracción y escaneo en procesos/hilos de fondo con presupuesto de CPU/IO; nunca en el hilo GUI de QML ni en el hilo RT de audio; resultados por lotes.
- **Determinismo/versionado:** `extractorVersion`, `indexVersion`; migraciones no destructivas.

---

## 3. API de consulta local (herramientas del dispatcher)

Principio: **la consulta y el ranking ocurren en local; al LLM solo viajan handles y resúmenes compactos (top-K), nunca la biblioteca completa.**

| Herramienta propuesta | Entrada | Salida compacta | Uso por IA / UI |
|---|---|---|---|
| `resource.stats` | filtros opcionales | conteos por tipo/estado, cobertura, versión de índice, trabajos activos | Saber qué hay antes de buscar sin listar todo |
| `resource.search` | `type`, filtros (query, tags, colección, favorito, formato, duración, BPM/key, categoría, plugin, `available/readable/loadable`, rasgos con rangos), `sortBy`, `limit`/`cursor` | Lista paginada de descriptores compactos (id, nombre, rasgos clave, confianza, flags) | Filtros selectivos; paginación por cursor para no volcar catálogos |
| `resource.similar` | `resourceId` o vector/objetivo de rasgos, `type`, `topK`, pesos opcionales | Top-K con id, distancia, rasgos diferenciales | “Encuentra un kick con más ataque y menos cola que este”, loops parecidos, plugins/presets análogos |
| `resource.describe` | `resourceIds[]` (lote acotado) | Fichas detalladas compactas (params clave, presets, capacidades, coste de carga) | Inspeccionar solo los candidatos finalistas |
| `resource.pick` | intención + restricciones + presupuesto (`count`, `diversity`, rasgos objetivo, roles, `energy`, `seed`) | Conjunto seleccionado localmente con justificación breve por métricas | Selección Resource-Aware sin que el agente recorra cientos de candidatos |
| `resource.reindex` | `type`, `path?`, `force?` | `jobId`, progreso, resumen de cambios | Actualización incremental en background |
| `resource.capabilities` | — | Manifiesto compacto de qué puede hacer el motor/índice ahora (formatos legibles, plugins cargables, efectos, límites) | Base para planes de agentes sin sondeos repetidos |

Reglas de diseño:

- **Permisos y seguridad:** lectura respeta rutas concedidas; operaciones de carga/inserción (`library.load_sample`, `instrument.set_*`, `effects.add_*`, `plugin.*`) siguen siendo los comandos actuales con sus permisos; el índice nunca modifica archivos del usuario ni ejecuta plugins en el proceso de consulta.
- **Lotes y presupuesto:** todas las consultas aceptan límites y devuelven resúmenes; `resource.pick` y las herramientas musicales de alto nivel realizan la selección/ranking localmente y devuelven solo el resultado y métricas agregadas (reducción de tokens).
- **Determinismo:** orden estable y `seed` donde aplique; resultados verificables con métricas reales.
- **Sin red:** el índice y las consultas funcionan offline; embeddings/modelos externos son opcionales y locales.

---

## 4. Consumo eficiente de tokens por agentes

1. **Herramientas de alto nivel primero:** un agente llama a `music.compose`/`music.arrange`/`mix.suggest`/`resource.pick` con parámetros y restricciones; la herramienta consulta el índice y los recursos internamente y devuelve un resumen (ids, decisiones, métricas) en lugar de listas largas.
2. **Top-K compacto:** las consultas devuelven por defecto pocos resultados con campos abreviados; el detalle se pide solo con `resource.describe` para finalistas.
3. **Handles estables:** los agentes referencian recursos por `resourceId` en lugar de repetir rutas/descripciones largas; las operaciones por lote aceptan arrays de ids.
4. **Filtrado y ranking locales:** rasgos numéricos, filtros y similitud se evalúan en el índice; el LLM no necesita “leer” la biblioteca ni calcular distancias mentales.
5. **Resúmenes agregados:** `resource.stats`, histogramas y métricas sustituyen volcados de catálogo; presupuestos explícitos (`limit`, `topK`, `maxTokens` estimado) en herramientas.
6. **Caché de contexto:** el agente puede recordar ids ya descritos; el índice es estable y versionado para evitar re-descripciones.

---

## 5. Fases de evolución (independientes de la migración gráfica; no ejecutadas)

| Fase | Alcance | Criterios de salida |
|---|---|---|
| **RI-0 (diseño)** | Este documento; esquema `ResourceDescriptor`, catálogo de rasgos y reglas de permisos | Revisión y aprobación; sin cambios de código |
| **RI-1 (índice persistente de lo existente)** | Persistir índice de bibliotecas actuales + catálogo nativo + resultados de `plugin.scan` + capacidades; `resource.stats/search/describe/capabilities` sobre datos ya existentes (sin embeddings) | Búsquedas filtradas locales, paginación, permisos; tests; GUI/agentes consultan igual |
| **RI-2 (rasgos acústicos y musicales persistentes)** | Extracción incremental en background de rasgos de samples/loops (reutilizando `sound.analyze_samples`) y MIDI; confianza/procedencia; trabajos cancelables; índice de presets/plugins | Reindexado incremental probado; latencias acotadas fuera de hilos GUI/RT; ningún archivo de usuario modificado |
| **RI-3 (similitud y selección)** | Vectores de rasgos locales, `resource.similar`, `resource.pick` con diversidad/presupuesto; extractor de embeddings local opcional como plug-in | Ranking determinista y medible; reducción de tokens demostrada en un flujo de agente; funciona sin modelos externos |
| **RI-4 (integración con herramientas universales e IA)** | Las herramientas musicales y el flujo de propuestas de `AI_INTEGRATION_FUTURE.md` usan `resource.*` internamente; catálogo visual en la UI | Agentes externos/locales producen usando recursos reales del usuario con permisos, dry-run y undo; suite completa verde |

---

## 6. Riesgos y límites

- **Coste de indexación:** audios largos/colecciones grandes pueden tardar; mitigación: incremental por hash, presupuesto, `jobs.*` con progreso/cancelación, caché persistente y prioridad baja.
- **Calidad de rasgos estimados:** BPM/tonalidad/rol son estimaciones; deben marcarse con confianza y permitir corrección manual (ya existe `library.set_metadata`); nunca presentar estimaciones como verdad.
- **Plugins inestables:** el escaneo/consulta de metadatos no debe cargar plugins en el proceso principal; el histórico de fallos y `loadable` deben ser honestos.
- **Privacidad:** todo el índice es local; los embeddings opcionales no salen de la máquina; las rutas no se envían a proveedores externos salvo resúmenes explícitos aprobados por el usuario.
- **Dependencias:** el índice debe funcionar sin librerías externas obligatorias; si se adopta un almacén/vector store, revisar licencia y empaquetado (coherente con Local-First y con el mínimo de dependencias del proyecto). SQLite (dominio público) se evaluará como almacén interno opcional/reconstruible y JSON como formato de intercambio; no se introduce como dependencia obligatoria en 2B.
- **Sin modelo obligatorio:** la inteligencia de recursos mejora la selección local, pero ni DAWAI ni la producción dependen de un LLM o de embeddings para funcionar.

---

## 7. Ampliación Fase 2B / Fase 9 — Sound Intelligence, presets on-demand y compatibilidad sonora (diseño futuro)

> Esta sección amplía el diseño anterior según el encargo de Fase 2B. **No se implementa en 2B.0–2B.9**; se documentará en detalle en `SOUND_INTELLIGENCE_ARCHITECTURE.md`, `ON_DEMAND_PRESET_INTELLIGENCE.md` y `SOUND_COMPATIBILITY_ARCHITECTURE.md` (2B.10/Fase 9). La auditoría 2B.0 verificó que ya existen mediciones reales reutilizables (`sound.analyze_samples`, `Loudness` BS.1770, `Analysis` estéreo/transitorios/FFT, `TimeStretch`) pero **no** un índice persistente de descriptores acústicos.

### 7.1 Sound Intelligence Engine

- **Descriptores JSON versionados** (además de los campos de §2.2): identificador, nombre, origen, plugin, formato, categoría, función musical, características tímbricas, espectro, energía por bandas, brillo, harmonicidad, roughness, transitorios, envolvente, dinámica, estéreo, afinación, estabilidad tonal, rango MIDI, sensibilidad a velocity, polifonía, comportamiento temporal, compatibilidad musical, método de análisis, nivel de confianza y versión del extractor.
- **Procedencia explícita:** distinguir `measured` (calculado de la señal, p. ej. RMS, bandas, true peak, correlación estéreo), `estimated` con confianza (p. ej. BPM, tonalidad, rol, centroide/brillo) e `inferred` (etiquetas inferidas por reglas/agente). Nunca inventar valores acústicos; los campos desconocidos se marcan como no disponibles.
- **Almacenamiento:** evaluar SQLite (dominio público, local, sin servidor) como índice interno con filtros/FTS/vectores; **JSON versionado como formato de intercambio/exportación detallada**; el índice debe ser reconstruible y opcional. Alternativa sin dependencias: índice JSON/binario propio con caché incremental; decisión en Fase 9.
- **Flujo:** extracción en background/jobs con progreso/cancelación y caché incremental por hash/mtime/versión de extractor (reutilizando `sound.analyze_samples` y nuevos extractores para harmonicidad/roughness/estabilidad/velocity/etc.); nunca en hilo GUI ni RT; consultas selectivas top-K, paginación, `limit`/presupuesto y resultados compactos; nunca enviar bibliotecas completas a un LLM; sin bases de conocimiento obligatorias por género.
- **Integración:** `resource.*` del dispatcher/MCP; UI de navegador/Resource Hub; agentes externos; Sound Grid/instrumentos nativos/plugins/presets indexados por sus características reales.

### 7.2 On-Demand Preset Intelligence (caso de referencia Nexus 2 / FXP / FXB)

- **Evaluación, no implementación completa:** compatibilidad VST2, restricciones legales y de licencia, arquitecturas 32/64 bits y posibles bridges, enumeración de presets, carga de estados, formatos propietarios, plugins con navegadores internos, sistemas de autorización, render offline, aislamiento de procesos y recuperación de fallos.
- **Reglas legales/seguridad:** no descargar SDK propietarios de fuentes no autorizadas ni eludir sistemas de protección o licencias. La IA no necesita interpretar formatos propietarios: un adaptador compatible puede cargar el preset y analizar el audio generado.
- **Análisis progresivo bajo demanda:** (1) filtrado inicial por metadatos; (2) selección de candidatos; (3) render de notas de prueba; (4) extracción acústica rápida; (5) análisis detallado de candidatos prometedores; (6) evaluación dentro del contexto musical; (7) selección final. No analizar obligatoriamente miles de presets antes de empezar.
- **Tres políticas de caché:** temporal por proyecto (prioritaria para el usuario; eliminable con el proyecto, sin base de datos global obligatoria), persistente global opcional, híbrida opcional. Conservar permanentemente estados/referencias de plugins realmente usados en el proyecto cuando haga falta para reproducirlo. **Eliminar un proyecto nunca debe eliminar presets originales, librerías externas, instalaciones de plugins ni samples compartidos.**

### 7.3 Sound Compatibility

- Evaluar herramientas para: compatibilidad tonal, solapamiento espectral, enmascaramiento, transitorios, envolventes, densidad del arreglo, espacio estéreo, dinámica, función musical y contraste tímbrico.
- No asumir que todo solapamiento de frecuencias es negativo; permitir que agentes comparen alternativas con renders reales y métricas acústicas; separar evaluación técnica de valoración artística; no presentar una puntuación heurística como garantía de calidad musical.
- Reutilizar el índice de Sound Intelligence y las métricas reales de análisis; los resultados deben llevar método/versión/confianza y ser explicables.

---

## 8. Actualización Fase 2B.4 — recursos, presets de grafo y puentes futuros (no implementado)

La Fase 2B.4 no implementa Resource Intelligence ni Sound/Vocal Intelligence, pero deja bases reutilizables para las fases futuras:

- **Grafos y presets como recursos estructurados:** `GraphDocument` (`schemaVersion: 1`), `SubgraphDefinition` y `GraphPreset` tienen identidad/versión/metadatos y referencias declarativas `resources` con autorización explícita (`ValidationOptions.authorizedResourceIds`); un recurso no autorizado se rechaza con `GRAPH_RESOURCE_NOT_AUTHORIZED`. No hay carga automática de archivos/plugins desde presets.
- **Descriptores para agentes:** `NodeRegistry` expone `NodeDescriptor`/`PortDescriptor`/`ParamDescriptor` versionados con unidades, rangos, capacidades, automatización/modulación y latencia; `GraphApi` ofrece `graph.list_types` paginado, `graph.describe_type`, `graph.validate/compile/inspect` y contratos JSON de herramientas futuras. Esto servirá de base para `resource.*`, Sound Grid, dispositivos personalizados y presets on-demand, sin confundirlo con un índice acústico ya implementado.
- **Especificaciones futuras creadas:** `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md` y `NATIVE_PLUGIN_SUITE_FUTURE.md` amplían el roadmap de Fase 9/10 (análisis musical/vocal, descriptors de recursos/presets, Vocal Tune, suite nativa). No se implementan en 2B.4 ni se registran herramientas `analysis.*`.
- **Privacidad y licencias:** se mantienen Local-First, permisos explícitos y revisión de licencias; no se eluden protecciones/licencias de formatos propietarios y no se envían recursos/audios a servicios externos por defecto.

## Actualizacion 2B.5 (Routing Graph)

- La Fase 2B.5 anade el Routing Graph autoritativo en `Project` v8 y 4 descriptores nativos nuevos en `dawgraph` (`routing.track`, `routing.bus`, `routing.return`, `routing.master`; total 27 tipos) consultables por agentes. `routing.describe` expone capacidades reales (busToBus, returns, pre/post-fader, sidechain a compresor, sin feedback/hardware/multicanal) y nodos/efectos/compresores con sus ids.
- Esto **no** implementa Resource Intelligence ni indexacion de recursos: no hay indice semantico de samples/loops/presets, embeddings ni similitud acustica. El grafo de routing es estado musical editable del proyecto; los recursos/presets siguen siendo el diseno futuro de este documento (2B.10/Fase 9).
