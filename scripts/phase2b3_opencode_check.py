#!/usr/bin/env python3
"""Fase 2B.3: comprobacion end-to-end OPCIONAL con el cliente OpenCode real.

Solo se ejecuta si `opencode` esta instalado. Configura un opencode.json local
con el servidor MCP `daw.exe mcp --connect` apuntando a una sesion real de
dawai-core (perfil editor) y pide al modelo que use session.status/track.create.
Si OpenCode no tiene proveedor/modelo configurado o falla, se documenta el
resultado real sin afirmar compatibilidad no probada.

Uso: python scripts/phase2b3_opencode_check.py [--exe-dir build/qt-release/Release]
Salida: docs/qt6-migration/phase2b3/opencode_e2e.log + .json
"""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import SharedSessionClient  # noqa: E402


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    for rel in ("build/qt-release/Release", "build/core-release/Release"):
        p = ROOT / rel
        if (p / "dawai-core.exe").exists() and (p / "daw.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(HERE.parent / "docs" / "qt6-migration" / "phase2b3"))
    ap.add_argument("--timeout", type=int, default=120)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    result = {"installed": False, "attempted": False, "ok": False, "details": {}}
    log_lines = []
    exe = shutil.which("opencode")
    if not exe:
        result["details"]["reason"] = "opencode no instalado en PATH"
        (out_dir / "opencode_e2e.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
        (out_dir / "opencode_e2e.log").write_text("OpenCode no instalado; no se ejecuto.\n", encoding="utf-8")
        print("[opencode] no instalado; se documenta sin ejecutar")
        return 0
    result["installed"] = True
    version = subprocess.run(["cmd", "/c", "opencode --version"], capture_output=True, text=True, timeout=30)
    result["details"]["version"] = (version.stdout or version.stderr).strip()
    log_lines.append(f"opencode version: {result['details']['version']}")
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b3-opencode-"))
    pipe = "dawai-2b3-oc-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    daemon = None
    owner = None
    try:
        daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                                   "--token-file", str(token_file), "--allow-dir", str(root)],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(250):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        owner = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="oc-owner")
        owner.create_session("OpenCode E2E", audio=False)
        sid = owner.session_id
        tok_editor = owner.issue_token("editor", "OpenCode Agent")["token"]
        ed_file = root / "opencode.token"
        ed_file.write_text(tok_editor + "\n", encoding="utf-8")
        oc_dir = root / "oc-project"
        oc_dir.mkdir(parents=True, exist_ok=True)
        cfg = {
            "$schema": "https://opencode.ai/config.json",
            "mcp": {
                "dawai-core": {
                    "type": "local",
                    "enabled": True,
                    "command": [
                        str(exe_dir / "daw.exe"), "mcp", "--connect", "--pipe", pipe,
                        "--token-file", str(token_file), "--session", sid,
                        "--session-token-file", str(ed_file), "--label", "OpenCode Agent",
                        "--profile", "editor",
                    ],
                }
            },
        }
        (oc_dir / "opencode.json").write_text(json.dumps(cfg, indent=2), encoding="utf-8")
        result["attempted"] = True
        prompt = ("Usa la herramienta MCP dawai-core. Primero llama a session.status y despues "
                  "llama a track.create con kind 'midi' y name 'OpenCode Track'. "
                  "No crees nada mas. Responde con el id de la pista creada.")
        cmd = ["cmd", "/c", "opencode", "run", "--standalone", "--auto", "--format", "json", prompt]
        env = dict(os.environ)
        try:
            p = subprocess.run(cmd, cwd=str(oc_dir), capture_output=True, text=True,
                               timeout=args.timeout, env=env)
            out = p.stdout or ""
            err = p.stderr or ""
            result["details"]["returncode"] = p.returncode
            result["details"]["stdoutTail"] = out[-3000:]
            result["details"]["stderrTail"] = err[-3000:]
            log_lines.append(f"opencode run rc={p.returncode}")
            log_lines.append("STDOUT:\n" + out[-5000:])
            log_lines.append("STDERR:\n" + err[-5000:])
        except subprocess.TimeoutExpired as e:
            result["details"]["timeout"] = args.timeout
            out = (e.stdout or b"").decode("utf-8", errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
            err = (e.stderr or b"").decode("utf-8", errors="replace") if isinstance(e.stderr, bytes) else (e.stderr or "")
            result["details"]["stdoutTail"] = out[-3000:]
            result["details"]["stderrTail"] = err[-3000:]
            log_lines.append(f"opencode run TIMEOUT tras {args.timeout}s")
            log_lines.append("STDOUT:\n" + out[-5000:])
            log_lines.append("STDERR:\n" + err[-5000:])
        # Verificar en el estado autoritativo de la sesion si OpenCode creo la pista.
        time.sleep(0.5)
        snap = owner.snapshot()
        tracks = snap["project"]["tracks"]
        clients = owner.clients().get("clients", [])
        oc_clients = [c for c in clients if c.get("label") == "OpenCode Agent"]
        oc_tracks = [t for t in tracks if t.get("name") == "OpenCode Track"]
        result["details"]["clientPresence"] = oc_clients
        result["details"]["tracksCreated"] = [{"id": t.get("id"), "name": t.get("name")} for t in tracks]
        result["ok"] = bool(oc_clients) and bool(oc_tracks)
        if result["ok"]:
            result["details"]["summary"] = "OpenCode real ejecuto herramientas MCP y creo 'OpenCode Track'"
        else:
            result["details"]["summary"] = ("OpenCode se ejecuto pero no se verifico la creacion via MCP "
                                            "(ver stdout/stderr: posible falta de proveedor/modelo configurado)")
        (out_dir / "opencode_e2e.log").write_text("\n".join(log_lines) + "\n", encoding="utf-8")
        (out_dir / "opencode_e2e.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
        print(f"[opencode] attempted={result['attempted']} ok={result['ok']} "
              f"tracks={[t['name'] for t in result['details']['tracksCreated']]}")
        try:
            owner.close_session()
        except Exception:
            pass
        owner.disconnect()
        owner = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="oc-closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            daemon.wait(timeout=8)
        except Exception:
            daemon.kill()
        daemon = None
        return 0
    finally:
        try:
            if owner is not None:
                owner.disconnect()
        except Exception:
            pass
        if daemon is not None and daemon.poll() is None:
            daemon.kill()


if __name__ == "__main__":
    raise SystemExit(main())
