# ONBOARDING_AND_LEARNING — Learning System (diseño completo, sin implementar)

> Requisito obligatorio de la spec (§4). La idea clave de arquitectura:
> **un tutorial es una secuencia de comandos del dispatcher con
> postcondiciones comprobables sobre el Project Engine**. Así, «completado»
> significa que el estado real cumple el paso — no que el usuario hizo clic
> en «Siguiente». Y el mismo mecanismo sirve para que la API verifique
> aprendizajes o produzca proyectos guiados.

## 1. Primera apertura

Asistente de bienvenida no bloqueante (seguir / saltar / posponer; se ignora
para siempre tras saltar). Explica en ≤5 pantallas: qué es una pista, un
clip, una nota; mapa de espacios de trabajo; y ofrece directamente el
«Tutorial de primera producción». Preferencia guardada por usuario.

## 2. Tutoriales interactivos reactivos

Motor de pasos: cada paso = {texto breve, foco visual (resaltar control),
acción esperada (selector de estado), ayuda si falla}. El motor escucha el
historial de comandos (`stateVersion` + eventos) y solo avanza cuando la
postcondición se cumple en el modelo. Si el usuario hace otra cosa válida,
se adapta; si se atasca 30 s, ofrece pista concreta.

**Primera producción** (spec §4.2): crear pista → elegir tipo → instrumento
interno → 4 notas MIDI → reproducir → guardar → exportar WAV. Al final:
proyecto real guardable y celebración sobria. Nada de funciones ficticias:
el tutorial solo enseña lo que el build realmente soporta (hoy: synth
interno + render WAV; al llegar VST3/CLAP reales se añaden sus pasos).

Catálogo inicial **[diseñado]**: Arrangement básico · melodías (escala y
motivo) · Piano Roll · instrumentos · patrones de batería · Mixer ·
ecualización/compresión (cuando existan FX internos) · automatización ·
grabación (cuando exista) · mezcla · exportación · plugins (escaneo real).

## 3. Ayuda contextual y Centro de aprendizaje

- Todo control: botón «?» con qué hace / para qué / parámetros / efectos de
  cambiarlo / ejemplo. Generado desde la descripción del registro de
  herramientas cuando exista (fuente única GUI↔API↔ayuda).
- Centro permanente: tutoriales, cursos por objetivos, ejercicios con
  corrección automática, proyectos de ejemplo (archivos .daw.json reales),
  glosario musical, atajos, consejos rotativos y **progreso persistente**
  por usuario (repetible todo).

## 4. Tutor IA

Asistente educativo con acceso acotado y explícito:

| Modo | Puede | Confirmación |
|---|---|---|
| Enseñar | Explicar con el contexto de la herramienta/proyecto actual («¿por qué suena saturado?» → analiza picos y explica) | — |
| Recomendar | Proponer cambios («sube el bajo 2 dB y prueba») sin aplicarlos | — |
| Modificar | Ejecutar operaciones vía el dispatcher con los permisos del usuario | Sí, siempre visible y deshacible (undo) |

El Tutor usa las mismas herramientas públicas que cualquier agente MCP
(no hay puerta trasera) y declara qué modo está usando en cada respuesta.

## 5. Especificación de datos del Learning System

- `Lesson{ id, title, steps[], prerequisites[], xp }`,
  `Step{ instruction, spotlightTarget, expect: Postcondition, hint }`.
- `Progress{ userBasics, completedLessons[], exerciseScores{}, lastSeen }`
  persistido fuera del proyecto (perfil), nunca dentro del .daw.json.
- Postcondiciones expresables hoy con el dispatcher: existencia de pista
  de tipo X, ≥N notas en clip, proyecto guardado, WAV renderizado con
  peak>0 — exactamente el tipo de checks que `tests/` ya hace para agentes.

## 6. Criterios de aceptación (cuando se implemente)

Usuario sin experiencia completa «Primera producción» sin ayuda externa;
el motor no avanza sin la postcondición; saltar/posponer funciona en
primera apertura; el progreso sobrevive al reinicio; el Tutor no puede
modificar sin confirmación ni usar herramientas fuera del registro.

## 7. Estado implementado (Fase 5 restante)

Implementado y verificado (GUI + API + MCP, ver
`PHASE_5_REMAINING_MODULES_REPORT.md`):

- **Asistente de primera configuración**: diálogo de bienvenida solo en la
  primera ejecución (sin progreso guardado), con Empezar/Omitir/Más tarde
  y línea de dispositivo de audio. Omisión registrada como tal.
- **Lecciones por niveles** (`learn.list` expone `level`):
  Principiante — `first_production`, `mixer_basics`, `automation_intro`,
  `piano_roll_basics`; Intermedio — `effects_and_master`,
  `automation_master`. Cada paso se verifica con postcondiciones reales
  sobre el proyecto o la bitácora (`learn.check`), con pausa, salto,
  reinicio y reanudación por sesión persistida en
  `learn-progress.json` (`DAWAI_LEARN_PROGRESS` o `%LOCALAPPDATA%\DAWAI`).
- **Progreso visible**: la pestaña Learn muestra nivel por lección,
  marca de completada y «Progreso: X de N lecciones completadas».
- **Tutor IA contextual**: `tutor.ask {question, module}` analiza el
  proyecto real (pistas, notas, efectos, envíos, lanes, master, último
  render) y detecta problemas (clipping en el último render, canales con
  ganancia > +6 dB, MIDIs con clips todos en mute, master muy bajo).
  Modos: **explicar** (sin tocar nada), **recomendar** (propuestas con
  comando+parámetros, no ejecutadas) y **ejecutar** (`tutor.apply`, con
  los permisos del llamante, actor `tutor` en bitácora y validación de
  comando registrado). Nada se modifica en silencio.
- **Ayuda por módulo**: la GUI adjunta el módulo activo (playlist, rack,
  piano, mixer, automation, learn) al preguntar.

Limitación conocida: las lecciones verifican sobre el proyecto actual
(no cargan proyectos de ejemplo propios); el proyecto de validación
reutilizado en las capturas actúa como material de práctica.
