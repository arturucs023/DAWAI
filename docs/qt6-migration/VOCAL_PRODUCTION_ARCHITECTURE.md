# VOCAL_PRODUCTION_ARCHITECTURE — Producción vocal completa (especificación preliminar)

- **Fecha:** 2026-12-18
- **Estado:** **especificación preliminar / línea futura. No implementado en 2B.4.** No existe grabación vocal integrada, comping, corrección tonal, Vocal Tune, suite vocal ni workspace de producto implementado en esta fase. El proyecto conserva el formato v7 y DAWAI no se limita a beats/instrumental como objetivo de producto.
- **Principio:** DAWAI debe poder acompañar la producción de canciones completas donde el usuario graba su propia voz, preservando siempre las grabaciones originales, permisos explícitos del micrófono y enfoque local-first.

---

## 1. Flujo objetivo (futuro)

1. **Preparación:** seleccionar dispositivo/entrada de micrófono, frecuencia de muestreo, canales, tamaño de buffer (según capacidades reales del backend), latencia de ida y vuelta, y permisos de acceso al micrófono.
2. **Monitorización:** directa (si el backend lo permite sin realimentación) y/o procesada (cadena vocal con latencia compensada); aviso honesto si el motor no puede ofrecer monitorización directa.
3. **Grabación:** armado de pista, selección de compás/región, metrónomo si existe, **punch-in/punch-out**, grabación por tomas, pre-roll/post-roll, cuantización opcional no destructiva, nombres/notas de toma y metadatos de sesión.
4. **Edición no destructiva:** cada toma conserva su audio original en disco; recortes, fades, comping, slip, pitch/time se guardan como ediciones/regiones no destructivas o renders derivados con referencia al original.
5. **Comping:** selección de frases/tomas por compás o sílaba, crossfades, comping avanzado (líneas de compás, sincronización entre tomas, audicionar alternativas) en línea futura.
6. **Limpieza y corrección:** reducción de ruido, eliminación de respiraciones/plosivas opcional, corrección de afinación (Vocal Tune futuro), corrección temporal/alineación, de-essing, EQ, compresión, saturación, reverb, delay.
7. **Dobles, adlibs, coros y armonías:** creación de pistas/capas desde tomas o generación asistida explícita, con edición y mezcla independientes y sin ocultar el origen.
8. **Mezcla vocal:** cadena de inserts, envíos, automatización de volumen/pan/parámetros, sidechain, buses vocales, espacio estéreo.
9. **Masterización:** bus master con medición real (LUFS/true peak/clipping), limitador/true-peak si se aprueba, comparación antes/después y exportación.
10. **Validación:** reproducción y escucha humana, comparaciones A/B, informes de Vocal Intelligence antes/después.

---

## 2. Requisitos funcionales futuros

| Área | Capacidades futuras |
|---|---|
| Captura | Entrada mono/estéreo configurable, permisos, selección de dispositivo, latencia real reportada, contadores de xruns/drops, punch-in/out, grabación por tomas, pre-roll, monitorización directa/procesada, compensación de latencia de monitorización/PDC. |
| Tomas | Tomas no destructivas, nombres/notas, color/estado mute/solo, comping básico por regiones, crossfades, restore original, historial/undo. |
| Edición | Recorte/fade/split/slip no destructivo, alineación a referencia, time stretch offline, pitch shift/corrección con preservación de formantes, edición manual de curvas de pitch/timing (Vocal Pitch Editor futuro). |
| Limpieza | Puerta/expansor, reducción de ruido, de-essing, control de plosivas; siempre con bypass y comparación A/B; no eliminar originales. |
| Procesado | EQ paramétrico/dinámico, compresor, saturación, reverb, delay, dobles/adlibs/coros/armonías; todo editable y automatizable. |
| Mezcla/master | Fader/pan/sends/buses, automatización, medición loudness/true peak, limitador/true peak, A/B, exportación con verificación. |
| Programático | **Paridad futura**: toda operación musical debe tener equivalente MCP/API/CLI/SDK y comando del Dispatcher (cuando la capacidad exista), con contratos/permisos/errores; la UI no puede tener atajos exclusivos. |
| Datos/archivos | Grants explícitos de directorios; grabaciones originales preservadas; no transmitir grabaciones a servicios externos por defecto; cualquier envío externo requiere consentimiento explícito. |

---

## 3. Permisos, privacidad y seguridad

- **Micrófono:** activar la entrada y grabar requiere permiso explícito del usuario y respeto de las políticas del sistema operativo; estado visible de captura activa; no activar micrófono en segundo plano sin consentimiento.
- **Privacidad:** el audio de voz es dato sensible del usuario. El procesado y análisis son locales por defecto; no se sube a servicios externos ni a LLMs sin autorización explícita y mecanismo claro de consentimiento/revocación.
- **No inferir características personales sensibles** a partir de la voz (identidad, salud, emociones, orientación, origen, etc.) en la inteligencia vocal; ver `VOCAL_INTELLIGENCE_ARCHITECTURE.md`.
- **Preservación:** nunca sobrescribir la toma original al aplicar corrección tonal/temporal/procesado; mantener referencias y posibilidad de volver al estado original.
- **Permisos de comandos:** los comandos futuros de captura/edición/exportación deben declarar permisos (por ejemplo `read/edit/file/export/delete`) y aplicar confirmaciones/aprobaciones de sesión (base 2B.1/2B.2 y futura 2B.9), sin `confirm` auto-declarado por agentes.
- **Activos y algoritmos:** no copiar código, modelos, bancos de voz, marcas ni interfaces propietarias (p. ej. Melodyne, Auto-Tune); inspirarse funcionalmente y usar algoritmos propios/licenciados compatibles.

---

## 4. Vocal Tune (futuro dispositivo nativo)

`Vocal Tune` es el nombre provisional de un futuro dispositivo nativo de corrección tonal (no implementado en 2B.4; ver `NATIVE_PLUGIN_SUITE_FUTURE.md` y `VOCAL_INTELLIGENCE_ARCHITECTURE.md`):

- Detección monofónica de pitch (f0) con confianza, segmentación voiced/unvoiced y notas detectadas.
- Escala/tonalidad configurables, corrección cromática, `retuneSpeed`, `correctionAmount`, `humanize`, preservación de formantes, control de vibrato, transiciones entre notas, modos natural/creativo.
- Procesamiento offline y baja latencia cuando sea viable; latencia declarada si usa ventanas/lookahead.
- Automatización, edición manual (curva de pitch/nota), presets, control por agentes vía contrato de parámetros; no bloquea el camino RT con análisis costoso (ventanas/preanálisis fuera de RT cuando corresponda).
- Un editor avanzado de afinación vocal tipo Melodyne (Vocal Pitch Editor) se registra como línea futura separada.

---

## 5. Arquitectura y dependencias futuras

- **Base existente aprovechable (2B.1/2B.2):** sesiones, IPC, permisos, eventos, undo/redo, trabajos; `WasapiEngine`/grabación legacy existente (`Recording.*`) como antecedente a evaluar; `Project`/pistas/audio clips; `dawdsp` y `dawgraph` como base de procesado.
- **Pendiente de fases futuras:**
  - 2B.4: no implementa producción vocal; solo deja contratos de parámetros/analizadores/grafos.
  - 2B.6/2B.7: nodos FX/Sound Grid y DSP reutilizable para cadena vocal y monitorización; no Vocal Tune.
  - Fase 3–8: UI definitiva, flujos de grabación/comping/edición y workspace `Vocal Production` (registrado, no implementado).
  - Fase 9: Vocal Intelligence Engine / análisis vocal estructurado.
  - Fase 10: Native Plugin Suite y dispositivos vocales (Vocal Tune, de-esser, dinámica, EQ, reverb/delay, etc.); Vocal Pitch Editor/Alignment/restauración avanzada como ampliaciones futuras.
  - Fase 12: optimización/estabilidad.
- **Workspace futuro:** se registra `Vocal Production` como workspace de producto futuro (layout con pista vocal/tomas, editor de comping, cadena vocal, análisis vocal, mezcla/master); no se implementa en 2B.4 ni en el prototipo 2A.

---

## 6. Pruebas futuras (no ejecutadas en 2B.4)

- Permisos de micrófono/denegación, selección de dispositivo, latencia reportada, grabación de prueba con fixture/señal conocida.
- Preservación de originales tras ediciones/correcciones; undo/redo; comping no destructivo.
- Corrección tonal con señales sintéticas de frecuencia conocida (senos/barridos), vibrato, transiciones y cuantificación de cents; preservación de formantes medible.
- Punch-in/out y comping con regiones deterministas; comparación antes/después con Vocal Intelligence.
- Cadena vocal completa renderizada online/offline con paridad; exportación con true peak/clipping verificado.
- No envío de audio a red/servicios externos por defecto; grants y revocación.
- No se presentan estas pruebas como realizadas en 2B.4.

---

## 7. DAWAI Vocal Production Challenge (prueba de producto futura, NO realizada en 2B.4)

Se registra como prueba de validación futura: el usuario proporciona o graba una voz original; el agente debe poder producir o adaptar la instrumental, editar la voz, corregir afinación cuando sea necesario, procesarla, mezclarla y masterizarla, manteniendo todo editable y con paridad programática. Se evalúa con permisos explícitos, preservación de originales, comparación antes/después mediante Vocal Intelligence y escucha humana, sin presentarla como realizada ni reducirla a una puntuación automática. Ver también `MUSICAL_INTELLIGENCE_ARCHITECTURE.md` §9.
