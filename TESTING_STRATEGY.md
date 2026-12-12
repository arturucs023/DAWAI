# TESTING_STRATEGY — calidad y pruebas (sin funcionalidades simuladas)

## 1. Niveles (ya practicados en el prototipo, se formalizan)

| Nivel | Qué | Hoy |
|---|---|---|
| Unitarias | JSON, validación, conversiones, WAV bit-exacto | `tests/tests.cpp` (170 checks) |
| Integración | Dispatcher (permisos/dry-run/batch/undo), persistencia, render, MCP en proceso | Idem |
| Subprocess | MCP stdio, serve JSONL, CLI render, info con dispositivos reales | `build/verify_subprocess.py` |
| Aceptación §21 | Agente: vacío→producción→guardar→recargar→mismo render | tests + `examples/agents.py` |
| Hardware | WASAPI play/stop en dispositivo real | verificado (Realtek 48k); escucha subjetiva fuera de alcance automático |
| Plugins | Fixture propio CLAP; objetivo: batería de terceros (§PLUGIN) | Fixture ✅ / terceros ⏳ |
| Usuarios | Onboarding con noveles, tareas cronometradas | Pendiente (Fase UI/Learning) |

## 2. Reglas duras

1. Ninguna función se declara hecha sin prueba ejecutada y resultado
   archivado (formato de `docs/VALIDATION.md`).
2. Las pruebas comprueban **resultados** (peak del WAV releído, estado
   recargado, parámetro persistido), no solo códigos de éxito.
3. Errores honestos se prueban también: sin dispositivo → TRANSPORT_ERROR;
   plugin inválido → IO_ERROR con causa; formato futuro → UNSUPPORTED.
4. Toda migración de formato lleva fixture de la versión anterior.
5. Toda herramienta nueva entra en la **prueba de paridad**: invocable por
   MCP y por API con el mismo resultado (§AI_API_SPEC).
6. Regresión: la suite completa corre en cada cambio de núcleo; CI en
   cuanto exista git (hoy no hay repositorio: deuda de auditoría nº1).

## 3. Estrategia por subsistema (objetivo)

- **Audio**: medición de latencia/roundtrip, estrés CPU con proyectos
  grandes, xruns logueados; render determinista byte-comparable.
- **Plugins**: proceso aislado ⇒ matar el plugin a media reproducción no
  debe tumbar el DAW ni perder el proyecto (test de caos).
- **Persistencia**: matar el proceso a mitad de guardado ⇒ se lee la
  versión anterior o el journal, nunca basura.
- **GUI/Learning**: pruebas de tutoriales con usuarios noveles (n≥5) y
  checklist de accesibilidad/teclado.
- **Agentes**: cada agente de ejemplo corre en CI contra el binario y
  verifica su salida (peak, notas, informe) como ya hace `agents.py`.

## 4. Deuda de testing detectada en auditoría

Sin CI; scripts de verificación manuales en `build/`; `daw_tests.exe` usa
harness propio (suficiente hoy, revisable); sin fuzzing del parser JSON ni
del loader de plugins (necesario antes de cargar DLLs de terceros: el
escaneo actual instancia el plugin en proceso — riesgo aceptado solo con
fixtures propios hasta tener aislamiento).
