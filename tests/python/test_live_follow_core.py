#!/usr/bin/env python3
"""Pruebas Fase 2B.3 (nucleo/daemon/SDK): presencia de clientes logicos,
marca real de simulate en eventos, batch y capabilities aditivas.

Usa procesos reales dawai-core + SDK Python; sin mocks. Preserva los tests
existentes de 2B.2 (no modifica su numero de checks).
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
from dawai import SharedSessionClient  # noqa: E402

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
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b3-core-"))
    pipe = "dawai-2b3-core-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    proc = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                             "--allow-dir", str(root)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    owner = None
    agent = None
    try:
        for _ in range(250):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists(), "daemon token file creado")

        owner = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="studio-local")
        owner.create_session("Live Follow Core", audio=False)
        sid = owner.session_id
        check(sid.startswith("ses_"), "sesion creada")
        check("clients.v1" in owner.capabilities, "capability aditiva clients.v1 anunciada")
        check({"changesets.v1", "snapshot.v1", "subscriptions.v1", "resume.v1"} <= set(owner.capabilities),
              "capabilities 2B.2 preservadas")
        tok_editor = owner.issue_token("editor", "Agente SDK")["token"]

        agent = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                    session_token=tok_editor, label="Agente SDK")
        agent.connect_and_attach()
        check(agent.profile == "editor" and agent.client_id.startswith("cli_"),
              "identidad logica emitida por servidor")

        # Presencia de clientes: local Studio + agente editor, ambos conectados.
        res = owner.clients()
        clients = {c["actor"]: c for c in res.get("clients", [])}
        check(res.get("sessionId") == sid, "session.clients devuelve sessionId")
        check(owner.actor in clients and agent.actor in clients, "session.clients lista ambos actores")
        check(clients[owner.actor]["connected"] is True and clients[agent.actor]["connected"] is True,
              "ambos clientes figuran conectados")
        check(clients[owner.actor]["profile"] == "owner" and clients[agent.actor]["profile"] == "editor",
              "perfiles emitidos por servidor")
        check(clients[agent.actor]["label"] == "Agente SDK", "etiqueta declarada visible como metadato")
        check(clients[agent.actor]["clientId"] == agent.client_id, "clientId coincide con identidad logica")
        check(clients[owner.actor]["actor"] != clients[agent.actor]["actor"], "actores distintos")

        # Crear track/clip y probar simulate sin cambios.
        tid = agent.call("track.create", {"kind": "midi", "name": "Core Track"})["id"]
        cid = agent.call("midi.create_clip", {"trackId": tid, "name": "Core Clip", "lengthTicks": 7680})["id"]
        rev_before_sim = agent.revision
        events_before = owner.poll_events(0, 500)
        base_seq = events_before["lastSeq"]
        sim = agent.request("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 60,
                                              "startTick": 0, "lengthTicks": 240}, simulate=True)
        check(sim.get("ok") and agent.revision == rev_before_sim, "simulate no incrementa revision")
        snap = owner.snapshot()
        notes_after_sim = snap["project"]["tracks"][0]["midiClips"][0].get("notes", [])
        check(len(notes_after_sim) == 0, "simulate no modifica el proyecto")
        evs = owner.poll_events(base_seq, 100).get("events", [])
        sim_evs = [e for e in evs if e.get("type") == "command" and e.get("command") == "midi.add_note"]
        check(len(sim_evs) == 1 and sim_evs[0].get("ok") is True and
              (sim_evs[0].get("details") or {}).get("simulate") is True,
              "evento command lleva details.simulate=true real")
        check(not any(e.get("type") == "changeset" for e in evs),
              "simulate no genera ChangeSet")

        # Operacion confirmada + batch atomico con identidad transaccional.
        added = agent.call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 64,
                                             "startTick": 240, "lengthTicks": 240}, op_id="core-note-1")
        check(added.get("id"), "midi.add_note confirmado")
        batch_cmds = [{"command": "midi.add_note",
                       "params": {"trackId": tid, "clipId": cid, "pitch": 67 + i,
                                  "startTick": 480 + i * 120, "lengthTicks": 120}} for i in range(3)]
        rev_before_batch = agent.revision
        agent.call_batch(batch_cmds, op_id="core-batch-1")
        check(agent.revision == rev_before_batch + 1, "batch incrementa una revision")
        evs2 = owner.poll_events(0, 500).get("events", [])
        cs_events = [e for e in evs2 if e.get("type") == "changeset"]
        note_cs = [e for e in cs_events if e.get("command") == "system.batch" and
                   (e.get("changeSet") or {}).get("opId") == "core-batch-1"]
        check(len(note_cs) == 1, "batch genera un unico ChangeSet")
        if note_cs:
            cs = note_cs[0]["changeSet"]
            check(cs.get("batch") is True and cs.get("batchItems") == 3 and cs.get("opId") == "core-batch-1",
                  "ChangeSet batch conserva batchItems/opId")
            check(cs.get("clientId") == agent.client_id and cs.get("actor") == agent.actor,
                  "ChangeSet batch con identidad autoritativa")
        # Conflicto de revision: evento command con error real.
        base2 = owner.poll_events(0, 1)["lastSeq"]
        bad = agent.request("track.update", {"trackId": tid, "name": "Stale"}, expected_revision=0)
        check(not bad.get("ok") and bad["error"]["code"] == "STALE_REVISION",
              "conflicto de revision rechazado")
        evs3 = owner.poll_events(base2, 50).get("events", [])
        conf = [e for e in evs3 if e.get("type") == "command" and e.get("errorCode") == "STALE_REVISION"]
        check(len(conf) == 1 and conf[0].get("ok") is False and
              (conf[0].get("details") or {}).get("expectedRevision") == 0,
              "evento de conflicto con expectedRevision real")
        # Replay idempotente: evento command marcado, sin ChangeSet nuevo.
        base3 = owner.poll_events(0, 1)["lastSeq"]
        rep = agent.request("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": 64,
                                              "startTick": 240, "lengthTicks": 240}, op_id="core-note-1")
        check(rep.get("ok") and rep.get("idempotentReplay") is True, "replay idempotente detectado")
        evs4 = owner.poll_events(base3, 50).get("events", [])
        rep_evs = [e for e in evs4 if e.get("type") == "command" and e.get("idempotentReplay") is True]
        check(len(rep_evs) == 1, "evento replay idempotente marcado")
        check(not any(e.get("type") == "changeset" for e in evs4), "replay no emite ChangeSet")

        # Desconexion de un cliente se refleja en presencia (honesto, sin inventar).
        agent.disconnect()
        time.sleep(0.15)
        res2 = owner.clients()
        clients2 = {c["actor"]: c for c in res2.get("clients", [])}
        check(clients2.get(owner.actor, {}).get("connected") is True, "owner sigue conectado")
        check(clients2.get(agent.actor, {}).get("connected") is False,
              "cliente desconectado se reporta desconectado")
        check(clients2.get(agent.actor, {}).get("activeConnections", -1) == 0,
              "activeConnections=0 tras desconectar")

        # Cierre ordenado.
        owner.close_session()
        owner.disconnect()
        owner = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            proc.wait(timeout=8)
        except Exception:
            pass
        print(f"FASE 2B.3 CORE OK={OK} FAIL={FAIL}")
        return 0 if FAIL == 0 else 1
    finally:
        try:
            if owner is not None:
                owner.disconnect()
        except Exception:
            pass
        try:
            if agent is not None:
                agent.disconnect()
        except Exception:
            pass
        if proc.poll() is None:
            proc.kill()


if __name__ == "__main__":
    raise SystemExit(main())
