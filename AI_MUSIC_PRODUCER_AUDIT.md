# Auditoría del Productor IA — Arquitectura actual y diagnóstico musical

Fecha: 2026-12-13 · Alcance: sistema de producción IA existente (Fases 4–6) antes de la especialización en reggaetón clásico 2000–2008. Evidencia: código en `src/ai/`, `src/core/Commands.cpp`, `examples/ai_producer.py`, `examples/agents.py`, `examples/mcp_agent.py` y el script de drums generado en la sesión anterior (`build/_reggaeton_drums.py`, no versionado).

## 1. Arquitectura real del "Productor IA" hoy

No existe un productor musical en el núcleo C++. Lo que hay:

- **`src/ai/McpServer.cpp`**: expone el dispatcher por MCP. Los "roles" (`_actor`: compositor, mezclador, mastering…) son **solo una etiqueta de autor en la bitácora** (líneas 66–68). No hay prompts, planes ni criterio musical en C++: la inteligencia reside 100 % en el cliente LLM externo.
- **`examples/ai_producer.py`** (Fase 6): secuencia fija de llamadas (catálogo → biblioteca → pistas → generators → efectos → render → peak → master). Es un **ejecutor de operaciones**, no un productor: no tiene perfil de estilo, ni secciones, ni evaluación musical, ni justificación de decisiones.
- **`examples/agents.py`** (ejemplo API): `ComposerAgent` con progresión Am–F–C–G **hardcodeada** y notas de bajo en patrón fijo; `ProducerAgent` **duplica los clips literalmente** para la "estrofa" (repetición); `MixerAgent` ajusta cada stem a un pico objetivo ciego (0,5) sin criterio espectral ni de estilo; `AnalystAgent` vuelca métricas sin interpretarlas ni corregir nada. Una sola pasada, sin iteración.
- **`examples/mcp_agent.py`** (Fase 4): produce una canción pop genérica por MCP. Sin identidad de estilo.

## 2. Generadores de composición (`src/core/Commands.cpp`)

| Comando | Qué hace realmente | Problema musical |
|---|---|---|
| `midi.generate_drums` | Plantillas `four-floor`/`basic`/`halftime`: bombo a tiempos, hat en 8avos a velocidad uniforme (2/3), **idéntico en cada compás** | Música electrónica genérica; **no existe dembow**; sin acentos, sin silencios, sin ghosts, sin variación, sin swing, sin fills |
| `midi.generate_melody` | Random-walk ±2 grados de escala con densidad uniforme y velocidad ±10 | Sin motivo, sin fraseo (sin silencios/respiros), sin apuntar a tonos del acorde, sin repetición/variación |
| `midi.generate_bass` | Patrones fijos (`root/octave/fifth/walk`) sobre **una sola raíz** | Ignora la progresión; no coordina con el kick (solapamiento garantizado); rellena todos los pasos |
| `midi.generate_chords` | Acorde por símbolo, duración fija | Correcto como acordeón armónico, pero sin ritmo de stabs propio del estilo ni inversión/voice-leading |
| `midi.humanize` | Jitter uniforme con semilla | Única herramienta de "groove"; no modela swing ni acentuación por rol |

## 3. Selección de sonidos y uso de bibliotecas

- El Productor IA (Fase 6) usa la biblioteca solo para buscar `loop_tono` por texto y coger el primer resultado. **No clasifica** kicks/snares/hats, **no compara** candidatos, **no analiza** decaimiento/brillo/peso, **no justifica** elecciones. Si la primera coincidencia es mala, se usa igual.
- El script de drums de reggaetón de la sesión anterior eligió samples **a mano por nombre de archivo** (fuera del sistema de bibliotecas): ni siquiera utilizó `library.*`, aunque existía.
- La biblioteca persiste metadatos útiles (duración, formato, picos, BPM/tonalidad estimados) pero **no categoriza por rol** ni expone rasgos tímbricos (peso grave, brillo, ataque, decaimiento) que un productor usaría para elegir.

## 4. Evaluación y bucle de producción

- `ai_producer.py` comprueba `peak > 0.98` y baja el master si hace falta: criterio técnico, no musical. Termina en cuanto las operaciones no fallan.
- `tutor.ask` detecta problemas técnicos (clipping en último render, canales > +6 dB, mutes) y `analysis.project_summary` resume conteos; **ningún agente los usa** en bucle de corrección.
- No existe: análisis de densidad por voz, repetición entre compases, coordinación kick–bajo, solapamientos enmascarantes, balance por bandas, ni comparación entre iteraciones. LUFS se trata como objetivo único ("si el LUFS da −14, la producción está bien"), confundiendo métrica técnica con calidad.

## 5. Por qué los drums de reggaetón anteriores sonaban "a rejilla"

El loop entregado en la sesión anterior (`dembow_2000s_drums.wav`) acertaba lo básico (celda dembow reconocible, samples de la época, master sin clipping) pero, auditado:

1. **Misma celda en los 8 compases**: única variación = ghost kick + open hat en compases pares. Repetición de compás ≈ total; sin secciones (el arreglo no tiene intro/verso/coro, es un loop de 8 compases).
2. **Hats en los 16 pasos sin excepción**: relleno total del secuenciador. Un productor real deja huecos; los 16avos constantes a velocidad escalonada suenan a plantilla.
3. **Sin swing ni acentuación por rol**: todo a rejilla perfecta salvo un humanize genérico en hats/shaker.
4. **Sin coordinación kick–bajo**: no había bajo, pero el diseño tampoco lo contemplaba.
5. **Selección de samples fija por nombre**, sin comparar alternativas de la biblioteca ni verificar rasgos (p. ej., el kick elegido por duración/pico, no por peso sub ni ataque).
6. **Evaluación = peak/LUFS únicamente.** Nada midió densidad, repetición ni coherencia.

## 6. Decisiones arbitrarias y patrones genéricos detectados

- Progresiones y tempos hardcodeados en ejemplos (`Am–F–C–G` a 120 BPM en `agents.py`; el productor Fase 6 tampoco razona tempo/tonalidad).
- `generate_drums` con nombres de electrónica (`four-floor`) presentados como herramienta universal de batería.
- Roles MCP como etiquetas sin contenido: "compositor/mezclador/mastering" no cambian ninguna decisión, solo el autor del log.
- Ningún agente puede responder "¿por qué este kick y no otro?", "¿qué problema tiene este patrón?", o "¿qué cambiaste entre la v1 y la v2 y por qué?".

## 7. Conclusiones

1. La arquitectura AI-Native (dispatcher único, MCP/API/GUI con paridad, permisos, persistencia) es **sólida y reutilizable tal cual**: el problema no es técnico, es de **conocimiento musical y de evaluación**.
2. Falta una capa de **inteligencia musical especializada** que (a) conozca el estilo (reggaetón puertorriqueño clásico 2000–2008) como sistema — roles, dembow y variantes, acentos, silencios, secciones, fills, coordinación bajo–kick, estética sonora de la época —, (b) seleccione samples de la biblioteca **comparando rasgos reales** y justificando, y (c) **evalúe y corrija** con métricas musicales verificables en bucle.
3. Los generadores genéricos actuales deben convivir con el nuevo sistema (no se rompen), pero el productor especializado no debe apoyarse en `generate_drums` electrónico ni en melodía random-walk para su núcleo.

El diseño de esa capa está en `AI_MUSIC_PRODUCER_DESIGN.md`.
