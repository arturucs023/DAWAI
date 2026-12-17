#!/usr/bin/env python3
"""Fase 2B.2: evidencia con el proceso real dawai-studio.exe conectado.

1) Lanza dawai-studio.exe --connect --create-session en modo offscreen con
   captura retardada; mientras tanto un proceso MCP real crea pista/clip/notas
   en la misma sesion -> la captura debe mostrar el proyecto actualizado sin
   recarga manual.
2) Tras cerrar Studio, MCP sigue editando; se relanza dawai-studio.exe
   conectado a la sesion y se captura de nuevo (persistencia/reconexion).
3) La sesion sigue viva tras cerrar Studio; cierre ordenado final.
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent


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


class McpProc:
    def __init__(self, daw_exe, args):
        self.p = subprocess.Popen([str(daw_exe)] + args, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.next_id = 0
        self.notifications = 0
        self.rpc("initialize", {"protocolVersion": "2025-03-26"})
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
                raise RuntimeError("MCP termino")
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
        text = res.get("content", [{}])[0].get("text", "")
        if res.get("isError"):
            raise RuntimeError(f"MCP tool {name} error: {text}")
        return res.get("structuredContent", json.loads(text) if text else None)

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        self.p.wait(timeout=10)


def load_session_id(exe_dir, pipe, token_file, session_token_file):
    cli = exe_dir / "dawai-client.exe"
    for _ in range(100):
        if session_token_file.exists() and session_token_file.read_text().strip():
            r = subprocess.run([str(cli), "--pipe", pipe, "--token-file", str(token_file),
                                "list-sessions", str(session_token_file)],
                               capture_output=True, text=True, timeout=15)
            if r.returncode == 0:
                try:
                    res = json.loads(r.stdout)["result"]
                    if res:
                        return res[0]["sessionId"]
                except Exception:
                    pass
        time.sleep(0.05)
    raise RuntimeError("no se pudo obtener sessionId de Studio")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(ROOT / "docs" / "qt6-migration" / "phase2b2"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-studio-live-"))
    pipe = "dawai-studio-live-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume_token = root / "studio.resume"
    shot_live = out_dir / "studio_live_mcp_updates.png"
    shot_reopen = out_dir / "studio_reopen_persisted.png"
    daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                               "--token-file", str(token_file), "--allow-dir", str(root)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    env["QT_PLUGIN_PATH"] = r"C:\Qt\6.12.1\msvc2022_64\plugins"
    env["PATH"] = str(exe_dir) + r";C:\Qt\6.12.1\msvc2022_64\bin;" + env.get("PATH", "")
    for p in (shot_live, shot_reopen):
        p.unlink(missing_ok=True)
    mcp = None
    try:
        for _ in range(200):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        studio_args = [str(exe_dir / "dawai-studio.exe"), "--connect", "--create-session",
                       "--session-name", "Studio Live Demo", "--daemon-pipe", pipe,
                       "--daemon-token-file", str(token_file), "--session-token-file", str(session_token),
                       "--resume-token-file", str(resume_token), "--label", "DAWAI Studio",
                       "--no-audio", "--screenshot", str(shot_live), "--screenshot-delay", "4500"]
        s1 = subprocess.Popen(studio_args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
        sid = load_session_id(exe_dir, pipe, token_file, session_token)
        print(f"[studio-live] Studio real creo sesion {sid}; PID {s1.pid}")
        mcp = McpProc(exe_dir / "daw.exe", ["mcp", "--connect", "--pipe", pipe,
                                             "--token-file", str(token_file), "--session", sid,
                                             "--session-token-file", str(session_token), "--label", "mcp-live"])
        # Crear pista/clip/notas mientras Studio esta abierto (sin recargar).
        tid = mcp.tool("track.create", {"kind": "midi", "name": "Piano Creado por MCP"})["id"]
        mcp.tool("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.piano", "preset": "Grand"})
        cid = mcp.tool("midi.create_clip", {"trackId": tid, "name": "Riff MCP", "lengthTicks": 7680})["id"]
        cmds = [{"command": "midi.add_note",
                 "params": {"trackId": tid, "clipId": cid, "pitch": p, "startTick": i * 240,
                            "lengthTicks": 220, "velocity": 80 + i * 6}}
                for i, p in enumerate([60, 64, 67, 72, 76])]
        mcp.tool("system.batch", {"commands": cmds})
        time.sleep(0.3)
        snap = mcp.tool("session.snapshot", {})
        tracks = snap["project"]["tracks"]
        notes = tracks[0]["midiClips"][0]["notes"]
        print(f"[studio-live] MCP creo mientras Studio estaba abierto: pistas={len(tracks)} "
              f"notas={len(notes)} nombre='{tracks[0]['name']}' revision={snap['revision']}")
        out1, err1 = s1.communicate(timeout=20)
        print(f"[studio-live] Studio #1 exit={s1.returncode} stdout={out1.strip()!r} "
              f"screenshot={shot_live.exists()} bytes={shot_live.stat().st_size if shot_live.exists() else 0}")
        if s1.returncode != 0 or not shot_live.exists():
            print(err1, file=sys.stderr)
            return 1
        # Cerrar Studio no cierra sesion: MCP sigue editando.
        mcp.tool("track.update", {"trackId": tid, "name": "Renombrado Sin Studio"})
        mcp.tool("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 79, "startTick": 1440,
                                   "lengthTicks": 220, "velocity": 120})
        r = subprocess.run([str(exe_dir / "dawai-client.exe"), "--pipe", pipe, "--token-file", str(token_file),
                            "list-sessions", str(session_token)], capture_output=True, text=True, timeout=15)
        alive = json.loads(r.stdout)["result"]
        print(f"[studio-live] tras cerrar Studio: daemon vivo={daemon.poll() is None}, "
              f"sesiones autorizadas={len(alive)}, revision={alive[0]['revision']}")
        # Reabrir Studio real (sin create) -> snapshot persistente y captura.
        studio2_args = [str(exe_dir / "dawai-studio.exe"), "--connect", "--session", sid,
                        "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
                        "--session-token-file", str(session_token), "--resume-token-file", str(resume_token),
                        "--label", "DAWAI Studio", "--no-audio",
                        "--screenshot", str(shot_reopen), "--screenshot-delay", "1500"]
        s2 = subprocess.Popen(studio2_args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
        out2, err2 = s2.communicate(timeout=20)
        print(f"[studio-live] Studio #2 (reopen) exit={s2.returncode} stdout={out2.strip()!r} "
              f"screenshot={shot_reopen.exists()} bytes={shot_reopen.stat().st_size if shot_reopen.exists() else 0}")
        if s2.returncode != 0 or not shot_reopen.exists():
            print(err2, file=sys.stderr)
            return 1
        # La sesion sigue viva tras cerrar Studio #2; cierre ordenado via MCP/SDK.
        snap2 = mcp.tool("session.snapshot", {})
        t = snap2["project"]["tracks"][0]
        print(f"[studio-live] estado final persistente: nombre='{t['name']}' "
              f"notas={len(t['midiClips'][0]['notes'])} revision={snap2['revision']} "
              f"notificaciones_mcp={mcp.notifications}")
        mcp.close()
        mcp = None
        # Cerrar sesion como owner usando cliente Python SDK y apagar daemon.
        sys.path.insert(0, str(ROOT / "sdk" / "python"))
        from dawai import SharedSessionClient
        c = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                session_token_file=str(session_token), label="closer-owner")
        c.connect_and_attach()
        c.close_session()
        c.disconnect()
        d = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        d.connect()
        d._meta("daemon.shutdown")
        d.disconnect()
        daemon.wait(timeout=10)
        print("[studio-live] RESULTADO: OK")
        return 0
    finally:
        if mcp is not None:
            try:
                mcp.close()
            except Exception:
                pass
        if daemon.poll() is None:
            daemon.kill()


if __name__ == "__main__":
    raise SystemExit(main())
