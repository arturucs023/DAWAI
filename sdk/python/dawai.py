"""Cliente Python oficial del AI-Native DAW (SDK v1).

Habla con `daw.exe serve` (API local JSONL): cada llamada pasa por el
dispatcher con sus validaciones, permisos, historial y bitácora. No hay
ningún acceso directo al modelo del proyecto.

Uso:
    from dawai import DawClient, DawError
    daw = DawClient(exe=r"C:\\ruta\\daw.exe", permissions=["read", "edit"], actor="mi-script")
    daw.call("track.create", {"kind": "midi", "name": "Bajo"})
"""
import json
import os
import pathlib
import socket
import subprocess


class DawError(RuntimeError):
    def __init__(self, code, message):
        super().__init__(f"{code}: {message}")
        self.code = code
        self.message = message


class DawClient:
    def __init__(self, exe=None, permissions=("read", "edit", "export", "file"),
                 actor="script", allow_dirs=(), cwd=None, bridge_pipe=None, bridge_token=None,
                 bridge_port=None):
        self._sock = None
        self._bridge = None
        if bridge_port:
            # El antiguo puente TCP loopback sin autenticacion fue retirado en Fase 2B.1.
            raise DawError("UNSUPPORTED", "bridge_port TCP fue retirado; usa bridge_pipe y bridge_token")
        if bridge_pipe:
            # Puente local autenticado (named pipe + token de extension).
            if not bridge_token:
                raise DawError("AUTH_FAILED", "bridge_token requerido para el named pipe")
            import struct  # local import; only bridge/extension mode needs framing
            self._struct = struct
            self._bridge = open(str(bridge_pipe), "r+b", buffering=0)
            self._write_bridge_frame({"auth": str(bridge_token)})
            reply = self._read_bridge_frame()
            if not isinstance(reply, dict) or not reply.get("ok"):
                raise DawError("AUTH_FAILED", "autenticacion del puente fallida")
            self.proc = None
            self.permissions = list(permissions)
            self.actor = actor
            self._next_id = 0
            return
        if exe is None:
            exe = os.environ.get("DAW_EXE") or "daw.exe"
        self.exe = str(exe)
        self.permissions = list(permissions)
        self.actor = actor
        args = [self.exe, "serve", "--no-audio", "--allow", ",".join(self.permissions)]
        for d in allow_dirs:
            args += ["--allow-dir", str(d)]
        self.proc = subprocess.Popen(
            args,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
            cwd=str(cwd) if cwd else None,
        )
        self._next_id = 0

    # Framing length-prefixed (4 bytes little-endian + JSON UTF-8) para el puente local.
    def _read_bridge_exact(self, n):
        data = b""
        while len(data) < n:
            chunk = self._bridge.read(n - len(data))
            if not chunk:
                break
            data += chunk
        return data

    def _read_bridge_frame(self):
        import json as _json
        header = self._read_bridge_exact(4)
        if len(header) != 4:
            raise DawError("TRANSPORT_ERROR", "puente local cerrado")
        (size,) = self._struct.unpack("<I", header)
        if size == 0 or size > 8 * 1024 * 1024:
            raise DawError("PROTOCOL_ERROR", "tamano de frame invalido en puente local")
        payload = self._read_bridge_exact(size)
        if len(payload) != size:
            raise DawError("TRANSPORT_ERROR", "frame incompleto del puente local")
        return _json.loads(payload.decode("utf-8"))

    def _write_bridge_frame(self, obj):
        payload = json.dumps(obj).encode("utf-8")
        self._bridge.write(self._struct.pack("<I", len(payload)) + payload)

    def call(self, command, params=None, confirm=False, simulate=False, permissions=None):
        self._next_id += 1
        env = {
            "id": self._next_id,
            "command": command,
            "params": params or {},
            "permissions": permissions or self.permissions,
            "confirm": confirm,
            "simulate": simulate,
            "actor": self.actor,
        }
        if self._bridge is not None:
            self._write_bridge_frame(env)
            resp = self._read_bridge_frame()
        else:
            self.proc.stdin.write(json.dumps(env) + "\n")
            self.proc.stdin.flush()
            line = self.proc.stdout.readline()
            if not line:
                raise DawError("TRANSPORT_ERROR", f"sin respuesta de {command}: daw serve termino")
            resp = json.loads(line)
        if not resp.get("ok"):
            err = resp.get("error") or {}
            raise DawError(err.get("code", "UNKNOWN"), err.get("message", "error sin codigo"))
        return resp.get("result")

    # Atajos de lectura frecuentes (todos pasan por call()).
    def project(self):
        return self.call("project.get")

    def tracks(self):
        return self.call("track.list")

    def close(self):
        try:
            if self._bridge is not None:
                self._bridge.close()
                self._bridge = None
                return
            if self.proc is not None:
                self.proc.stdin.close()
                self.proc.wait(timeout=10)
        except Exception:
            try:
                if self.proc is not None:
                    self.proc.kill()
            except Exception:
                pass


def find_daw_exe(explicit=None):
    """Localiza daw.exe: argumento, $DAW_EXE, junto a este SDK o en PATH."""
    if explicit:
        return explicit
    env = os.environ.get("DAW_EXE")
    if env:
        return env
    here = pathlib.Path(__file__).resolve()
    for cand in (here.parent.parent.parent / "build" / "daw.exe",
                 here.parent.parent / "build" / "daw.exe",
                 here.parent / "daw.exe"):
        if cand.exists():
            return str(cand)
    return "daw.exe"
