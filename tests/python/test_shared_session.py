#!/usr/bin/env python3
"""Pruebas de integracion real del SDK Python + CLI + daw serve --connect (Fase 2B.2).

Requiere dawai-core.exe, dawai-client.exe y daw.exe (build/core-release/Release
o ruta via --exe-dir / env DAWAI_EXE_DIR). Usa named pipes reales y procesos
reales; no hay mocks.
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import SessionEventStream, SharedSessionClient, DawError  # noqa: E402

OK = 0
FAIL = 0


def check(cond, msg):
    global OK, FAIL
    if cond:
        OK += 1
    else:
        FAIL += 1
        print("FAIL:", msg, file=sys.stderr)


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("DAWAI_EXE_DIR")
    if env:
        return pathlib.Path(env)
    for rel in ("build/core-release/Release", "build/qt-release/Release", "build/Release"):
        p = ROOT / rel
        if (p / "dawai-core.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    core_exe = exe_dir / "dawai-core.exe"
    if not core_exe.exists():
        print(f"no existe {core_exe}", file=sys.stderr)
        return 2
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-py-test-"))
    pipe = "dawai-py-test-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    proc = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                             "--allow-dir", str(root)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(200):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists(), "daemon token file creado")

        # --- CLI dawai-client create-session + session-info + snapshot + list-sessions ---
        cli = exe_dir / "dawai-client.exe"
        sess_tok = root / "session.token"
        res_tok = root / "resume.token"
        out = subprocess.run([str(cli), "--pipe", pipe, "--token-file", str(token_file),
                              "create-session", "--name", "Python Test", "--token-out", str(sess_tok),
                              "--resume-token-out", str(res_tok)], capture_output=True, text=True, timeout=20)
        check(out.returncode == 0, f"CLI create-session ok: {out.stderr}")
        created = json.loads(out.stdout)
        check(created.get("ok") and created.get("result", {}).get("sessionId", "").startswith("ses_"),
              "CLI create-session devuelve sessionId")
        sid = created["result"]["sessionId"]
        check(sess_tok.exists() and res_tok.exists(), "CLI escribe ficheros de tokens")
        check("sessionToken" not in created["result"], "CLI no imprime token si se pidio fichero")
        out = subprocess.run([str(cli), "--pipe", pipe, "--token-file", str(token_file),
                              "--session", sid, "--session-token-file", str(sess_tok),
                              "--resume-token-file", str(res_tok), "session-info"],
                             capture_output=True, text=True, timeout=20)
        check(out.returncode == 0, "CLI session-info ok")
        info = json.loads(out.stdout)
        check(info.get("ok") and info["result"].get("profile") == "owner" and
              "changesets.v1" in info["result"].get("capabilities", []), "CLI session-info expone perfil/caps")
        out = subprocess.run([str(cli), "--pipe", pipe, "--token-file", str(token_file),
                              "--session", sid, "--session-token-file", str(sess_tok),
                              "--resume-token-file", str(res_tok), "snapshot"],
                             capture_output=True, text=True, timeout=20)
        check(out.returncode == 0 and json.loads(out.stdout).get("ok"), "CLI snapshot ok")
        out = subprocess.run([str(cli), "--pipe", pipe, "--token-file", str(token_file),
                              "list-sessions", str(sess_tok)],
                             capture_output=True, text=True, timeout=20)
        ls = json.loads(out.stdout)
        check(out.returncode == 0 and ls.get("ok") and len(ls["result"]) == 1 and
              ls["result"][0]["sessionId"] == sid, "CLI list-sessions autorizado")

        # --- SDK: attach como editor distinto, eventos, batch, conflicto, replay ---
        issue = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                    session_token_file=str(sess_tok), label="py-owner")
        issue.connect_and_attach()
        tok_editor = issue.issue_token("editor", "py-editor")["token"]
        grants = issue.list_grants()
        check(isinstance(grants, list), "SDK list_grants devuelve lista")
        issue.disconnect()  # no cierra la sesion

        c = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                session_token=tok_editor, resume_token_file=str(root / "ed.resume"),
                                label="py-editor")
        c.connect_and_attach()
        check(c.profile == "editor" and c.client_id.startswith("cli_"), "SDK attach editor identidad servidor")
        ed_client = c.client_id
        ed_resume = c.resume_token
        stream = SessionEventStream(pipe, c.daemon_token, c.session_id, c.session_token,
                                    c.resume_token, since_seq=c.event_seq, label="py-events")
        stream.start()
        rev0 = c.revision
        tr = c.call("track.create", {"kind": "midi", "name": "SDK Track"},
                    expected_revision=rev0, op_id="sdk-track-1")
        tid = tr["id"]
        changeset = None
        for _ in range(40):
            ev = stream.get_event(timeout=0.5)
            if ev and ev.get("type") == "changeset":
                changeset = ev
                break
        check(changeset is not None and changeset.get("command") == "track.create",
              "SDK recibe ChangeSet push en stream dedicado")
        check(changeset["changeSet"]["revision"] == rev0 + 1 and
              changeset["changeSet"]["clientId"] == ed_client and
              changeset["changeSet"]["actor"] == c.actor, "ChangeSet con actor/clientId/revision autoritativos")
        # clip + batch atomico (varias notas + tempo = una sola revision)
        clip = c.call("midi.create_clip", {"trackId": tid, "name": "C1", "lengthTicks": 1920})
        cid = clip["id"]
        batch_cmds = [{"command": "midi.add_note",
                       "params": {"trackId": tid, "clipId": cid, "pitch": 60 + i,
                                  "startTick": i * 120, "lengthTicks": 120}} for i in range(4)]
        batch_cmds.append({"command": "transport.set_tempo", "params": {"bpm": 125.0}})
        rev_before_batch = c.revision
        rbatch = c.call_batch(batch_cmds)
        check(c.revision == rev_before_batch + 1, "batch incrementa una sola revision")
        # replay idempotente con mismo opId/expectedRevision
        rep = c.request("track.create", {"kind": "midi", "name": "SDK Track"},
                        expected_revision=rev0, op_id="sdk-track-1")
        check(rep.get("ok") and rep.get("idempotentReplay") and
              rep["result"].get("id") == tid and c.revision == rev_before_batch + 1,
              "replay idempotente SDK no duplica ni re-ejecuta")
        # conflicto de revision
        bad = c.request("track.update", {"trackId": tid, "name": "X"}, expected_revision=0)
        check(not bad.get("ok") and bad["error"]["code"] == "STALE_REVISION" and
              bad["error"].get("field") == "expectedRevision", "SDK error estructurado STALE_REVISION")
        # permisos: editor no puede cerrar sesion; destructivo exige aprobacion
        try:
            c.call("track.delete", {"trackId": tid})
            check(False, "track.delete debia fallar")
        except DawError as e:
            check(e.code in ("PERMISSION_DENIED", "CONFIRMATION_REQUIRED"), "editor no borra pista")
        try:
            c._meta("session.close")
            check(False, "session.close debia fallar para editor")
        except DawError as e:
            check(e.code == "PERMISSION_DENIED", "editor no cierra sesion")
        # snapshot coherente
        snap = c.snapshot()
        check(snap["revision"] == c.revision and len(snap["project"]["tracks"]) == 1,
              "SDK snapshot coherente con revision actual")
        t0 = snap["project"]["tracks"][0]
        check(len(t0.get("midiClips", [])) == 1 and len(t0["midiClips"][0]["notes"]) == 4,
              "SDK snapshot contiene clip y 4 notas")
        # reconexion segura conserva identidad y NO cierra sesion
        stream.stop()
        st = c.reconnect()
        check(c.client_id == ed_client and c.last_resumed and c.resume_token == ed_resume,
              "SDK reconnect reanuda identidad logica y resumeToken")
        tracks_after = c.tracks()
        if isinstance(tracks_after, dict):
            tracks_after = tracks_after.get("tracks", [])
        check(len(tracks_after) == 1, "SDK reconnect conserva acceso al proyecto")
        # disconnect no cierra proyecto; otro cliente lee
        c.disconnect()
        check(c.session_id == sid and not c.connected, "SDK disconnect conserva sesion/credenciales")
        reader = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                     session_token_file=str(sess_tok), label="py-reader")
        reader.connect_and_attach()
        rd_tracks = reader.tracks()
        if isinstance(rd_tracks, dict):
            rd_tracks = rd_tracks.get("tracks", [])
        check(len(rd_tracks) == 1, "sesion viva tras disconnect del SDK")

        # --- daw serve --connect (API JSONL conectada) ---
        daw_exe = exe_dir / "daw.exe"
        serve = subprocess.Popen(
            [str(daw_exe), "serve", "--connect", "--pipe", pipe, "--token-file", str(token_file),
             "--session", sid, "--session-token-file", str(sess_tok), "--label", "py-serve"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

        def serve_call(env):
            serve.stdin.write(json.dumps(env) + "\n")
            serve.stdin.flush()
            return json.loads(serve.stdout.readline())

        r1 = serve_call({"id": 1, "command": "track.update",
                         "params": {"trackId": tid, "name": "Serve Renamed"},
                         "expectedRevision": reader.revision, "opId": "serve-op-1"})
        check(r1.get("ok") and r1.get("revision") == reader.revision + 1, "daw serve --connect muta sesion")
        r2 = serve_call({"id": 2, "command": "track.update",
                         "params": {"trackId": tid, "name": "Stale"}, "expectedRevision": 0})
        check(not r2.get("ok") and r2["error"]["code"] == "STALE_REVISION", "daw serve --connect error estructurado")
        r3 = serve_call({"id": 3, "command": "session.status"})
        check(r3.get("ok") and r3["result"].get("mode") == "daemon" and
              r3["result"].get("profile") == "owner", "daw serve --connect session.status")
        r4 = serve_call({"id": 4, "command": "session.snapshot"})
        check(r4.get("ok") and "project" in r4["result"], "daw serve --connect snapshot")
        serve.stdin.close()
        serve.wait(timeout=10)
        check(serve.returncode == 0, "daw serve --connect cierre limpio")
        # MCP proceso real: initialize/tools list preserva esquemas y acepta tools/call
        mcp = subprocess.Popen(
            [str(daw_exe), "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
             "--session", sid, "--session-token-file", str(sess_tok), "--label", "py-mcp"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

        def mcp_rpc(obj):
            mcp.stdin.write(json.dumps(obj) + "\n")
            mcp.stdin.flush()
            while True:
                line = mcp.stdout.readline()
                if not line:
                    return {}
                msg = json.loads(line)
                if msg.get("id") == obj.get("id"):
                    return msg

        init = mcp_rpc({"jsonrpc": "2.0", "id": 1, "method": "initialize",
                        "params": {"protocolVersion": "2025-03-26"}})
        check("result" in init, "daw mcp --connect initialize")
        tools = mcp_rpc({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
        names = {t["name"] for t in tools.get("result", {}).get("tools", [])}
        check({"track.create", "midi.add_note", "session.status", "session.snapshot", "session.events"} <= names,
              "MCP conectado preserva catalogo + meta tools")
        call = mcp_rpc({"jsonrpc": "2.0", "id": 3, "method": "tools/call",
                        "params": {"name": "session.status", "arguments": {}}})
        sc = call.get("result", {}).get("structuredContent", {})
        check(sc.get("mode") == "daemon" and sc.get("profile") == "owner", "MCP conectado session.status")
        mcp.stdin.close()
        mcp.wait(timeout=10)
        check(mcp.returncode == 0, "MCP conectado cierre limpio")

        # cierre ordenado: owner cierra sesion y luego shutdown sin sesiones
        reader.close_session()
        reader.disconnect()
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        proc.wait(timeout=10)
        check(proc.returncode == 0, "daemon termina ordenadamente")
    finally:
        if proc.poll() is None:
            proc.kill()
    print(f"RESULTADO 2B2 python-sdk: {OK} ok, {FAIL} fallos")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
