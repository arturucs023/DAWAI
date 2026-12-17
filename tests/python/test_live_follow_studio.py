#!/usr/bin/env python3
"""Pruebas Fase 2B.3 de procesos reales Studio + daemon:
- dawai-studio --connect --session <sid> adjunta una sesion existente (regresion
  del bug 2B.2 donde QGuiApplication consumia el argumento --session y fallaba
  con SESSION_NOT_FOUND);
- crea una sesion, un agente MCP/API externo escribe pista/clip/notas, Studio
  recibe el snapshot y sale limpio con captura; reabrir con --session recupera
  el proyecto persistido.
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent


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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    if not (exe_dir / "dawai-studio.exe").exists():
        print(f"no existe dawai-studio.exe en {exe_dir}", file=sys.stderr)
        return 2
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b3-studio-"))
    pipe = "dawai-2b3-studio-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    sess_tok = root / "session.token"
    resume = root / "studio.resume"
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    qt_root = pathlib.Path(os.environ.get("QT_ROOT", r"C:\Qt\6.12.1\msvc2022_64"))
    if "QT_PLUGIN_PATH" not in env and (qt_root / "plugins").exists():
        env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
    path_parts = [str(exe_dir)]
    if (qt_root / "bin").exists():
        path_parts.append(str(qt_root / "bin"))
    if env.get("PATH"):
        path_parts.append(env["PATH"])
    env["PATH"] = ";".join(path_parts)
    daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                               "--token-file", str(token_file), "--allow-dir", str(root)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ok = True
    try:
        for _ in range(250):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        # 1) Studio crea sesion y captura.
        args1 = [str(exe_dir / "dawai-studio.exe"), "--connect", "--create-session",
                 "--session-name", "Reopen Test", "--daemon-pipe", pipe,
                 "--daemon-token-file", str(token_file), "--session-token-file", str(sess_tok),
                 "--resume-token-file", str(resume), "--label", "DAWAI Studio", "--no-audio",
                 "--screenshot", str(root / "first.png"), "--screenshot-delay", "350"]
        p1 = subprocess.run(args1, capture_output=True, text=True, timeout=25, env=env)
        print("studio#1 rc=", p1.returncode, p1.stdout.strip())
        if p1.returncode != 0 or "SCREENSHOT OK" not in p1.stdout:
            print(p1.stderr, file=sys.stderr)
            ok = False
        # Localizar sesion autorizada via CLI.
        sid = None
        for _ in range(80):
            r = subprocess.run([str(exe_dir / "dawai-client.exe"), "--pipe", pipe,
                                "--token-file", str(token_file), "list-sessions", str(sess_tok)],
                               capture_output=True, text=True, timeout=15)
            if r.returncode == 0:
                try:
                    lst = json.loads(r.stdout)["result"]
                    if lst:
                        sid = lst[0]["sessionId"]
                        break
                except Exception:
                    pass
            time.sleep(0.05)
        if not sid:
            print("no se obtuvo sessionId", file=sys.stderr)
            return 1
        # 2) Agente externo (SDK) edita la sesion sin Studio.
        sys.path.insert(0, str(ROOT / "sdk" / "python"))
        from dawai import SharedSessionClient
        agent = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                    session_token_file=str(sess_tok), label="Reopen Agent")
        agent.connect_and_attach()
        tid = agent.call("track.create", {"kind": "midi", "name": "Persisted Track"})["id"]
        cid = agent.call("midi.create_clip", {"trackId": tid, "name": "Persisted Clip",
                                              "lengthTicks": 7680})["id"]
        agent.call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 60,
                                     "startTick": 0, "lengthTicks": 240})
        agent.call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 64,
                                     "startTick": 240, "lengthTicks": 240})
        # 3) Reabrir Studio con --session <sid> (debe adjuntar, no SESSION_NOT_FOUND).
        shot2 = root / "reopen.png"
        args2 = [str(exe_dir / "dawai-studio.exe"), "--connect", "--session", sid,
                 "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
                 "--session-token-file", str(sess_tok), "--resume-token-file", str(resume),
                 "--label", "DAWAI Studio", "--no-audio", "--screenshot", str(shot2),
                 "--screenshot-delay", "900"]
        p2 = subprocess.run(args2, capture_output=True, text=True, timeout=25, env=env)
        print("studio#2 reopen rc=", p2.returncode, p2.stdout.strip())
        if p2.returncode != 0 or "SCREENSHOT OK" not in p2.stdout:
            print("stderr:", p2.stderr.strip(), file=sys.stderr)
            ok = False
        if "SESSION_NOT_FOUND" in p2.stderr or "sessionId o sessionToken" in p2.stderr:
            print("regresion: --session no llego al worker IPC", file=sys.stderr)
            ok = False
        if not shot2.exists() or shot2.stat().st_size < 2000:
            print("captura reopen ausente/vacia", file=sys.stderr)
            ok = False
        if shot2.exists() and (root / "first.png").exists() and shot2.read_bytes() == (root / "first.png").read_bytes():
            print("capturas primera/reopen identicas (posible estado vacio no actualizado)", file=sys.stderr)
            # No es fatal si la ventana solo cambio el titulo, pero se reporta.
        # El snapshot real conserva el proyecto tras reabrir.
        snap = agent.snapshot()
        t0 = snap["project"]["tracks"][0]
        if t0["name"] != "Persisted Track" or len(t0["midiClips"][0]["notes"]) != 2:
            print("proyecto no persistido correctamente", file=sys.stderr)
            ok = False
        agent.close_session()
        agent.disconnect()
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            daemon.wait(timeout=8)
        except Exception:
            pass
        print("FASE 2B.3 STUDIO REOPEN", "OK" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        if daemon.poll() is None:
            daemon.kill()


if __name__ == "__main__":
    raise SystemExit(main())
