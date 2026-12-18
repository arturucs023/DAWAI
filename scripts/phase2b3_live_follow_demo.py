#!/usr/bin/env python3
"""Fase 2B.3: demo real de 30 pasos de Live Agent Follow con procesos reales.

Procesos: dawai-core.exe (daemon), dawai-studio.exe (Qt/QML real, offscreen),
daw.exe mcp --connect (agente MCP autorizado) y SDK Python (segundo cliente).

Captura las evidencias de docs/qt6-migration/phase2b3/*.png solo despues de
confirmar el estado real via el arnes local de validacion de Studio
(--validation-control: acciones de presentacion equivalentes a la UI y captura
de ventana; no es un canal de producto). Verifica la convergencia de modelos
antes de cada captura y escribe demo_live_follow.json/.log.
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import SharedSessionClient  # noqa: E402


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("DAWAI_EXE_DIR")
    if env:
        return pathlib.Path(env)
    for rel in ("build/qt-release/Release", "build/core-release/Release"):
        p = ROOT / rel
        if (p / "dawai-studio.exe").exists() and (p / "dawai-core.exe").exists():
            return p
    return ROOT / "build" / "qt-release" / "Release"


def qt_env(exe_dir):
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    qt_root = pathlib.Path(os.environ.get("QT_ROOT", r"C:\Qt\6.12.1\msvc2022_64"))
    if (qt_root / "plugins").exists():
        env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
    parts = [str(exe_dir)]
    if (qt_root / "bin").exists():
        parts.append(str(qt_root / "bin"))
    if env.get("PATH"):
        parts.append(env["PATH"])
    env["PATH"] = ";".join(parts)
    return env


class McpProc:
    def __init__(self, daw_exe, args):
        self.p = subprocess.Popen([str(daw_exe)] + args, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.next_id = 0
        self.notifications = 0
        init = self.rpc("initialize", {"protocolVersion": "2025-03-26"})
        self.server_info = (init.get("result") or {}).get("serverInfo", {})
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
        self.p.stdin.flush()

    def rpc(self, method, params=None):
        self.next_id += 1
        msg = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        if params is not None:
            msg["params"] = params
        self.p.stdin.write(json.dumps(msg) + "\n")
        self.p.stdin.flush()
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("MCP termino sin responder")
            obj = json.loads(line)
            if obj.get("id") == self.next_id:
                return obj
            if obj.get("method") == "notifications/message":
                self.notifications += 1

    def tool(self, name, args=None, extra=None):
        params = {"name": name, "arguments": args or {}}
        if extra:
            params.update(extra)
        res = self.rpc("tools/call", params)["result"]
        text = (res.get("content") or [{}])[0].get("text", "")
        if res.get("isError"):
            try:
                payload = json.loads(text) if text.startswith("{") else {"error": text}
            except Exception:
                payload = {"error": text}
            return False, payload
        try:
            payload = res.get("structuredContent", json.loads(text) if text else None)
        except Exception:
            payload = text
        return True, payload

    def ok(self, name, args=None, extra=None):
        good, payload = self.tool(name, args, extra)
        if not good:
            raise RuntimeError(f"MCP {name} fallo: {payload}")
        return payload

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        try:
            self.p.wait(timeout=10)
        except Exception:
            self.p.kill()


class StudioHarness:
    def __init__(self, exe_dir, root, pipe, token_file, extra_args, env):
        self.control = root / ("control-" + os.urandom(3).hex() + ".json")
        self.ack = pathlib.Path(str(self.control) + ".ack")
        self.next_id = 0
        args = [str(exe_dir / "dawai-studio.exe")] + extra_args + [
            "--validation-control", str(self.control)]
        self.stderr_path = root / (self.control.stem + ".stderr.log")
        self.stdout_path = root / (self.control.stem + ".stdout.log")
        self._stdout = open(self.stdout_path, "w", encoding="utf-8")
        self._stderr = open(self.stderr_path, "w", encoding="utf-8")
        self.proc = subprocess.Popen(args, stdout=self._stdout, stderr=self._stderr, text=True, env=env)

    def command(self, payload, timeout=15.0):
        self.next_id += 1
        body = dict(payload)
        body["id"] = self.next_id
        if self.ack.exists():
            try:
                self.ack.unlink()
            except Exception:
                pass
        tmp = pathlib.Path(str(self.control) + ".tmp")
        tmp.write_text(json.dumps(body), encoding="utf-8")
        # En Windows el reemplazo atomico puede fallar si Studio esta abriendo
        # el fichero de control en ese instante; reintentar brevemente.
        for attempt in range(40):
            try:
                os.replace(tmp, self.control)
                break
            except PermissionError:
                if attempt == 39:
                    raise
                time.sleep(0.01)
        deadline = time.time() + timeout
        while time.time() < deadline:
            if self.proc.poll() is not None:
                raise RuntimeError(f"Studio termino prematuramente rc={self.proc.returncode}: "
                                   f"{self.stderr_path.read_text(errors='replace')[-1500:]}")
            if self.ack.exists():
                try:
                    obj = json.loads(self.ack.read_text(encoding="utf-8"))
                except Exception:
                    obj = None
                if obj and obj.get("id") == self.next_id:
                    if not obj.get("ok"):
                        raise RuntimeError(f"control fallo: {obj}")
                    return obj
            time.sleep(0.02)
        raise RuntimeError(f"timeout esperando ack de control action={payload.get('action')}")

    def state(self):
        return self.command({"action": "state"})

    def screenshot(self, path, settle_ms=140):
        path = pathlib.Path(path)
        if path.exists():
            path.unlink()
        self.command({"action": "screenshot", "path": str(path), "settleMs": int(settle_ms)}, timeout=20)
        deadline = time.time() + 5.0
        while time.time() < deadline:
            if path.exists() and path.stat().st_size > 1000:
                return path
            time.sleep(0.05)
        raise RuntimeError(f"captura no creada: {path}")

    def quit(self, timeout=15):
        try:
            self.command({"action": "quit"}, timeout=5)
        except Exception:
            pass
        try:
            rc = self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            rc = -9
        self._stdout.close()
        self._stderr.close()
        return rc

    def kill(self):
        if self.proc.poll() is None:
            self.proc.kill()
        try:
            self._stdout.close()
        except Exception:
            pass
        try:
            self._stderr.close()
        except Exception:
            pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(ROOT / "docs" / "qt6-migration" / "phase2b3"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    env = qt_env(exe_dir)
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b3-demo-"))
    pipe = "dawai-2b3-live-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume_token = root / "studio.resume"
    log_lines = []
    failures = []
    checks = [0]
    shots = {}
    summary = {"steps": [], "checks": 0, "failures": failures, "screenshots": shots, "totalSteps": 30}

    def log(msg):
        line = f"[2b3-demo] {msg}"
        print(line, flush=True)
        log_lines.append(line)

    def step(n, title):
        log(f"PASO {n:02d}/30: {title}")
        summary["steps"].append({"step": n, "title": title})

    def check(cond, msg):
        checks[0] += 1
        if not cond:
            failures.append(msg)
            log(f"  FALLO: {msg}")
        return bool(cond)

    def wait_state(harness, pred, desc, timeout=9.0):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            try:
                last = harness.state()
            except Exception as e:
                last = {"error": str(e)}
            if pred(last):
                return last
            time.sleep(0.08)
        raise AssertionError(f"timeout esperando {desc}; ultimo estado={json.dumps(last)[:1400]}")

    def highlight_of(state, entity_type, entity_id=None, kind=None):
        for h in state.get("highlights", []):
            if h.get("entityType") != entity_type:
                continue
            if entity_id is not None and int(h.get("entityId", -1)) != int(entity_id):
                continue
            if kind is not None and h.get("kind") != kind:
                continue
            return h
        return None

    def last_activity(state):
        acts = state.get("activity") or []
        return acts[-1] if acts else {}

    def save_shot(harness, name, settle=140):
        p = harness.screenshot(out_dir / name, settle)
        try:
            shots[name] = str(p.relative_to(ROOT))
        except Exception:
            shots[name] = str(p)
        log(f"  captura {name} ({p.stat().st_size} bytes)")
        return p

    def write_summary():
        summary["checks"] = checks[0]
        summary["failures"] = failures
        summary["ok"] = len(failures) == 0
        (out_dir / "demo_live_follow.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False),
                                                       encoding="utf-8")
        (out_dir / "demo_live_follow.log").write_text("\n".join(log_lines) + "\n", encoding="utf-8")

    daemon = None
    studio = None
    mcp = None
    sdk = None
    try:
        step(1, "Arrancar daemon dawai-core real con audio de sesion habilitado")
        daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                                   "--token-file", str(token_file), "--allow-dir", str(root)],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(250):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists(), "daemon token creado")
        check(daemon.poll() is None, "daemon vivo")

        step(2, "Arrancar dawai-studio.exe real y crear sesion compartida (Live Follow)")
        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "Live Follow Demo",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume_token),
            "--label", "DAWAI Studio"], env)
        st = wait_state(studio, lambda s: s.get("connectedMode") and s.get("sessionId", "").startswith("ses_")
                        and s.get("connectionState") == "connected", "Studio conectado con sesion", timeout=15)
        sid = st["sessionId"]
        log(f"  sesion {sid} · project='{st.get('projectName')}' rev={st.get('revision')} "
            f"audioReady={st.get('audioReady')} device='{st.get('deviceName')}'")
        check(st.get("connectionState") == "connected", "Studio conectado")
        check(st.get("audioReady") is True, "motor de audio de la sesion activo para reproduccion real")

        step(3, "Arrancar agente MCP autorizado (daw.exe mcp --connect)")
        mcp = McpProc(exe_dir / "daw.exe", [
            "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
            "--session", sid, "--session-token-file", str(session_token), "--label", "MCP Agent"])
        log(f"  MCP server={mcp.server_info}")
        tools = mcp.rpc("tools/list", {}).get("result", {}).get("tools", [])
        names = {t["name"] for t in tools}
        check({"track.create", "midi.add_note", "mixer.set_gain_db", "instrument.set_native",
               "transport.play", "project.save"} <= names, "catalogo MCP conectado presente")

        step(4, "Arrancar segundo cliente SDK/API real y verificar presencia")
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="SDK Agent")
        sdk.connect_and_attach()
        sdk_actor = sdk.actor
        sdk_clients = sdk.clients().get("clients", [])
        log(f"  SDK actor={sdk_actor} clientId={sdk.client_id} clientes={len(sdk_clients)}")
        check(len(sdk_clients) >= 2, "session.clients lista varios clientes")
        st = wait_state(studio, lambda s: any(c.get("label") == "MCP Agent" for c in s.get("clients", [])) and
                        any(c.get("label") == "SDK Agent" for c in s.get("clients", [])),
                        "presencia de ambos clientes externos en Studio", timeout=12)
        mcp_actor = next(c["actor"] for c in st["clients"] if c.get("label") == "MCP Agent")
        check(any(c.get("label") == "SDK Agent" and c.get("actor") == sdk_actor for c in st["clients"]),
              "actor del SDK coincide con session.clients")
        local_clients = [c for c in st["clients"] if c.get("isLocal")]
        check(len(local_clients) == 1 and local_clients[0].get("label") == "DAWAI Studio",
              "Studio local distinguido de clientes externos")
        studio.command({"action": "follow_client", "actor": mcp_actor})
        wait_state(studio, lambda s: s.get("selectedClientActor") == mcp_actor, "seguir a MCP Agent")

        step(5, "MCP crea pista 'Piano Agente'; Studio la muestra y resalta en Arrangement")
        tr = mcp.ok("track.create", {"kind": "midi", "name": "Piano Agente"})
        tid = tr["id"]
        st = wait_state(studio, lambda s: s.get("trackCount") == 1 and s.get("selectedTrackId") == tid and
                        s.get("activeEditor") == "arrangement" and
                        highlight_of(s, "track", tid, "created") is not None,
                        "pista creada seguida en Arrangement")
        check(st.get("trackCount") == 1 and st.get("selectedTrackId") == tid, "modelo Studio actualizado con pista")
        check(highlight_of(st, "track", tid, "created") is not None, "highlight Created de pista")
        check(last_activity(st).get("description", "").startswith("Pista "), "actividad real de creacion de pista")
        save_shot(studio, "live_follow_track_created.png")

        step(6, "MCP asigna instrumento dawai.piano (Grand); Studio muestra contexto Device Rack")
        mcp.ok("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.piano", "preset": "Grand"})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "device_rack" and
                        (s.get("selectedTrack") or {}).get("instrumentLabel") == "Grand",
                        "contexto Device Rack con instrumento")
        check(highlight_of(st, "instrument", tid) is not None, "highlight de instrumento")

        step(7, "MCP crea clip MIDI 'Piano 01' en la pista")
        clip = mcp.ok("midi.create_clip", {"trackId": tid, "name": "Piano 01", "startTick": 0, "lengthTicks": 7680})
        cid = clip["id"]
        st = wait_state(studio, lambda s: s.get("clipCount") == 1 and s.get("selectedClipId") == cid,
                        "clip creado seleccionado por seguimiento")
        check(highlight_of(st, "clip", cid, "created") is not None, "highlight Created de clip")

        step(8, "MCP crea 5 notas; Studio cambia a Piano Roll y muestra MIDI real")
        cmds = [{"command": "midi.add_note",
                 "params": {"trackId": tid, "clipId": cid, "pitch": p, "startTick": i * 240,
                            "lengthTicks": 220, "velocity": 78 + i * 7}}
                for i, p in enumerate([60, 64, 67, 72, 76])]
        mcp.ok("system.batch", {"commands": cmds}, extra={"_opId": "mcp-first-5-notes"})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "piano_roll" and
                        s.get("selectedClipId") == cid and s.get("noteCount") == 5 and
                        highlight_of(s, "notes", cid) is not None,
                        "Piano Roll con 5 notas aplicadas")
        check(st.get("noteCount") == 5, "modelo de notas actualizado (5)")
        hl = highlight_of(st, "notes", cid)
        check(hl is not None and "5 notas creadas" in hl.get("description", ""), "highlight agrupado de notas")
        check((st.get("selectedClip") or {}).get("noteCount") == 5, "clip con noteCount actualizado")
        save_shot(studio, "live_follow_midi_notes.png", settle=170)

        step(9, "MCP ejecuta lote atomico de 200 notas; Studio agrupa y resalta sin animar por nota")
        cmds = [{"command": "midi.add_note",
                 "params": {"trackId": tid, "clipId": cid, "pitch": 48 + (i % 36),
                            "startTick": i * 30, "lengthTicks": 26, "velocity": 70 + (i % 50)}}
                for i in range(200)]
        mcp.ok("system.batch", {"commands": cmds}, extra={"_opId": "mcp-batch-200-notes"})
        st = wait_state(studio, lambda s: s.get("noteCount") == 205 and
                        "200 notas creadas" in last_activity(s).get("description", ""),
                        "lote de 200 notas aplicado y agrupado")
        la = last_activity(st)
        check(la.get("batch") is True and la.get("batchItems") == 200, "actividad conserva identidad de lote x200")
        check(la.get("mergedEvents") == 1, "lote es una sola transaccion de actividad")
        hls = [h for h in st.get("highlights", []) if h.get("entityType") == "notes"]
        check(any("200 notas creadas" in h.get("description", "") for h in hls), "highlight agregado 200 notas")
        check(len(st.get("highlights", [])) <= 6, "highlights acotados (sin 200 entradas por nota)")
        save_shot(studio, "live_follow_batch_highlight.png", settle=180)
        summary["batch200"] = {"description": la.get("description"), "batchItems": la.get("batchItems"),
                               "highlights": len(st.get("highlights", [])),
                               "navigationApplied": st.get("navigationApplied")}

        step(10, "MCP edita 24 notas rapidamente; agrupacion por ventana temporal sin 24 grupos")
        snap = mcp.ok("session.snapshot", {})
        note_ids = [n["id"] for n in snap["project"]["tracks"][0]["midiClips"][0]["notes"][:24]]
        for i, nid in enumerate(note_ids):
            mcp.ok("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": nid, "velocity": 40 + (i % 80)})
        st = wait_state(studio, lambda s: "notas modificadas" in last_activity(s).get("description", "") or
                        "nota modificada" in last_activity(s).get("description", ""),
                        "notas modificadas reflejadas")
        la = last_activity(st)
        log(f"  agrupacion: desc='{la.get('description')}' mergedEvents={la.get('mergedEvents')} "
            f"coalescedEvents={st.get('coalescedEvents')}")
        check(la.get("kind") == "notes" and la.get("mergedEvents", 0) >= 10,
              "ediciones rapidas agrupadas en un grupo")
        check(la.get("mergedEvents", 0) < 24 or st.get("coalescedEvents", 0) >= 10,
              "medicion de coalescencia registrada")
        summary["coalescing"] = {"lastDescription": la.get("description"), "mergedEvents": la.get("mergedEvents"),
                                 "coalescedEvents": st.get("coalescedEvents")}

        step(11, "MCP ajusta parametros de instrumento; Studio muestra Device Rack y highlight")
        mcp.ok("instrument.set_params", {"trackId": tid, "params": {"brightness": 0.84, "decayScale": 1.4}})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "device_rack" and
                        highlight_of(s, "instrument", tid) is not None and
                        last_activity(s).get("kind") == "instrument",
                        "Device Rack con parametros actualizados")
        track_info = st.get("selectedTrack") or {}
        check("dawai.piano" in track_info.get("instrumentKind", ""), "instrumentKind real en contexto")
        check("40=" in track_info.get("instrumentParams", "") or "41=" in track_info.get("instrumentParams", ""),
              "parametros reales visibles en Device Rack")
        save_shot(studio, "live_follow_device_context.png")

        step(12, "MCP ajusta mezcla (gain/pan); Studio cambia a Mixer y resalta")
        mcp.ok("mixer.set_gain_db", {"trackId": tid, "gainDb": -4.5})
        mcp.ok("mixer.set_pan", {"trackId": tid, "pan": -0.3})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "mixer" and
                        abs(float((s.get("selectedTrack") or {}).get("gainDb") or 0.0) + 4.5) < 1e-6 and
                        abs(float((s.get("selectedTrack") or {}).get("pan") or 0.0) + 0.3) < 1e-6 and
                        highlight_of(s, "mixer", tid) is not None,
                        "Mixer con gain/pan reales")
        check("Mezcla" in last_activity(st).get("description", ""), "actividad de mezcla real")
        save_shot(studio, "live_follow_mixer_context.png")

        step(13, "Cambiar a Overview (vista general sin conmutar editor por cada cambio)")
        studio.command({"action": "set_mode", "value": "overview"})
        st = wait_state(studio, lambda s: s.get("mode") == "overview" and s.get("activeEditor") == "overview",
                        "modo Overview activo")
        sel_before = (st.get("selectedTrackId"), st.get("selectedClipId"))
        groups_before = int(st.get("activityCount") or 0)

        step(14, "Cambio externo durante Overview: modelos/highlights/actividad sin tocar editor")
        mcp.ok("mixer.set_gain_db", {"trackId": tid, "gainDb": -3.0})
        st = wait_state(studio, lambda s: abs(float((s.get("selectedTrack") or {}).get("gainDb") or 0.0) + 3.0) < 1e-6 and
                        int(s.get("activityCount") or 0) > groups_before,
                        "cambio externo aplicado durante Overview")
        check(st.get("activeEditor") == "overview", "Overview no cambia el editor")
        check((st.get("selectedTrackId"), st.get("selectedClipId")) == sel_before,
              "Overview preserva seleccion del usuario")
        check(highlight_of(st, "mixer", tid) is not None, "Overview sigue mostrando highlights/actividad")
        save_shot(studio, "overview_mode.png")

        step(15, "Cambiar a Free Navigation con contexto de usuario elegido")
        studio.command({"action": "set_mode", "value": "free_navigation"})
        studio.command({"action": "open_editor", "key": "arrangement"})
        studio.command({"action": "select_track", "id": tid})
        studio.command({"action": "select_clip", "id": cid})
        st = wait_state(studio, lambda s: s.get("mode") == "free_navigation" and
                        s.get("activeEditor") == "arrangement" and s.get("selectedClipId") == cid,
                        "Free Navigation con contexto de usuario")
        free_ctx = (st.get("activeEditor"), st.get("selectedTrackId"), st.get("selectedClipId"))

        step(16, "Evento externo en Free Navigation: modelos actualizados, contexto intacto")
        tr2 = mcp.ok("track.create", {"kind": "midi", "name": "Bajo Libre"})
        tid2 = tr2["id"]
        st = wait_state(studio, lambda s: s.get("trackCount", 0) >= 2, "modelo actualizado en Free Navigation")
        check((st.get("activeEditor"), st.get("selectedTrackId"), st.get("selectedClipId")) == free_ctx,
              "Free Navigation preserva editor/seleccion")
        check(highlight_of(st, "track", tid2, "created") is not None, "highlight de nueva pista sin navegar")
        save_shot(studio, "free_navigation_mode.png")

        step(17, "Volver a Live Follow y seguir al cliente MCP")
        studio.command({"action": "set_mode", "value": "live_follow"})
        studio.command({"action": "follow_client", "actor": mcp_actor})
        wait_state(studio, lambda s: s.get("mode") == "live_follow" and
                   s.get("selectedClientActor") == mcp_actor, "Live Follow + MCP seleccionado")
        mcp.ok("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": note_ids[0], "velocity": 99})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "piano_roll" and
                        s.get("selectedTrackId") == tid and s.get("selectedClipId") == cid,
                        "Live Follow reanudado en Piano Roll")

        step(18, "Pausa visual (suspend): sin navegar ni resaltar; actividad registrada")
        studio.command({"action": "suspend"})
        st = wait_state(studio, lambda s: s.get("suspended") is True, "seguimiento visual suspendido")
        st = wait_state(studio, lambda s: s.get("highlightCount", 0) == 0,
                        "highlights previos expiran durante la pausa", timeout=9)
        ctx_before = (st.get("activeEditor"), st.get("selectedTrackId"), st.get("selectedClipId"))
        groups_before = int(st.get("activityCount") or 0)
        mcp.ok("mixer.set_gain_db", {"trackId": tid, "gainDb": -2.5})
        st = wait_state(studio, lambda s: abs(float((s.get("selectedTrack") or {}).get("gainDb") or 0.0) + 2.5) < 1e-6 and
                        int(s.get("activityCount") or 0) > groups_before,
                        "cambio externo durante pausa visual")
        time.sleep(0.25)
        st = studio.state()
        check(st.get("suspended") is True, "sigue en pausa visual tras el cambio")
        check((st.get("activeEditor"), st.get("selectedTrackId"), st.get("selectedClipId")) == ctx_before,
              "pausa visual no mueve editor/seleccion")
        check(st.get("highlightCount", -1) == 0, "pausa visual no crea highlights nuevos")
        check("deten" not in st.get("followedClientStatus", "").lower(), "estado no inventa agente detenido")
        save_shot(studio, "follow_suspended.png")
        summary["suspend"] = {"activityWhileSuspended": last_activity(st).get("description"),
                              "highlights": st.get("highlightCount")}

        step(19, "Reanudar seguimiento visual")
        studio.command({"action": "resume"})
        st = wait_state(studio, lambda s: s.get("suspended") is False, "reanudar seguimiento visual")
        check(st.get("activeEditor") == "piano_roll", "reanudar no reproduce navegacion atrasada")

        step(20, "Segundo cliente SDK modifica proyecto sin ser seguido aun")
        sdk_tr = sdk.call("track.create", {"kind": "midi", "name": "SDK Synth"})
        sdk_tid = sdk_tr["id"]
        st = wait_state(studio, lambda s: s.get("trackCount", 0) >= 3, "pista del SDK aplicada en Studio")
        check(st.get("selectedClientActor") == mcp_actor, "sigue seleccionado MCP")
        check(st.get("selectedTrackId") == tid, "evento de cliente no seguido no roba seleccion")
        check(any(c.get("actor") == sdk_actor and c.get("operationCount", 0) > 0 for c in st.get("clients", [])),
              "operacion contabilizada en presencia del cliente SDK")

        step(21, "Seleccionar cliente SDK como seguido; Studio sigue su actividad")
        studio.command({"action": "follow_client", "actor": sdk_actor})
        wait_state(studio, lambda s: s.get("selectedClientActor") == sdk_actor, "SDK Agent seleccionado")
        sdk_clip = sdk.call("midi.create_clip", {"trackId": sdk_tid, "name": "SDK Pad", "startTick": 0,
                                                 "lengthTicks": 7680})
        sdk_cid = sdk_clip["id"]
        sdk.call_batch([{"command": "midi.add_note",
                         "params": {"trackId": sdk_tid, "clipId": sdk_cid, "pitch": 55 + i,
                                    "startTick": i * 240, "lengthTicks": 200, "velocity": 90 + i * 5}}
                        for i in range(3)])
        st = wait_state(studio, lambda s: s.get("selectedTrackId") == sdk_tid and
                        s.get("selectedClipId") == sdk_cid and s.get("activeEditor") == "piano_roll" and
                        s.get("noteCount") == 3,
                        "Studio sigue al cliente SDK (clip/notas)")
        check(highlight_of(st, "notes", sdk_cid) is not None, "highlight del clip seguido del SDK")
        check(any(a.get("actor") == mcp_actor for a in st.get("activity", [])) and
              any(a.get("actor") == sdk_actor for a in st.get("activity", [])),
              "timeline contiene actividad de ambos clientes")
        save_shot(studio, "multiple_clients.png", settle=180)

        step(22, "Volver a seguir MCP; un cambio MCP reanuda su contexto")
        studio.command({"action": "follow_client", "actor": mcp_actor})
        mcp.ok("transport.set_tempo", {"bpm": 96.0})
        mcp.ok("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": note_ids[1], "velocity": 77})
        st = wait_state(studio, lambda s: s.get("selectedClientActor") == mcp_actor and
                        s.get("selectedTrackId") == tid and s.get("selectedClipId") == cid and
                        s.get("activeEditor") == "piano_roll",
                        "Studio vuelve al contexto MCP")

        step(23, "Reproduccion real en WASAPI con captura durante reproduccion")
        mcp.ok("transport.play", {})
        st = wait_state(studio, lambda s: s.get("playing") is True and
                        (s.get("positionTicks", 0) > 0 or s.get("audioReady") is True),
                        "transporte real reproduciendo", timeout=8)
        pos1 = st.get("positionTicks", 0)
        time.sleep(0.35)
        st = wait_state(studio, lambda s: s.get("playing") is True and s.get("positionTicks", 0) > pos1,
                        "posicion de reproduccion avanza", timeout=5)
        check(st.get("playing") is True, "telemetria playing=true")
        check(st.get("audioReady") is True and st.get("deviceName"), "WASAPI real activo")
        save_shot(studio, "real_playback.png", settle=60)
        st2 = studio.state()
        summary["playback"] = {"device": st.get("deviceName"), "audioReady": st.get("audioReady"),
                               "positionBefore": pos1, "positionAfter": st2.get("positionTicks"),
                               "peakDb": st2.get("outputPeakDb"), "playingAtShot": st.get("playing")}
        check(st2.get("playing") is True or st2.get("positionTicks", 0) > pos1, "reproduccion real verificada")
        mcp.ok("transport.stop", {})
        wait_state(studio, lambda s: s.get("playing") is False, "transporte detenido")

        step(24, "Conflicto de revision controlado: error real, no exito, sin mutar proyecto")
        before_conflict = sdk.snapshot()
        notes_before = before_conflict["project"]["tracks"][0]["midiClips"][0]["notes"]
        good, conflict_payload = mcp.tool("midi.update_note",
                                          {"trackId": tid, "clipId": cid, "noteId": note_ids[0], "velocity": 12},
                                          extra={"_expectedRevision": 0, "_opId": "mcp-stale-conflict"})
        check(not good, "MCP recibe error de conflicto (no exito)")
        check("STALE_REVISION" in json.dumps(conflict_payload), "conflicto STALE_REVISION real")
        st = wait_state(studio, lambda s: last_activity(s).get("result") == "conflict" and
                        last_activity(s).get("errorCode") == "STALE_REVISION",
                        "conflicto reflejado como conflicto en actividad")
        check("Conflicto" in last_activity(st).get("description", ""), "descripcion de conflicto")
        check(any(h.get("kind") == "conflict" for h in st.get("highlights", [])), "highlight Conflict real")
        after_conflict = sdk.snapshot()
        notes_after = after_conflict["project"]["tracks"][0]["midiClips"][0]["notes"]
        n_before = next((n for n in notes_before if n["id"] == note_ids[0]), None)
        n_after = next((n for n in notes_after if n["id"] == note_ids[0]), None)
        check(n_before and n_after and abs(n_before["velocity"] - n_after["velocity"]) < 1e-6,
              "conflicto no modifico el proyecto")
        summary["conflict"] = {"result": last_activity(st).get("result"),
                               "description": last_activity(st).get("description")}

        step(25, "Simulacion MCP (simulate=true): sin cambios ni highlights falsos")
        rev_before_sim = sdk.revision
        good, sim_payload = mcp.tool("midi.add_note",
                                     {"trackId": tid, "clipId": cid, "pitch": 90, "startTick": 7000,
                                      "lengthTicks": 100, "velocity": 120}, extra={"simulate": True})
        check(good, "MCP simulate responde ok")
        st = wait_state(studio, lambda s: last_activity(s).get("result") == "simulated" and
                        last_activity(s).get("kind") == "notes",
                        "simulacion reflejada en actividad")
        check("Simulacion" in last_activity(st).get("description", ""), "descripcion de simulacion")
        check(st.get("noteCount") == 205, "simulacion no altera notas del modelo")
        sim_seq = last_activity(st).get("eventSeq")
        check(not any(h.get("eventSeq") == sim_seq for h in st.get("highlights", [])),
              "simulacion no crea highlights")
        check(sdk.revision == rev_before_sim, "simulacion no incrementa revision")
        summary["simulate"] = {"description": last_activity(st).get("description"),
                               "noteCount": st.get("noteCount")}

        step(26, "Cerrar Studio #1 sin cerrar sesion; MCP sigue editando")
        pre_close = studio.state()
        rc = studio.quit()
        check(rc == 0, f"Studio #1 cierre ordenado rc={rc}")
        studio = None
        mcp.ok("track.update", {"trackId": tid, "name": "Piano Persistido"})
        snap1 = sdk.snapshot()
        check(snap1["project"]["tracks"][0]["name"] == "Piano Persistido", "MCP sigue editando con Studio cerrado")
        check(snap1["revision"] > 1, "revision avanza sin Studio")

        step(27, "Reabrir Studio #2 con --session: proyecto convergido y persistencia")
        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--session", sid, "--daemon-pipe", pipe,
            "--daemon-token-file", str(token_file), "--session-token-file", str(session_token),
            "--resume-token-file", str(resume_token), "--label", "DAWAI Studio"], env)
        st = wait_state(studio, lambda s: s.get("connectedMode") and s.get("sessionId") == sid and
                        s.get("connectionState") == "connected" and s.get("trackCount", 0) >= 3,
                        "Studio #2 adjuntado con snapshot restaurado", timeout=15)
        check(st.get("projectName") == pre_close.get("projectName"), "nombre de proyecto convergido")
        check(st.get("trackCount", 0) >= 3, "pistas persistidas restauradas")
        check(st.get("selectedClientActor") == mcp_actor, "cliente seguido persistido restaurado")
        st = wait_state(studio, lambda s: s.get("selectedTrackId") != 0, "seleccion inicial tras snapshot")
        studio.command({"action": "open_editor", "key": "piano_roll"})
        st = wait_state(studio, lambda s: s.get("activeEditor") == "piano_roll" and s.get("noteCount", 0) == 205 and
                        any(a.get("historical") is True for a in s.get("activity", [])) and
                        any(a.get("kind") == "resync" for a in s.get("activity", [])),
                        "notas, historial y resync visibles tras reabrir")
        check((st.get("selectedTrack") or {}).get("name") == "Piano Persistido", "pista renombrada persistida")
        check(len(st.get("highlights", [])) == 0, "snapshot no inventa highlights")
        save_shot(studio, "reconnect_restored_project.png", settle=220)
        summary["reopen"] = {"trackCount": st.get("trackCount"), "noteCount": st.get("noteCount"),
                             "historicalGroups": sum(1 for a in st.get("activity", []) if a.get("historical")),
                             "resyncCount": st.get("resyncCount"),
                             "selectedClient": st.get("selectedClientLabel")}

        step(28, "Guardar proyecto y renderizar WAV reales desde MCP")
        proj_path = root / "live_follow_demo.daw.json"
        wav_path = root / "live_follow_demo.wav"
        mcp.ok("project.save", {"path": str(proj_path)})
        check(proj_path.exists() and proj_path.stat().st_size > 500, "proyecto .daw.json guardado")
        rr = mcp.ok("render.offline", {"outputPath": str(wav_path), "startTick": 0, "endTick": 3840})
        check(wav_path.exists() and wav_path.read_bytes()[:4] == b"RIFF", "render WAV real generado")
        summary["save_render"] = {"projectBytes": proj_path.stat().st_size,
                                   "wavBytes": wav_path.stat().st_size,
                                   "renderStats": {k: rr.get(k) for k in ("peak", "rms", "frames", "clipping")
                                                   if isinstance(rr, dict) and k in rr}}

        step(29, "Cierre ordenado de Studio #2, MCP, SDK, sesion y daemon")
        rc2 = studio.quit()
        check(rc2 == 0, f"Studio #2 cierre ordenado rc={rc2}")
        studio = None
        mcp.close()
        mcp = None
        sdk.close_session()
        sdk.disconnect()
        sdk = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="demo-closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            daemon.wait(timeout=10)
        except Exception:
            daemon.kill()
        check(daemon.poll() is not None, "daemon apagado ordenadamente")
        daemon = None

        step(30, "Resumen de evidencia y metricas de la demo")
        log(f"RESULTADO: {'OK' if len(failures) == 0 else 'FAIL'} checks={checks[0]} fallos={len(failures)}")
        for f in failures:
            log(f"  - {f}")
        summary["sid"] = sid
        write_summary()
        return 0 if len(failures) == 0 else 1
    except Exception as exc:
        failures.append(str(exc))
        log(f"EXCEPCION: {exc}")
        log(traceback.format_exc())
        try:
            if studio is not None:
                log("studio stderr: " + studio.stderr_path.read_text(errors="replace")[-1500:])
        except Exception:
            pass
        write_summary()
        return 1
    finally:
        try:
            if mcp is not None:
                mcp.close()
        except Exception:
            pass
        try:
            if sdk is not None:
                sdk.disconnect()
        except Exception:
            pass
        try:
            if studio is not None:
                studio.kill()
        except Exception:
            pass
        try:
            if daemon is not None and daemon.poll() is None:
                daemon.kill()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
