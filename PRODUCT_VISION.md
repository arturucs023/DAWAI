# PRODUCT_VISION — AI-Native DAW

> Documento de diseño (Fase 0 de la nueva especificación). Estado de cada
> afirmación: **[verificado]** (probado en este repo), **[diseñado]**
> (compromiso de diseño, sin implementar), **[pendiente]**.
> Fuentes externas citadas con URL y fecha de consulta: diciembre de 2026.

## 1. Una frase

Un DAW profesional para Windows donde **la misma operación completa** puede
hacerla una persona con el ratón o un agente de IA por API/MCP, con
resultados verificables, y donde una persona que nunca ha producido puede
aprender dentro del propio programa sin perder potencia profesional.

## 2. Público y promesa

| Persona | Necesidad | Respuesta del producto **[diseñado]** |
|---|---|---|
| Principiante absoluto | «No sé ni qué es una pista» | Onboarding interactivo que reacciona a sus acciones, Centro de aprendizaje con progreso, Tutor IA con contexto (§4) |
| Productor intermedio | Velocidad, menos fricción | Espacios de trabajo, búsqueda global, automatización profunda, agentes que proponen |
| Profesional | Precisión, compatibilidad, no perder proyectos | Hosting VST3/CLAP verificado, PDC, render/stems, recuperación, API completa |
| Agente de IA (externo) | Control total sin GUI | MCP + API nativa + SDK con esquemas, permisos, transacciones y lectura de resultados |

## 3. Diferencial (qué NO es «un chatbot pegado»)

FL Studio 2026 ya incluye un asistente, «Gopher», que según Image-Line puede
organizar pistas, ajustar niveles, rutear y generar scripts de piano roll
(https://www.image-line.com/fl-studio/release/2026). Nuestro diferencial no
es «tener IA» sino su forma:

1. **IA como usuaria de primera clase, no como chat**: cualquier agente MCP
   externo opera el DAW completo por herramientas tipadas, sin el programa
   que «habla» con un modelo propietario embebido.
2. **Operaciones verificables**: cada herramienta devuelve estado posterior
   consultable; nada de «hecho» sin evidencia (regla heredada del código
   actual: `docs/VALIDATION.md`).
3. **Paridad total GUI/API**: novedad frente al MIDI scripting de FL Studio,
   que expone callbacks orientados a controladores por índices posicionales
   (documentación oficial de MIDI scripting, Image-Line) — útil pero no una
   API de proyecto transaccional con ids estables.
4. **Aprendizaje integrado**: tutoriales reactivos y Tutor IA con contexto
   del proyecto, distinguiendo enseñar / recomendar / modificar.
5. **Huecos de mercado documentados** (ver FEATURE_COMPARISON.md): ARA,
   API de proyecto para agentes, recuperación/versionado abierto.

## 4. Principios de producto

1. Sin funcionalidades simuladas. Un botón sin función implementada no existe.
2. Sin pérdida silenciosa: validación estricta, errores con código estable,
   guardado atómico, backup.
3. La potencia no se esconde tras el modo principiante: se revela progresivamente.
4. Compatibilidad de plugins solo se afirma con prueba real (§8 de la spec).
5. Todo lo que la GUI hace, la API lo hace por el mismo camino (dispatcher único).
6. Privacidad por diseño: nada sale de la máquina sin permiso explícito
   (sin nube obligatoria; el backup local es el mecanismo base).

## 5. Punto de partida auditado (diciembre 2026)

Prototipo existente en este repo (~7.1k líneas C++/Python, sin git):
núcleo, transporte WASAPI, modelo v2 con migración, dispatcher de 78
herramientas, MCP stdio, API JSONL, render WAV/stems, análisis básico,
host CLAP verificado con fixture propio, GUI Win32 base, agentes de ejemplo.
170 checks en verde. **No** es el producto: faltan VST3 host, grabación, MP3,
Learning System, GUI profesional, mastering, edición de audio avanzada…
Detalle completo en ARCHITECTURE.md §Auditoría y DEVELOPMENT_ROADMAP.md.

## 6. Criterios de «superior a FL Studio» medibles

No se acepta como afirmación de marketing. Se medirá por: cobertura de la
matriz FEATURE_COMPARISON.md, tiempo hasta la primera producción exportada
de un usuario nuevo (prueba con usuarios), latencia medida del motor,
nº de plugins reales coincidentes en la batería de compatibilidad, y
completitud de la API frente a la GUI (prueba de paridad automática).
