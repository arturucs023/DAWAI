"""Cliente Python oficial del AI-Native DAW (SDK v1 + Fase 2B.2).

Dos modos:

* ``DawClient``: habla con ``daw.exe serve`` (API JSONL local) o con el puente
  de extension (named pipe + token). Modo standalone historico.
* ``SharedSessionClient``: cliente del daemon compartido ``dawai-core`` por
  named pipe autenticado (protocolo v1 + capabilities 2B.2). Permite adjuntar
  una sesion existente, ejecutar comandos/lotes con ``expectedRevision`` y
  ``opId``, consultar snapshots/telemetria, consumir eventos y reconectar sin
  cerrar el proyecto.

Ningun cliente toca el modelo del proyecto directamente: todo pasa por el
servidor (Dispatcher/daemon), que deriva actor y permisos.
"""
import json
import os
import pathlib
import queue
import struct
import subprocess
import threading
import time


class DawError(RuntimeError):
    def __init__(self, code, message, field=None, retryable=False, details=None,
                 revision=None, event_seq=None, idempotent_replay=False):
        super().__init__(f"{code}: {message}")
        self.code = code
        self.message = message
        self.field = field
        self.retryable = retryable
        self.details = details
        self.revision = revision
        self.event_seq = event_seq
        self.idempotent_replay = idempotent_replay


def _read_file_text(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return f.read().strip()
    except OSError as e:
        raise DawError("IO_ERROR", f"no se pudo leer {path}: {e}")


def _write_file_text(path, value):
    p = pathlib.Path(path)
    try:
        if p.parent and str(p.parent) not in ("", "."):
            p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(str(value).strip() + "\n", encoding="utf-8")
    except OSError as e:
        raise DawError("IO_ERROR", f"no se pudo escribir {path}: {e}")


def _pipe_path(name):
    name = str(name)
    if name.startswith("\\\\.\\pipe\\") or name.startswith("//./pipe/"):
        return name
    return "\\\\.\\pipe\\" + name


_PEEK = None


def _peek_pipe_bytes(fh):
    """Devuelve bytes disponibles en el named pipe sin bloquear (Windows)."""
    global _PEEK
    if os.name != "nt":
        return None
    if _PEEK is None:
        import ctypes
        from ctypes import wintypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        fn = k32.PeekNamedPipe
        fn.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
                       ctypes.c_void_p, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
        fn.restype = wintypes.BOOL
        _PEEK = fn
    try:
        import ctypes
        import msvcrt
        from ctypes import wintypes
        handle = msvcrt.get_osfhandle(fh.fileno())
        avail = wintypes.DWORD(0)
        ok = _PEEK(handle, None, 0, None, avail, None)
        if not ok:
            return None
        return int(avail.value)
    except Exception:
        return None


class _PipeFraming:
    """Framing length-prefixed (4 bytes LE + JSON UTF-8) sobre named pipe."""

    MAX_FRAME = 8 * 1024 * 1024

    def __init__(self):
        self._fh = None
        self._lock = threading.Lock()
        self._next_id = 0

    def _open_pipe(self, pipe_name):
        path = _pipe_path(pipe_name)
        try:
            self._fh = open(path, "r+b", buffering=0)
        except OSError as e:
            raise DawError("TRANSPORT_ERROR", f"no se pudo abrir el named pipe {path}: {e}")

    def _close_pipe(self):
        fh = self._fh
        self._fh = None
        if fh is not None:
            try:
                fh.close()
            except OSError:
                pass

    def _read_exact(self, n):
        data = b""
        while len(data) < n:
            try:
                chunk = self._fh.read(n - len(data))
            except OSError as e:
                raise DawError("TRANSPORT_ERROR", f"lectura IPC fallo: {e}")
            if not chunk:
                raise DawError("TRANSPORT_ERROR", "conexion IPC cerrada")
            data += chunk
        return data

    def _read_frame(self):
        header = self._read_exact(4)
        (size,) = struct.unpack("<I", header)
        if size == 0 or size > self.MAX_FRAME:
            raise DawError("PROTOCOL_ERROR", f"tamano de frame invalido: {size}")
        payload = self._read_exact(size)
        try:
            return json.loads(payload.decode("utf-8"))
        except Exception as e:
            raise DawError("PROTOCOL_ERROR", f"JSON invalido del daemon: {e}")

    def _write_frame(self, obj):
        payload = json.dumps(obj, separators=(",", ":")).encode("utf-8")
        if len(payload) > self.MAX_FRAME:
            raise DawError("FRAME_TOO_LARGE", "frame excede el limite de 8 MiB")
        frame = struct.pack("<I", len(payload)) + payload
        try:
            off = 0
            while off < len(frame):
                written = self._fh.write(frame[off:])
                if written is None:
                    written = len(frame) - off
                if written <= 0:
                    raise OSError("escritura incompleta")
                off += written
        except OSError as e:
            raise DawError("TRANSPORT_ERROR", f"escritura IPC fallo: {e}")

    def _next(self):
        self._next_id += 1
        return self._next_id


class SharedSessionClient(_PipeFraming):
    """Cliente de una sesion compartida en ``dawai-core`` (proceso o servicio).

    Ejemplo::

        c = SharedSessionClient(pipe_name="dawai-core", token_file="daemon.token",
                                session_id="ses_...", session_token_file="session.token",
                                resume_token_file="resume.token")
        c.connect_and_attach()
        c.call("track.create", {"kind": "midi", "name": "Piano"},
               expected_revision=c.revision, op_id="op-1")
        print(c.snapshot()["project"]["name"])
        c.reconnect()      # reanuda cliente logico con resumeToken del servidor
        c.disconnect()     # NO cierra la sesion; el proyecto sigue en el daemon
    """

    def __init__(self, pipe_name="dawai-core", daemon_token=None, token_file=None,
                 session_id=None, session_token=None, session_token_file=None,
                 resume_token=None, resume_token_file=None, label="python-sdk",
                 profile=None):
        super().__init__()
        self.pipe_name = pipe_name
        self.daemon_token = daemon_token
        self.token_file = token_file
        self.session_id = session_id
        self.session_token = session_token
        self.session_token_file = session_token_file
        self.resume_token = resume_token
        self.resume_token_file = resume_token_file
        self.label = label
        self.expected_profile = profile

        self.client_id = None
        self.connection_id = None
        self.actor = None
        self.profile = None
        self.permissions = []
        self.capabilities = []
        self.revision = 0
        self.event_seq = 0
        self.last_resumed = False
        self.connected = False
        self.attached = False
        self.last_response = None

    # ------------------------------------------------------------------ tokens
    def _resolve_daemon_token(self):
        if not self.daemon_token and self.token_file:
            self.daemon_token = _read_file_text(self.token_file)
        if not self.daemon_token:
            raise DawError("AUTH_FAILED", "falta daemon_token o token_file")
        return self.daemon_token

    def _resolve_session_token(self):
        if not self.session_token and self.session_token_file:
            self.session_token = _read_file_text(self.session_token_file)
        if not self.session_token:
            raise DawError("AUTH_FAILED", "falta session_token o session_token_file")
        return self.session_token

    def _resolve_resume_token(self):
        if not self.resume_token and self.resume_token_file:
            p = pathlib.Path(self.resume_token_file)
            if p.exists():
                try:
                    self.resume_token = p.read_text(encoding="utf-8").strip() or None
                except OSError:
                    self.resume_token = None
        return self.resume_token

    # --------------------------------------------------------------- transport
    def connect(self):
        """Abre el named pipe y realiza hello (autenticacion de transporte)."""
        token = self._resolve_daemon_token()
        self._open_pipe(self.pipe_name)
        try:
            self._next()
            self._write_frame({
                "type": "hello",
                "id": self._next_id,
                "protocol": 1,
                "token": token,
                "clientName": self.label,
            })
            resp = self._read_frame()
            if not resp.get("ok"):
                err = resp.get("error") or {}
                raise DawError(err.get("code", "AUTH_FAILED"),
                               err.get("message", "autenticacion fallida"))
            res = resp.get("result") or {}
            self.connection_id = res.get("connectionId") or res.get("clientId")
            self.capabilities = list(res.get("capabilities") or [])
            self.daemon_version = res.get("daemonVersion")
            self.connected = True
            self.attached = False
            return self
        except Exception:
            self._close_pipe()
            self.connected = False
            raise

    def _apply_session_result(self, res):
        self.session_id = res.get("sessionId", self.session_id)
        if res.get("sessionToken"):
            self.session_token = res["sessionToken"]
            if self.session_token_file:
                _write_file_text(self.session_token_file, self.session_token)
        if res.get("resumeToken"):
            self.resume_token = res["resumeToken"]
            if self.resume_token_file:
                _write_file_text(self.resume_token_file, self.resume_token)
        self.connection_id = res.get("connectionId", self.connection_id)
        self.client_id = res.get("clientId", self.client_id)
        self.actor = res.get("actor", self.actor)
        self.profile = res.get("profile", self.profile)
        self.permissions = list(res.get("permissions") or self.permissions)
        self.last_resumed = bool(res.get("resumed", False))
        if isinstance(res.get("revision"), int):
            self.revision = res["revision"]
        if isinstance(res.get("eventSeq"), int):
            self.event_seq = res["eventSeq"]
        self.attached = True

    def create_session(self, name="Untitled Session", audio=False):
        """Crea una sesion nueva (perfil owner) y la adjunta a esta conexion."""
        if not self.connected:
            self.connect()
        self._next()
        self._write_frame({
            "type": "session.create",
            "id": self._next_id,
            "name": name,
            "audio": bool(audio),
        })
        resp = self._read_frame()
        if not resp.get("ok"):
            self._raise_resp_error(resp)
        self._apply_session_result(resp.get("result") or {})
        self.revision = resp.get("revision", self.revision)
        self.event_seq = resp.get("eventSeq", self.event_seq)
        return self.status()

    def attach(self, resume=True):
        """Adjunta la sesion existente; reanuda identidad logica si hay resumeToken."""
        if not self.connected:
            self.connect()
        sid = self.session_id
        stoken = self._resolve_session_token()
        if not sid:
            raise DawError("VALIDATION_MISSING_FIELD", "falta session_id")
        msg = {
            "type": "session.attach",
            "id": self._next(),
            "sessionId": sid,
            "sessionToken": stoken,
            "label": self.label,
        }
        if resume:
            rt = self._resolve_resume_token()
            if rt:
                msg["resumeToken"] = rt
        self._write_frame(msg)
        resp = self._read_frame()
        if not resp.get("ok"):
            self._raise_resp_error(resp)
        self._apply_session_result(resp.get("result") or {})
        if self.expected_profile and self.profile != self.expected_profile:
            raise DawError("AUTH_FAILED",
                           f"perfil de sesion '{self.profile}' no coincide con '{self.expected_profile}'")
        self.revision = resp.get("revision", self.revision)
        self.event_seq = resp.get("eventSeq", self.event_seq)
        return self

    def connect_and_attach(self, resume=True):
        self.connect()
        self.attach(resume=resume)
        return self

    # ------------------------------------------------------------ RPC interna
    def _raise_resp_error(self, resp):
        err = resp.get("error") or {}
        if not isinstance(err, dict):
            err = {}
        details = err.get("details")
        code = err.get("code", "UNKNOWN")
        message = err.get("message", "error sin codigo")
        raise DawError(code, message, field=err.get("field"),
                       retryable=bool(err.get("retryable", False)),
                       details=details, revision=resp.get("revision"),
                       event_seq=resp.get("eventSeq"),
                       idempotent_replay=bool(resp.get("idempotentReplay", False)))

    def _meta(self, msg_type, fields=None):
        if not self.connected:
            self.connect()
        msg = {"type": msg_type, "id": self._next()}
        if fields:
            msg.update(fields)
        self._write_frame(msg)
        resp = self._read_frame()
        self.last_response = resp
        if isinstance(resp.get("revision"), int):
            self.revision = max(self.revision, resp["revision"]) if self.attached else resp["revision"]
        if isinstance(resp.get("eventSeq"), int):
            self.event_seq = max(self.event_seq, resp["eventSeq"])
        if not resp.get("ok"):
            self._raise_resp_error(resp)
        return resp.get("result")

    def request(self, command, params=None, expected_revision=None, op_id=None, simulate=False):
        """Envia un comando y devuelve la respuesta completa (ok/error, revision...)."""
        if not self.connected:
            self.connect()
        if not self.attached:
            self.attach()
        msg = {
            "type": "request",
            "id": self._next(),
            "sessionId": self.session_id,
            "command": command,
            "params": params or {},
        }
        if expected_revision is not None:
            msg["expectedRevision"] = int(expected_revision)
        if op_id:
            msg["opId"] = str(op_id)
        if simulate:
            msg["simulate"] = True
        self._write_frame(msg)
        resp = self._read_frame()
        self.last_response = resp
        if isinstance(resp.get("revision"), int):
            self.revision = resp["revision"]
        if isinstance(resp.get("eventSeq"), int):
            self.event_seq = resp["eventSeq"]
        return resp

    def call(self, command, params=None, expected_revision=None, op_id=None, simulate=False):
        resp = self.request(command, params, expected_revision=expected_revision,
                            op_id=op_id, simulate=simulate)
        if not resp.get("ok"):
            self._raise_resp_error(resp)
        return resp.get("result")

    def call_batch(self, commands, expected_revision=None, op_id=None, simulate=False):
        """Ejecuta una lista de comandos como system.batch atomico.

        ``commands``: [{"command": "...", "params": {...}}, ...]
        """
        return self.call("system.batch", {"commands": list(commands)},
                         expected_revision=expected_revision, op_id=op_id, simulate=simulate)

    # -------------------------------------------------------------- lecturas
    def project(self):
        return self.call("project.get")

    def tracks(self):
        return self.call("track.list")

    def snapshot_page(self, track_offset=0, track_limit=0):
        return self._meta("session.snapshot", {"trackOffset": int(track_offset), "trackLimit": int(track_limit)})

    def snapshot(self, max_retries=3):
        """Snapshot coherente (revision + eventSeq) con paginacion y reintento."""
        last_err = None
        for _ in range(max(1, max_retries)):
            offset = 0
            rev = state_version = event_seq = None
            project_meta = {}
            tracks = []
            retry = False
            pages = 0
            while True:
                page = self.snapshot_page(offset, 0)
                r = page.get("revision")
                sv = page.get("stateVersion")
                es = page.get("eventSeq")
                if rev is None:
                    rev, state_version, event_seq = r, sv, es
                elif r != rev or es != event_seq:
                    retry = True
                    break
                proj = page.get("project") or {}
                if not project_meta:
                    project_meta = {k: v for k, v in proj.items() if k != "tracks"}
                tracks.extend(proj.get("tracks") or [])
                if page.get("complete"):
                    break
                nxt = page.get("nextTrackOffset")
                if not isinstance(nxt, int) or nxt <= offset:
                    raise DawError("PROTOCOL_ERROR", "paginacion de snapshot invalida")
                offset = nxt
                pages += 1
                if pages > 512:
                    raise DawError("PROTOCOL_ERROR", "demasiadas paginas de snapshot")
            if retry:
                last_err = "RESYNC_RETRY"
                continue
            project_meta["tracks"] = tracks
            return {
                "sessionId": self.session_id,
                "revision": rev,
                "stateVersion": state_version,
                "eventSeq": event_seq,
                "project": project_meta,
            }
        raise DawError("RESYNC_RETRY",
                       f"la sesion cambio durante todas las paginas del snapshot ({last_err})")

    def session_info(self):
        return self._meta("session.info")

    def telemetry(self):
        return self._meta("telemetry.get")

    def grant_path(self, path, ttl_seconds=0):
        return self._meta("session.grant_path", {"path": str(path), "ttlSeconds": int(ttl_seconds)})

    def revoke_path(self, grant_id):
        return self._meta("session.revoke_path", {"grantId": str(grant_id)})

    def list_grants(self):
        return self._meta("session.list_grants")

    def issue_token(self, profile, label=""):
        return self._meta("session.issue_token", {"profile": str(profile), "label": str(label)})

    def list_sessions(self, session_tokens=None):
        tokens = list(session_tokens or [])
        if self.session_token and self.session_token not in tokens:
            tokens.append(self.session_token)
        return self._meta("session.list", {"tokens": tokens})

    def clients(self):
        """Presencia de clientes logicos de la sesion (Fase 2B.3).

        Metadatos declarados (label/profile) y conexiones activas; el actor y
        clientId son emitidos por el servidor. No es una prueba de identidad.
        """
        return self._meta("session.clients")

    def poll_events(self, since_seq=None, limit=100):
        if since_seq is None:
            since_seq = self.event_seq
        return self._meta("events.poll", {"sinceSeq": int(since_seq), "limit": int(limit)})

    def status(self):
        res = {
            "connected": self.connected,
            "attached": self.attached,
            "sessionId": self.session_id,
            "clientId": self.client_id,
            "connectionId": self.connection_id,
            "actor": self.actor,
            "profile": self.profile,
            "permissions": list(self.permissions),
            "capabilities": list(self.capabilities),
            "revision": self.revision,
            "eventSeq": self.event_seq,
            "resumed": self.last_resumed,
        }
        if self.connected and self.attached:
            try:
                res["session"] = self.session_info()
            except DawError:
                pass
            try:
                res["telemetry"] = self.telemetry()
            except DawError:
                pass
        return res

    # ----------------------------------------------------- ciclo de vida
    def detach(self):
        """Desadjunta la conexion sin cerrar la sesion en el daemon."""
        res = None
        if self.connected and self.attached:
            res = self._meta("session.detach")
        self.attached = False
        self._close_pipe()
        self.connected = False
        return res

    def close_session(self):
        """Cierra la sesion en el daemon (requiere owner). Destructivo."""
        res = self._meta("session.close")
        self.attached = False
        self.session_id = None
        self.session_token = None
        self.resume_token = None
        self._close_pipe()
        self.connected = False
        return res

    def disconnect(self):
        """Cierra solo la conexion local; la sesion y el proyecto siguen vivos."""
        self._close_pipe()
        self.connected = False
        self.attached = False

    def close(self):
        # Cierre seguro por defecto: nunca cierra la sesion compartida.
        self.disconnect()

    def reconnect(self):
        """Reconecta y reanuda la identidad logica (mismo clientId/actor).

        No reenvia ninguna peticion pendiente: un fallo de transporte en una
        mutacion debe tratarse como resultado incierto (OUTCOME_UNKNOWN).
        """
        expected_client = self.client_id
        saved_resume = self.resume_token
        self._close_pipe()
        self.connected = False
        self.attached = False
        self.connect()
        # Tras reconectar, el resumeToken del servidor es la prueba de identidad.
        if saved_resume:
            self.resume_token = saved_resume
        self.attach(resume=True)
        if expected_client and self.client_id != expected_client:
            raise DawError("IDENTITY_MISMATCH",
                           f"la identidad logica cambio tras reconectar: {expected_client} -> {self.client_id}")
        return self.status()

    def __enter__(self):
        return self.connect_and_attach()

    def __exit__(self, exc_type, exc, tb):
        self.disconnect()
        return False


class SessionEventStream(_PipeFraming):
    """Suscripcion push (segundo named pipe dedicado) a una sesion compartida.

    Uso::

        stream = SessionEventStream(c.pipe_name, c.daemon_token, c.session_id,
                                    c.session_token, c.resume_token, since_seq=c.event_seq)
        stream.start()
        ev = stream.get(timeout=2.0)   # evento JSON o None
        stream.stop()
    """

    def __init__(self, pipe_name, daemon_token, session_id, session_token,
                 resume_token=None, label="python-sdk-events", since_seq=0,
                 topics=None, client_name=None):
        super().__init__()
        self.pipe_name = pipe_name
        self.daemon_token = daemon_token
        self.session_id = session_id
        self.session_token = session_token
        self.resume_token = resume_token
        self.label = label
        self.since_seq = int(since_seq)
        self.topics = list(topics) if topics is not None else ["*"]
        self.subscription_id = None
        self.ack_event_seq = 0
        self.gap = None
        self.closed = False
        self._q = queue.Queue()
        self._thread = None
        self._stop = threading.Event()

    def start(self):
        self._open_pipe(self.pipe_name)
        try:
            hello = {"type": "hello", "id": self._next(), "protocol": 1,
                     "token": self.daemon_token, "clientName": self.label}
            self._write_frame(hello)
            resp = self._read_frame()
            if not resp.get("ok"):
                self._raise_resp_error(resp)
            att = {"type": "session.attach", "id": self._next(),
                   "sessionId": self.session_id, "sessionToken": self.session_token,
                   "label": self.label}
            if self.resume_token:
                att["resumeToken"] = self.resume_token
            self._write_frame(att)
            resp = self._read_frame()
            if not resp.get("ok"):
                self._raise_resp_error(resp)
            res = resp.get("result") or {}
            if res.get("resumeToken"):
                self.resume_token = res["resumeToken"]
            sub = {"type": "events.subscribe", "id": self._next(),
                   "sinceSeq": self.since_seq, "topics": self.topics}
            self._write_frame(sub)
            resp = self._read_frame()
            if not resp.get("ok"):
                self._raise_resp_error(resp)
            subres = resp.get("result") or {}
            if subres.get("resyncRequired"):
                reason = subres.get("reason", "EVENTS_EVICTED")
                self._close_pipe()
                raise DawError("RESYNC_REQUIRED",
                               f"historia de eventos incompleta ({reason}); snapshot/resync requerido")
            self.subscription_id = subres.get("subscriptionId")
            self.ack_event_seq = subres.get("eventSeq", self.since_seq)
            self._stop.clear()
            self._thread = threading.Thread(target=self._reader, name="dawai-events", daemon=True)
            self._thread.start()
            return self
        except Exception:
            self._close_pipe()
            self.closed = True
            raise

    def _wait_readable(self, timeout_ms):
        """Espera hasta timeout_ms a que haya bytes disponibles sin bloquear."""
        if os.name != "nt":
            time.sleep(timeout_ms / 1000.0)
            return True
        deadline = time.monotonic() + timeout_ms / 1000.0
        while not self._stop.is_set():
            fh = self._fh
            if fh is None:
                return False
            n = _peek_pipe_bytes(fh)
            if n is None:
                return False  # pipe cerrado/roto
            if n > 0:
                return True
            if time.monotonic() >= deadline:
                return False
            time.sleep(0.01)
        return False

    def _reader(self):
        try:
            while not self._stop.is_set():
                if not self._wait_readable(50):
                    if self._stop.is_set():
                        break
                    # timeout o pipe cerrado: si el pipe sigue vivo seguimos
                    if self._fh is not None and _peek_pipe_bytes(self._fh) is not None:
                        continue
                    if not self._stop.is_set():
                        raise DawError("TRANSPORT_ERROR", "stream de eventos cerrado")
                    break
                if self._fh is None:
                    break
                msg = self._read_frame()
                mtype = msg.get("type")
                if mtype == "event":
                    self._q.put(msg.get("event"))
                elif mtype == "event.gap":
                    self.gap = msg
                    self._q.put({"type": "event.gap", **{k: v for k, v in msg.items() if k != "type"}})
                    break
                elif mtype == "event.session_closed":
                    self._q.put({"type": "event.session_closed", "sessionId": msg.get("sessionId")})
                    break
        except DawError as e:
            if not self._stop.is_set():
                self.gap = {"type": "event.stream_closed", "code": e.code, "message": e.message}
                self._q.put(self.gap)
        finally:
            self.closed = True

    def get(self, timeout=None):
        """Devuelve el siguiente evento/aviso o None si expira el timeout."""
        try:
            return self._q.get(timeout=timeout)
        except queue.Empty:
            return None

    def get_event(self, timeout=None):
        """Como get(), pero devuelve solo eventos (relanza en gap/cierre)."""
        deadline = None if timeout is None else time.monotonic() + timeout
        while True:
            wait = None if deadline is None else max(0.0, deadline - time.monotonic())
            item = self.get(timeout=wait)
            if item is None:
                return None
            t = item.get("type") if isinstance(item, dict) else None
            if t == "event.gap":
                raise DawError("RESYNC_REQUIRED", "eventos eviccionados; resync requerido")
            if t == "event.session_closed":
                raise DawError("SESSION_CLOSED", "la sesion fue cerrada")
            if t == "event.stream_closed":
                raise DawError(item.get("code", "TRANSPORT_ERROR"), item.get("message", "stream cerrado"))
            return item

    def stop(self):
        self._stop.set()
        t = self._thread
        if t is not None and t.is_alive() and t is not threading.current_thread():
            t.join(timeout=2.0)
        self._thread = None
        self._close_pipe()
        self.closed = True

    def __enter__(self):
        return self.start()

    def __exit__(self, exc_type, exc, tb):
        self.stop()
        return False


class DawClient:
    """Cliente standalone historico (``daw serve`` o puente de extension)."""

    def __init__(self, exe=None, permissions=("read", "edit", "export", "file"),
                 actor="script", allow_dirs=(), cwd=None, bridge_pipe=None, bridge_token=None,
                 bridge_port=None):
        self._sock = None
        self._bridge = None
        self._shared = None
        self._struct = struct
        if bridge_port:
            # El antiguo puente TCP loopback sin autenticacion fue retirado en Fase 2B.1.
            raise DawError("UNSUPPORTED", "bridge_port TCP fue retirado; usa bridge_pipe y bridge_token")
        if bridge_pipe:
            # Puente local autenticado (named pipe + token de extension).
            if not bridge_token:
                raise DawError("AUTH_FAILED", "bridge_token requerido para el named pipe")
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
        header = self._read_bridge_exact(4)
        if len(header) != 4:
            raise DawError("TRANSPORT_ERROR", "puente local cerrado")
        (size,) = self._struct.unpack("<I", header)
        if size == 0 or size > 8 * 1024 * 1024:
            raise DawError("PROTOCOL_ERROR", "tamano de frame invalido en puente local")
        payload = self._read_bridge_exact(size)
        if len(payload) != size:
            raise DawError("TRANSPORT_ERROR", "frame incompleto del puente local")
        return json.loads(payload.decode("utf-8"))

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
            raise DawError(err.get("code", "UNKNOWN"), err.get("message", "error sin codigo"),
                           field=err.get("field"), retryable=bool(err.get("retryable", False)),
                           details=err.get("details"), revision=resp.get("revision"),
                           event_seq=resp.get("eventSeq"))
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
    for cand in (here.parent.parent.parent / "build" / "core-release" / "Release" / "daw.exe",
                 here.parent.parent.parent / "build" / "qt-release" / "Release" / "daw.exe",
                 here.parent.parent.parent / "build" / "daw.exe",
                 here.parent.parent / "build" / "daw.exe",
                 here.parent / "daw.exe"):
        if cand.exists():
            return str(cand)
    return "daw.exe"
