# SDK de DAWAI (API v1)

Todo el control pasa por el **dispatcher** (las mismas operaciones que la
GUI y MCP): validación, permisos, historial, bitácora y transacciones se
aplican igual a scripts, agentes y extensiones. No hay accesos directos.

## Scripting (`daw script`)

```powershell
python sdk\python\runner.py mi_script.py --allow read,edit,export,file
# o, con el ejecutable:
daw.exe script mi_script.py --allow read,edit
```

El script recibe `daw` (un `dawai.DawClient`) y puede hacer
`daw.call("track.create", {...})`. Los permisos los impone el proceso
`daw serve` hijo (`--allow`): el script no puede concederse más permisos
que los que le dio quien lo lanzó. Walker mínimo: ver `sdk/python/dawai.py`.

## Extensiones

Una extensión es una carpeta con un manifiesto `extension.json` y un
punto de entrada Python:

```json
{
  "id": "mi.extension", "name": "Mi extension", "version": "1.0.0",
  "apiVersion": 1, "entry": "entry.py",
  "permissions": ["read", "edit"],
  "description": "..."
}
```

Ciclo de vida por comandos del dispatcher:

| Comando | Qué hace |
|---|---|
| `extensions.load {path}` | Valida manifiesto y `apiVersion == 1`; registra la extensión (permisos declarados) |
| `extensions.list` / `extensions.info` | Consulta el registro de la sesión |
| `extensions.call {extensionId, action, params}` | Ejecuta `handle(action, params, daw)` en un proceso Python aislado con los permisos del manifiesto ∩ los del llamante (timeout 30 s) |
| `extensions.unload {extensionId}` | La retira del registro |

El punto de entrada define `def handle(action, params, daw): ...` y solo
puede tocar el proyecto a través de `daw.call(...)` (ejemplos completos en
`examples/extensions/`).

**Seguridad (honesto):** los permisos acotan las *operaciones del DAW*
(servidor `serve --allow ...` + rutas permitidas del dispatcher). El código
Python de una extensión corre como proceso del usuario y podría tocar el
sistema operativo por su cuenta: un sandbox de SO completo (AppContainer/
Job Objects) es trabajo futuro y **no** se afirma aquí. No cargues
extensiones de fuentes en las que no confíes.

## Versionado

`HOST_API_VERSION = 1`. Un manifiesto con `apiVersion` distinto se rechaza
al cargar. Cambios incompatibles de protocolo subirán la versión mayor.
