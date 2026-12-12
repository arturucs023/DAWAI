# DEVELOPMENT_ROADMAP — fases con dependencias y criterios de aceptación

> Principio de la spec §13/§23: ninguna fase se declara terminada sin
> pruebas ejecutadas y limitaciones documentadas. **Estado actual** entre
> corchetes según auditoría (el prototipo se adelantó a este plan; las
> fases se reordenan para cerrar huecos en orden seguro).

## Fase 0 — Diseño (este paquete) · **[hecha]**
12 documentos + auditoría. *Aceptación:* revisión del usuario de este paquete.

## Fase 1 — Fundaciones auditadas y endurecidas · **[parcial: existe, falta origen]**
Git + CI, higiene de repo (fuera .obj), versionado, README de build reproducible.
*Dependencias:* Fase 0. *Aceptación:* clon limpio compila y pasa tests en máquina limpia.

## Fase 2 — Núcleo profesional mínimo
PDC, cadenas de efectos internos (EQ/compresión con propósito, no botones
vacíos), Recording Engine (captura, tomas), exportación MP3 con códec
licenciado, LUFS BS.1770 real. *Aceptación:* proyecto con grabación y
master renderizado pasan análisis independiente; suite verde.

## Fase 3 — Plugin Host real
VST3 SDK 3.8 (MIT) + CLAP, **aislamiento por proceso**, estados/presets,
automatización de parámetros. Batería de compatibilidad con plugins reales
(licenciados por el usuario; Nexus 3+ VST3 si se dispone de licencia).
*Aceptación:* matar un plugin en reproducción no pierde el proyecto;
matriz pública de compatibilidad con evidencias.

## Fase 4 — IA completa y SDK
Scripting embebido sobre el dispatcher, eventos/suscripciones, operaciones
largas cancelables con progreso, SDK para extensiones (permisos+aislamiento),
agentes por rol con bitácora. *Aceptación:* agente externo no privilegiado
produce una canción usando solo MCP (prueba §21 extendida con plugins reales).

## Fase 5 — GUI profesional y Learning System
Decisión Qt vs framework propio con prototipos; shell por espacios de
trabajo, modos principiante/avanzado, onboarding reactivo, Centro de
aprendizaje y Tutor IA (enseñar/recomendar/modificar). *Aceptación:*
5 usuarios noveles completan «Primera producción» sin ayuda externa;
paridad GUI/API automática sigue verde.

## Fase 6 — Producción avanzada
Edición de audio (no destructiva, slicing, transitorios, tono/tiempo),
editor espectral básico, separación de stems IA integrada y etiquetada,
mastering asistido con A/B, ARA 2 (evaluar licencia/alcance), comparación
de versiones entre renders/proyectos.

## Fase 7 — Estabilidad y release
Estrés (proyectos grandes, 100+ pistas), journal/autosave, recuperación
tras crash con test de caos, accesibilidad completa, instalador firmado,
documentación de usuario. *Aceptación:* informe VALIDATION de release con
limitaciones conocidas explícitas.

## Orden y dependencias críticas

```
0 ──► 1 ──► 2 ──► 3 ──► 4 ──► 7
                └─────► 5 ──► 6 ──► 7
```
La Fase 2 (PDC/grabación/MP3/LUFS) va antes del host pesado porque sin ella
los plugins «suenan» pero el producto no es profesional. La GUI (5) no
bloquea 2–4 porque el dispatcher ya es usable por API/MCP — deliberado.
