# MCP_SHARED_SESSION_GUIDE - `daw.exe mcp` sobre sesion compartida (Fase 2B.2)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado:** implementado en Fase 2B.2 (aprobada, commit `9624806`) y ampliado de forma aditiva en Fase 2B.3 (2026-12-17, pendiente de aprobacion): capability `clients.v1`/RPC `session.clients`, detalle `details.simulate` en eventos `command`, reenvio de eventos reales a Studio para Live Follow. **OpenCode CLI real v2.5.0 se probo end-to-end en 2B.3 en este entorno** usando la configuracion MCP local de la seccion 4: `opencode run --standalone --auto` llamo `session.status` y `track.create`, creo `"OpenCode Track"` y el cliente aparecio en `session.clients` con label `OpenCode Agent`/perfil `editor` (evidencia `phase2b3/opencode_e2e.{json,log}`). Es una prueba puntual de este entorno, no una certificacion de todos los proveedores/modelos; el servidor MCP conectado sigue hablando JSON-RPC 2.0 por stdio (initialize, tools/list, tools/call, ping, notifications/message).
- **Codigo:** `src/client/ConnectedMcpServer.{hpp,cpp}`, `src/main.cpp` (`runMcpConnected`), `src/ai/McpServer.{hpp,cpp}` (standalone), `src/core/Commands.cpp` (`allCommandSpecs`, `specToInputSchema`).

---

## 1. Dos modos explicitos

### Standalone (comportamiento historico, por defecto)

```powershell
daw.exe mcp --standalone --allow read,edit,export,file --allow-dir C:\proyectos
# o simplemente: daw.exe mcp [--allow ...] [--allow-dir ...]
```

- Crea un `Dispatcher` + `Project` local en el proceso MCP y un `WasapiEngine` local salvo `--no-audio`.
- Mismo catalogo de herramientas y esquemas que Fase 1/2; `actor` efectivo `mcp`; `confirm=false`; permisos solo los del proceso (`--allow`); las rutas requieren `--allow-dir`.
- **No** compartir proyecto con Studio/daemon: si se necesita sesion viva compartida usar `--connect`.

### Conectado al daemon (fachada, sin `Project` local)

```powershell
daw.exe mcp --connect `
  --pipe dawai-core `
  --token-file C:\temp\dawai\daemon.token `
  --session ses_... `
  --session-token-file C:\temp\dawai\session.token `
  --resume-token-file C:\temp\dawai\mcp.resume `
  --label agente-mcp `
  [--profile owner|editor|restricted]
```

- `--connect` es obligatorio para modo compartido; `--standalone` y `--connect` son excluyentes.
- `--token-file` por defecto `%LOCALAPPDATA%\DAWAI\daemon.token` si se omite.
- `--profile` es una comprobacion de seguridad tras `session.attach`: si el perfil real del token no coincide, el proceso sale con error claro (no eleva permisos).
- `--resume-token-file` permite conservar `clientId`/`actor` e idempotencia entre reinicios del proceso MCP; si el fichero no existe se adjunta como cliente nuevo.
- El proceso no crea `Dispatcher` ni `Project` local, no abre motor de audio y no lee/escribe `.daw.json` por su cuenta: todo pasa por la sesion del daemon.
- **stdout es exclusivamente JSON-RPC MCP** (una linea JSON por mensaje). Banners, errores de conexion y logs van a `stderr`.

## 2. Catalogo de herramientas

- Se conserva **el mismo catalogo y esquemas** que standalone: todas las `CommandSpec` de `allCommandSpecs()` con `inputSchema = specToInputSchema(spec)` y anotaciones `readOnlyHint`/`destructiveHint`.
- Se anaden tres herramientas meta de sesion compartida:
  - `session.status`: `{mode:"daemon", connected, sessionId, clientId, connectionId, actor, profile, permissions, capabilities, revision, eventSeq, resumed, session:{...}, telemetry:{...}}`.
  - `session.snapshot`: snapshot completo coherente `{sessionId, revision, stateVersion, eventSeq, project}` (paginado internamente, respeta 8 MiB).
  - `session.events`: `{sinceSeq?: int, limit?: int}` -> `{events:[...], nextSeq, lastSeq, firstAvailableSeq, resyncRequired}` (ChangeSets, eventos de sesion/permisos/errores).
- Cada `tools/call` de un comando real ejecuta `CoreClient::request` contra la sesion:
  - `arguments` se validan contra el esquema del comando en el `Dispatcher` del daemon (campos extra se rechazan).
  - `_simulate`/`simulate` en `params` de `tools/call` activa `simulate` (sin mutar/revision/ChangeSet).
  - `_expectedRevision` (entero) y `_opId` (texto) en `params` de `tools/call` permiten control optimista e idempotencia.
  - `permissions`, `actor` y `confirm` no existen como campos aceptados: el servidor usa el perfil del token de sesion y `confirm=false`.
- Resultado correcto: `{content:[{type:"text", text:"<JSON resultado>"}], isError:false, structuredContent:<resultado objeto>}`.
- Error: `{content:[{type:"text", text:"{\"code\",\"message\",\"field\"?,\"retryable\",\"revision\",\"eventSeq\",\"details\"?}"}], isError:true}`. Conflictos devuelven `STALE_REVISION` (con `field:"expectedRevision"`), destructivos `CONFIRMATION_REQUIRED`, permisos `PERMISSION_DENIED`.
- Si se pierde el daemon durante una mutacion: error `OUTCOME_UNKNOWN` (no hay reintento automatico). En la siguiente llamada `ensureConnected()` intenta reattach seguro con el `resumeToken` conservado; nunca crea otra sesion.

## 3. Notificaciones y eventos

Tras cada mensaje procesado, el servidor conectado consulta `events.poll` desde el ultimo `seq` notificado y emite `notifications/message` MCP (level `info`, `params.data` = JSON del evento) para ChangeSets y eventos relevantes (sesion/permisos/errores). Si el journal evicciono eventos (`resyncRequired`), emite una notificacion `warning` con `{"type":"resync_required","reason":"EVENTS_EVICTED","eventSeq":...}` y el agente debe pedir `session.snapshot` o `session.status` antes de seguir. Los eventos incluyen `actor`, `clientId`, `opId`, `command`, `seq`, `revision/previousRevision`, `topics` y `changeSet`.

## 4. Configuracion reproducible para OpenCode

Ejemplo de `opencode.json` (o `.opencode/opencode.json` en el proyecto) usando MCP local por stdio. Sustituir rutas absolutas y el `session id`; los tokens viven en ficheros privados, no en el JSON:

```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "dawai-core": {
      "type": "local",
      "enabled": true,
      "command": [
        "C:\\ruta\\DAW\\build\\core-release\\Release\\daw.exe",
        "mcp",
        "--connect",
        "--pipe", "dawai-core",
        "--token-file", "C:\\Users\\<usuario>\\AppData\\Local\\DAWAI\\daemon.token",
        "--session", "ses_XXXXXXXX",
        "--session-token-file", "C:\\Users\\<usuario>\\AppData\\Local\\DAWAI\\session.token",
        "--resume-token-file", "C:\\Users\\<usuario>\\AppData\\Local\\DAWAI\\mcp.resume",
        "--label", "opencode",
        "--profile", "editor"
      ]
    }
  }
}
```

Pasos reproducibles:

1. Arrancar `dawai-core` (o dejar que `dawai-studio --connect --create-session --auto-start-daemon ...` lo arranque).
2. Obtener un token de sesion con el perfil deseado (`dawai-client issue-token --profile editor --label opencode --token-out ...` desde el owner) y anotar `sessionId`.
3. Guardar `opencode.json` con las rutas reales; reiniciar OpenCode para que cargue el servidor MCP.
4. Probar manualmente el mismo comando fuera de OpenCode para aislar problemas:
   ```powershell
   '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}}' |
     daw.exe mcp --connect --pipe dawai-core --token-file ... --session ses_... --session-token-file ... --profile editor
   ```
   Debe responder una linea JSON-RPC y escribir solo logs en stderr.
5. En OpenCode, pedir primero la herramienta `session.status` para verificar conexion/perfil/revision y luego operar con herramientas reales (`track.create`, `midi.add_note`, `system.batch`, ...).

**Honestidad sobre pruebas:** el servidor MCP conectado se valido con procesos `daw.exe mcp --connect` reales y JSON-RPC real en `tst_shared_session`, `tests/python/test_shared_session.py`, `scripts/phase2b2_bench.py`, `scripts/phase2b2_studio_process_demo.py`, `scripts/phase2b2_musical_test.py`, `scripts/phase2b3_live_follow_demo.py` y `tests/python/test_live_follow_core.py`. En Fase 2B.3 se ejecuto tambien OpenCode CLI real v2.5.0 con un proveedor ya configurado en este entorno contra una sesion real (ver arriba y `phase2b3/opencode_e2e.{json,log}`). No se afirma que otros clientes/proveedores/modelos esten probados ni que OpenCode funcione sin credenciales; Live Follow es model-agnostic y solo observa clientes de la sesion.

## 5. Seguridad y limites

- Sin `--connect`, MCP usa el `Dispatcher` local y una copia propia del proyecto (no hay proyecto compartido).
- En conectado, el token de sesion define permisos; `--profile` solo verifica, no concede. Un perfil `restricted` solo lee; `editor` no puede cerrar sesion, emitir tokens, conceder rutas ni borrar pistas; `owner` tampoco puede ejecutar destructivos remotos (`CONFIRMATION_REQUIRED`) hasta 2B.9.
- El token de daemon no permite listar/gestionar otras sesiones ni cerrar las de otros clientes; `daemon.shutdown` con sesiones exige owner unico y sesion limpia.
- No hay archivo de log con tokens; stdout no debe contener mensajes humanos (solo JSON-RPC).
- Los agentes deben tratar `STALE_REVISION`, `OUTCOME_UNKNOWN` y `resync_required` como señales de reconciliacion (snapshot/estado), nunca reintentar a ciegas.

## 6. Presencia de clientes y Live Follow (Fase 2B.3)

- `session.clients` (control RPC, requiere sesion adjunta; capability `clients.v1`) devuelve los clientes logicos de la sesion con `clientId`, `actor`, `profile`, `label`, `connected`, `activeConnections`. El SDK Python expone `clients()`; `dawai-client`/MCP pueden consultarlo via `session.status`/snapshot o desde el SDK/API.
- La etiqueta (`label`) es un metadato declarado por el cliente; el servidor emite `actor/clientId/profile` y los permisos. Studio sanea/acota la etiqueta para mostrarla y no infiere si el cliente es una IA ni que proveedor/modelo usa.
- Los eventos `command` llevan `details.simulate` (y `expectedRevision`/`failedIndex` si aplica) para que Studio muestre simulacion/conflicto/error real sin falsos highlights. Los `changeset` no cambian.
- Un agente que quiera ser observable correctamente debe usar `--label` estable, conservar `resumeToken` (identidad logica), enviar `expectedRevision`/`opId` cuando corresponda y evitar reintentos ciegos tras `OUTCOME_UNKNOWN`; todo sigue igual que en 2B.2. No existe API para controlar la UI de Studio ni para detener agentes (2B.9).

---

## Actualizacion Fase 2B.6 (2026-12-19)

MCP expone `fxgrid.*` (tools/list) con los mismos permisos/errores estructurados que el resto; ejemplos: `fxgrid.create`, `fxgrid.add_node`, `fxgrid.load_preset`, `fxgrid.get_latency`, `fxgrid.get_levels`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
