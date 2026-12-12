# RISK_REGISTER — riesgos, impacto y mitigación

| ID | Riesgo | Prob. | Impacto | Mitigación / estado |
|---|---|---|---|---|
| R-01 | **Sin git ni CI**: el prototipo puede perderse o degradarse sin rastro | Alta | Alto | Fase 1 del roadmap: repo + CI + higiene **antes** de seguir construyendo. Hoy no hay red de seguridad cambios |
| R-02 | **Escaneo de plugins en proceso**: cargar una DLL defectuosa/maligna en el DAW puede crashear o comprometer el equipo | Media | Alto | Hoy solo se escanea en tests/fixtures; diseño: escaneo y ejecución **fuera de proceso** (Fase 3). No ejecutar scan sobre fuentes no confiables hasta entonces |
| R-03 | **Crash de plugin en tiempo real** sin aislamiento | Alta | Alto | IPC por memoria compartida + supervisor (diseñado, no hecho). Hasta entonces, limitación declarada |
| R-04 | **Licencias**: VST3 pre-3.8 (propietaria/GPL), JUCE AGPL, Qt LGPL, ASIO, códecs MP3 | Media | Alto | Decisiones documentadas (ENGINEERING_DECISIONS): VST3 3.8 MIT, CLAP MIT, sin JUCE/ASIO sin revisión, MP3 solo con códec licenciado. Revisión legal antes de distribuir |
| R-05 | **Alcance desbordado**: 15 módulos + IA + educación es trabajo de años | Alta | Alto | Roadmap por fases con puertas de aceptación; núcleo usable desde Fase 2; nada se promete fuera de su fase |
| R-06 | **Latencia/calidad de audio** insuficiente en WASAPI compartido | Media | Medio | Modos exclusivo/ASIO (tras revisión legal), medición de roundtrip en Fase 2, resampler de calidad |
| R-07 | **Pérdida de proyectos** (corrupción, crash a mitad de guardado) | Media | Alto | Atómico + .bak hoy; journal/autosave + test de caos en Fase 7 |
| R-08 | **Agentes con permisos excesivos** modifican o filtran proyectos/archivos | Media | Alto | Permisos por categoría + confirmación + rutas acotadas (hecho); bitácora de acciones de agente y modo solo-lectura por defecto en SDK (Fase 4) |
| R-09 | **Dependencia de terceros sin probar** (Nexus, plugins populares) | Alta | Medio | Batería de compatibilidad con evidencias (PLUGIN_COMPATIBILITY §4); «no probado» ≠ «compatible» |
| R-10 | **GUI inabarcable** (decisión Qt vs propio, accesibilidad, DPI) | Media | Medio | Prototipos desechables con criterio (licencia+accesibilidad+coste), decisión registrada antes de construir |
| R-11 | **LUFS/mediciones incorrectas** presentadas como profesionales | Media | Medio | Estimación actual etiquetada; BS.1770 real con tests contra señales de referencia en Fase 2 |
| R-12 | **Competencia**: FL 2026 ya trae asistente IA (Gopher), nube y stems IA | Alta | Medio | Diferencial por API abierta verificable + aprendizaje integrado (FEATURE_COMPARISON), no por copiar su chat |
| R-13 | Seguridad del parser JSON/formato ante archivos hostiles | Baja | Medio | Parser estricto propio con tests; fuzzing en Fase 7; validación de rutas (hecha) |

## Riesgos aceptados conscientemente hoy

- El escaneo CLAP instancia plugins en proceso (solo fixtures propios).
- LUFS es estimación etiquetada, no BS.1770.
- Sin aislamiento, sin grabación, sin MP3, sin VST3 host: declarados en
  `system.capabilities` y en docs/05-roadmap-status.md; **no** se anuncian.
