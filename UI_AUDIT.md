# UI_AUDIT — Auditoría visual de DAWAI Studio (antes del rediseño profesional)

Fecha: 2026-12-13 · GUI auditada: `src/gui_studio_main.cpp` (DAWAI Studio, commit a881192) + referencia funcional `src/gui_main.cpp` (GUI clásica Fase 5-6). Método: inspección de código + capturas reales de la app en ejecución (`docs/phase7/studio_session_play.png`, `build/studio_mixer.png`, `build/studio_arrangement.png`, proyecto `p7_live` 13 pistas/18 compases).

## 1. Inventario real (qué existe hoy)

| Área | Estado en Studio | Funcional |
|---|---|---|
| Ventana principal / barra superior | Transporte Play/Stop/Rec(deshabilitado honesto)/TEST SALIDA/RENDER/SAVE/LOAD/tema/tempo ± | Sí, todo vía dispatcher; Rec explica que usa API |
| Pestañas Session/Arrangement/Piano/Mixer/Learn | 5 vistas owner-drawn en un lienzo, teclado 1-5 | Sí |
| Session | Filas con nombre/inst/M-S/fader/pan + celdas por escena; crear clip con doble clic | Sí, pero celdas por fórmula (no por contenido real al 100 %) |
| Arrangement | Regla por compases, clips, playhead arrastrable, zoom rueda | Sí |
| Piano Roll | Teclado, rejilla, crear/borrar notas, scroll | Parcial (sin lane de velocity, sin zoom vertical, sin herramientas) |
| Mixer | Strips con fader/pan/M-S + medidor real por pista + MASTER con `outputPeak()` real | Sí |
| Browser lateral | Categorías INST/DRUMS/FX/SAMPLES/FAV, buscador, preview (Enter/clic), doble clic inserta | Parcial (FAV sin implementar, DRUMS/FX por heurística de texto, sin tags/colecciones) |
| Barra de estado | Versión/BAR/tempo/transporte/OUT real/mensaje | Sí, medidor OUT es del stream WASAPI |
| TEST SALIDA | Genera tono 440 Hz por motor preview + indica mirar medidor OUT | Sí |

| Área de la GUI clásica | Estado en Studio | Riesgo |
|---|---|---|
| Channel Rack | **Ausente** | Regresión funcional |
| Automation editor | **Ausente** | Regresión funcional |
| Plugin Host (lista/add/remove/bypass/editor) | **Ausente** (solo `instrument.set_native` en Browser) | Regresión funcional |
| Biblioteca samples completa (tags/colecciones/favoritos persistentes) | Parcial (search+insert, sin colecciones/tags) | Regresión parcial |
| Ventanas instrumento/efectos (parámetros) | **Ausentes** | Regresión funcional |
| Ajustes (dispositivo audio, tema persistente, buffer) | **Ausente** (tema solo toggle memoria) | Regresión parcial |
| Productor IA integrado | **Ausente** | Falta cap. 6 del encargo |
| Menús / diálogos propios / notificaciones | Solo diálogos OS de archivo; sin menú, sin toasts | Falta cap. 4/7/9 |
| Marcadores de sección, waveforms, mini-notas en clips | Clips planos con nombre; sin waveform/preview | Densidad < estándar DAW |

## 2. Problemas visuales confirmados (con captura)

1. **Jerarquía débil en cabecera**: 8 botones grises del mismo peso; Play no destaca como acción primaria; TEST SALIDA compite visualmente con RENDER. (P0)
2. **Pestañas sin indicador de progreso**: solo texto naranja; sin subrayado animado ni contador (nº pistas/clips). (P1)
3. **Browser denso pero ambiguo**: filtros DRUMS/FX por coincidencia de texto (un "Shaker C.wav" puede caer donde no debe); FAV no hace nada; el hint inferior recorta texto. Contraste del placeholder mejorable. (P0 funcional)
4. **Session: celdas por fórmula, no por contenido**: la celda se pinta si `start` cae en el rango de escena; dos clips solapados en la misma escena se ocultan. Sin waveforms/mini-notas: imposible distinguir un clip lleno de uno vacío sin abrirlo. (P0)
5. **Arrangement sin marcadores ni selección múltiple**: sin regla de marcadores, sin goma de selección, sin resize de clips con ratón. Zoom solo por rueda (sin botones visibles). (P0)
6. **Piano Roll incompleto**: sin lane de velocities, sin zoom vertical, sin herramientas dibujar/seleccionar/borrar, sin escala resaltada, sin cuantizar. Para edición real es insuficiente. (P0)
7. **Mixer sin slots**: no muestra efectos/instrumento editable; "ganancia real" como etiqueta permanente añade ruido; MASTER sin fader (solo medidor). (P1)
8. **Tipografía**: 4 fuentes (UI/bold/big/mono) bien, pero tamaños fijos en px sin escala DPI; a 125 % de Windows los textos de 11 px se ven pequeños y los botones no crecen. (P1)
9. **Espaciado/consistencia**: radios 3-7 px mezclados; paddings 4-14 px sin escala; separadores de 1 px a veces `grid`, a veces `line`. (P1)
10. **Estados interactivos**: no hay hover/focus/disabled visibles; los botones owner-drawn no cambian al pasar el ratón; sin cursor de mano en zonas clicables; sin tooltips. (P0)
11. **Notificaciones**: el estado comparte línea con mensajes; los errores desaparecen con el siguiente repintado; sin historial. (P1)
12. **Learn**: lista plana sin niveles/progreso real ni tutor conversacional (la clásica tenía tutor con preguntas). (P1)
13. **Ventana/claro**: tema claro existe en código pero sin acabado (contrastes sin validar). (P2)
14. **Rendimiento**: repintado completo a 80 ms siempre; con 13 pistas va bien, pero sin invalidación por regiones puede escalar mal a 40+ pistas. (P1)

## 3. Decorativo vs funcional (verificación)

En Studio **no hay controles decorativos**: cada botón/fader/celda ejecuta dispatcher real (verificado en código: `instrument.set_native`, `audio.create_clip`, `midi.add_note/delete_note`, `mixer.*`, `transport.*`, `learn.start`, `render.master`, `audio.preview`). Lo que hay son **ausencias** (tabla §1), no adornos. Se mantiene la regla: nada que parezca control y no actúe.

## 4. Prioridades para el rediseño

- **P0**: completar Rack/Automation/Library/Plugins/AI/Settings sin perder lo que ya funciona; hover/focus/disabled + cursores; Piano Roll con velocities + herramientas; clips con contenido real (waveform/mini-notas); marcadores; toasts; selector de dispositivo.
- **P1**: design tokens unificados (radio/espaciado/bordes), tabs con estado, mixer con slots, Learn con niveles/progreso, invalidación por regiones, tema claro validado.
- **P2**: animaciones discretas (transiciones de vista, fundido de toast, playhead suave), iconografía propia dibujada, escalado DPI.

No se empieza por componentes aleatorios: primero `DESIGN_SYSTEM.md` (tokens + componentes + reglas), luego implementación por áreas con capturas reales.
