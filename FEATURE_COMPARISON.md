# FEATURE_COMPARISON — FL Studio 2026 (verificado) vs. este producto

> Investigación con fuentes públicas (consultadas dic-2026). «FL» = FL Studio
> 2026.x según Image-Line. Nada de la columna «Nosotros» se da por hecho:
> estado según auditoría del repo. Esto es una matriz de diseño, no publicidad.

## Fuentes principales

- Novedades FL Studio 2026 / 2026.2: https://www.image-line.com/fl-studio/release/2026 y /release/2026-2
- Historial de versiones: https://www.image-line.com/fl-studio/releases
- Manual MIDI scripting (Python): https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/midi_scripting.htm
- Stubs comunitarios oficiales de la API: https://github.com/IL-Group/FL-Studio-API-Stubs
- Tabla de especificaciones (formato host): Dubspot, «FL Studio 2026.2 Adds…» (2026-12-07)

## Matriz

| Capacidad | FL Studio 2026.x (verificado) | Nosotros hoy (auditado) | Decisión **[diseñado]** |
|---|---|---|---|
| Formatos host plugin | VST2, VST3, AU (mac), CLAP + nativos (tabla Dubspot) | CLAP ✅ fixture propio; VST3 solo escaneo | **Igualar**: CLAP + VST3 reales; VST2 solo si hay vía legal |
| Asistente IA integrado | «Gopher»: organiza pistas, niveles, ruteo, genera scripts de piano roll/VFX (release 2026) | Sin tutor embebido; agentes externos por MCP | **Mejorar**: Tutor IA + agentes externos abiertos por MCP, operaciones verificables (Gopher es cerrado/opaco desde fuera) |
| API para terceros | MIDI scripting Python (módulos playlist/channels/mixer/patterns/transport/plugins…) orientado a controladores, por índices | Dispatcher 78 herramientas, ids estables, transacciones, permisos, dry-run, MCP | **Mejorar**: API de proyecto completa y estable; mantener scripting embebido como capa |
| Backup en nube | FL Cloud: 500 MB gratis, proyectos desde el DAW | Local atómico + `.bak` | **Igualar con privacidad**: backup local obligatorio; nube opcional y cifrada, nunca requisito |
| Separación de stems IA | Modelo 6 stems (voz, batería, bajo, guitarra, piano, instrumentos) en All Plugins; 4 stems en Producer+ (2026.2) | Stems por render de pista (no separación IA de audio) | **Añadir**: separación como herramienta de análisis/importación, etiquetada con su error conocido |
| Detección de acordes/escala | Chord detection en piano roll, Chord Stamp con voice-leading (2026) | Análisis musical básico (conteos, FFT de WAV) | **Igualar/mejorar**: detección + «mantener en tonalidad» como servicio del núcleo, usable por API |
| Mixer | Hasta 25 slots de efecto por pista (2026.2), PDC automático+manual, Absolute Routing | Ganancia/pan/mute/solo/sends/buses básicos, sin PDC aún | **Igualar**: PDC, más slots (plugin chains), ruteo absoluto |
| Edición de audio | Edison, Newtime, Newtone (pitch), Gross Beat (ediciones) | Clips WAV, split/move; sin editor espectral ni pitch | **Igualar progresivamente**: editor no destructivo, slicing, transitorios |
| ARA (Melodyne/Vocalign…) | **No soportado** (admin IL, foro oficial 2024-10: «currently doesn't support ARA at all»; prensa 2025 lo confirma) | No soportado | **Oportunidad diferencial**: soportar ARA 2 tras el núcleo (licencia ARA abierta vía Celemony/Presonus) |
| Grabación | Sí (audio/MIDI, monitoring con PDC selectivo) | **No** | **Igualar**: Recording Engine con tomas/comping |
| Exportación | WAV/MP3/etc, stems | WAV PCM16/24/float + stems; **sin MP3** | **Igualar**: MP3/AAC/FLAC según códecs licenciables |
| Tutoriales in-app | Videos/docs externos; sin sistema de ejercicios con progreso dentro del DAW (a verificar en cada edición) | **No existe** (diseñado: Learning System) | **Diferencial**: tutoriales reactivos + progreso guardado + Tutor IA con contexto |
| Espacios de trabajo / modos | Vistas clásicas (Playlist, Piano roll, Mixer, Browser…), sin modo principiante guiado | GUI base única | **Mejorar**: espacios de trabajo + modo principiante/progresivo (§UI_UX_SPEC) |
| Atajos personalizables | 2026.2: toolbar/menú/channel rack personalizables («It's a start!») | No | **Igualar/mejorar**: mapa completo de atajos configurable y exportable |
| Scripting de automatización | Scripts Python de controlador; automatización por clips | Automatización gain/pan por API; parámetros CLAP fijables (no automatizables aún) | **Mejorar**: cualquier parámetro automatizable + curvas generadas/asistidas |

## Problemas de UX de los DAW actuales que atacamos

1. Primera apertura abrumadora → onboarding reactivo y revelado progresivo.
2. Funciones escondidas en menús → búsqueda global de comandos (el mismo
   registro de herramientas: buscar = encontrar la operación API).
3. Índices posicionales frágiles en scripting (FL) → ids estables persistidos.
4. «Hecho» sin evidencia → dry-run + verificación de estado posterior.
5. Pérdida de trabajo → atómico + .bak hoy; journal/autosave en roadmap.
6. Plugins que tumban el DAW → aislamiento por proceso (roadmap, no actual).

## Innovaciones candidatas (a validar con usuarios, no promesas)

- Agentes por rol con presupuestos de permiso y bitácora auditable.
- Comparador de versiones/renders A/B con diff musical (§DATA_MODEL).
- «Modo práctica»: ejercicios con corrección automática en el Centro de aprendizaje.
- Mastering asistido con informe objetivo (LUFS BS.1770 real, no estimación).

> Nota de honestidad: la columna FL se basa en páginas/manuales públicos;
> las ediciones (Fruity/Producer/Signature/All Plugins) varían qué entra.
> Antes de cualquier afirmación comercial, re-verificar contra la edición concreta.
