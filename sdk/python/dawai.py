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
                 actor="script", allow_dirs=(), cwd=None, bridge_port=None):
        self._sock = None
        if bridge_port:
            # Modo puente: conectado al dispatcher anfitrión (extensiones).
            self._sock = socket.create_connection(("127.0.0.1", int(bridge_port)), timeout=30)
            self._rfile = self._sock.makefile("r", encoding="utf-8")
            self._wfile = self._sock.makefile("w", encoding="utf-8")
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
        if self._sock is not None:
            self._wfile.write(json.dumps(env) + "\n")
            self._wfile.flush()
            line = self._rfile.readline()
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
            if self._sock is not None:
                self._wfile.close()
                self._sock.close()
                return
            self.proc.stdin.close()
            self.proc.wait(timeout=10)
        except Exception:
            try:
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
