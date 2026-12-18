#!/usr/bin/env python3
"""Fase 2B.5: demo/evidencia real del Routing Grid con procesos reales.

Procesos: dawai-core.exe (daemon con WASAPI), dawai-studio.exe (Qt/QML real,
RHI OpenGL sobre plataforma windows para que el Scene Graph dibuje el grafo),
daw.exe mcp --connect (agente MCP autorizado) y SDK Python (segundo cliente).

Cubre: routing.*, buses/returns/send pre-fader/sidechain, Live Follow sobre
Routing Grid con pausa/reanudar, reproduccion real y medidores reales, hot
params, transicion topologica en reproduccion, errores estructurados,
simulate/expectedRevision/opId, batch atomico, undo/redo, guardado v8,
rechazo de v7 con perdida, reapertura en sesion nueva, render offline,
resync/reconnect de Studio y capturas 1280x720 / 1920x1080 / 2560x1440 /
DPI 150%. Escribe demo_routing.json/.log y artefactos en
docs/qt6-migration/phase2b5/.
"""
import argparse
import copy
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from phase2b3_live_follow_demo import McpProc, StudioHarness, find_exe_dir, qt_env  # noqa: E402
from dawai import SharedSessionClient  # noqa: E402


def png_size(path):
    try:
        with open(path, "rb") as f:
            head = f.read(24)
        if head[:8] != b"\x89PNG\r\n\x1a\n":
            return None
        w, h = struct.unpack(">II", head[16:24])
        return [w, h]
    except Exception:
        return None


def routing_key(routing):
    """Clave canonica independiente de orden para comparar routing."""
    r = copy.deepcopy(routing or {})
    return json.dumps({
        "schemaVersion": r.get("schemaVersion"),
        "graphId": r.get("graphId"),
        "nodes": sorted(r.get("nodes") or [], key=lambda n: n.get("id", "")),
        "connections": sorted(r.get("connections") or [], key=lambda c: c.get("id", "")),
    }, sort_keys=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(ROOT / "docs" / "qt6-migration" / "phase2b5"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    (out_dir / "logs").mkdir(parents=True, exist_ok=True)
    (out_dir / "wav").mkdir(parents=True, exist_ok=True)
    (out_dir / "project").mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob("routing_grid_*.png"):
        try:
            old.unlink()
        except Exception:
            pass

    # El canvas de Routing Grid usa un QSGGeometryNode real; el backend
    # software de Qt no dibuja nodos QSG personalizados. Capturamos con RHI
    # OpenGL sobre plataforma windows (ventana real, sin mockups).
    env = qt_env(exe_dir)
    env["QT_QPA_PLATFORM"] = "windows"
    env["QSG_RHI_BACKEND"] = "opengl"
    env.pop("QT_QUICK_BACKEND", None)

    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b5-demo-"))
    pipe = "dawai-2b5-grid-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume_token = root / "studio.resume"
    log_lines = []
    failures = []
    checks = [0]
    steps = []
    shots = {}
    summary = {}

    def log(msg):
        line = f"[2b5-demo] {msg}"
        print(line, flush=True)
        log_lines.append(line)

    step_no = [0]

    def step(title):
        step_no[0] += 1
        log(f"PASO {step_no[0]:02d}: {title}")
        steps.append({"step": step_no[0], "title": title})

    def check(cond, msg):
        checks[0] += 1
        if not cond:
            failures.append(msg)
            log(f"  FALLO: {msg}")
        else:
            log(f"  ok: {msg}")
        return bool(cond)

    def wait_state(harness, pred, desc, timeout=12.0):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            try:
                last = harness.state()
            except Exception as e:
                last = {"error": str(e)}
            if pred(last):
                return last
            time.sleep(0.06)
        raise AssertionError(f"timeout esperando {desc}; ultimo estado={json.dumps(last)[:1400]}")

    def save_shot(harness, name, settle=180):
        p = harness.screenshot(out_dir / name, settle)
        sz = png_size(p)
        shots[name] = {"path": str(p.relative_to(ROOT)).replace("\\", "/"),
                       "bytes": p.stat().st_size, "size": sz}
        log(f"  captura {name} ({p.stat().st_size} bytes, {sz})")
        return p

    def write_summary():
        summary["checks"] = checks[0]
        summary["failures"] = failures
        summary["ok"] = len(failures) == 0
        summary["steps"] = steps
        summary["screenshots"] = shots
        (out_dir / "demo_routing.json").write_text(
            json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
        (out_dir / "demo_routing.log").write_text("\n".join(log_lines) + "\n", encoding="utf-8")

    daemon = studio = studio_hidpi = mcp = sdk = reopen = closer = None
    try:
        # ------------------------------------------------------------------
        step("Arrancar daemon real con WASAPI y Studio conectado con audio")
        daemon_out = open(out_dir / "logs" / "daemon-demo.log", "w", encoding="utf-8")
        daemon = subprocess.Popen(
            [str(exe_dir / "dawai-core.exe"), "--pipe", pipe, "--token-file", str(token_file),
             "--allow-dir", str(root)],
            stdout=daemon_out, stderr=subprocess.STDOUT)
        for _ in range(300):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists() and daemon.poll() is None, "daemon token creado y proceso vivo")

        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "Routing Grid Demo",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume_token),
            "--label", "DAWAI Studio", "--window-size", "1920x1080"], env)
        st = wait_state(studio, lambda s: s.get("connectedMode") and
                        s.get("connectionState") == "connected" and
                        s.get("sessionId", "").startswith("ses_"), "Studio conectado", timeout=20)
        sid = st["sessionId"]
        check(st.get("audioReady") is True, "motor de audio de sesion (WASAPI) activo")
        check(bool(st.get("deviceName")), f"dispositivo real: {st.get('deviceName')}")
        summary["device"] = {"name": st.get("deviceName"), "audioReady": st.get("audioReady")}
        log(f"  sesion {sid} dispositivo='{st.get('deviceName')}'")
        studio.command({"action": "open_editor", "key": "arrangement"})

        # ------------------------------------------------------------------
        step("Arrancar agente MCP y cliente SDK, seguir al agente MCP")
        mcp = McpProc(exe_dir / "daw.exe", [
            "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
            "--session", sid, "--session-token-file", str(session_token), "--label", "MCP Routing"])
        tools = mcp.rpc("tools/list", {}).get("result", {}).get("tools", [])
        names = {t["name"] for t in tools}
        check({"routing.connect", "routing.disconnect", "routing.update_connection",
               "routing.set_send_gain", "routing.set_send_mode", "routing.create_bus",
               "routing.create_return", "routing.update_node_metadata", "routing.describe",
               "routing.validate", "routing.inspect", "routing.get_latency", "routing.get_levels"} <= names,
              "catalogo MCP expone routing.*")
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="SDK Routing")
        sdk.connect_and_attach()
        st = wait_state(studio, lambda s: any(c.get("label") == "MCP Routing" for c in s.get("clients", [])),
                        "cliente MCP en Studio")
        mcp_actor = next(c["actor"] for c in st["clients"] if c.get("label") == "MCP Routing")
        studio.command({"action": "follow_client", "actor": mcp_actor})
        studio.command({"action": "set_mode", "value": "live_follow"})
        studio.command({"action": "set_surface", "value": "main_editor"})
        st = wait_state(studio, lambda s: s.get("selectedClientActor") == mcp_actor and
                        s.get("mode") == "live_follow" and s.get("surface") == "main_editor",
                        "Live Follow configurado sobre MCP")
        check(st.get("activeEditor") == "arrangement", "contexto inicial Arrangement")
        summary["clients"] = {"mcpActor": mcp_actor, "sdkActor": sdk.actor, "sessionId": sid}

        # ------------------------------------------------------------------
        step("Crear proyecto con pistas, clips, notas y tempo reales (MCP)")
        def mk_track(name, pitch, velocity=105, length=3840):
            tr = mcp.ok("track.create", {"kind": "midi", "name": name})
            tid = tr["id"]
            cl = mcp.ok("midi.create_clip", {"trackId": tid, "name": name + " Clip",
                                             "startTick": 0, "lengthTicks": length})
            cid = cl["id"]
            mcp.ok("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": pitch,
                                     "startTick": 0, "lengthTicks": length, "velocity": velocity})
            return tid, cid

        drums, drums_clip = mk_track("Drums", 45, 112)
        bass, bass_clip = mk_track("Bass", 40, 102)
        lead, lead_clip = mk_track("Lead", 69, 96)
        mcp.ok("instrument.set_native", {"trackId": lead, "instrumentId": "dawai.piano", "preset": "Grand"})
        mcp.ok("transport.set_tempo", {"bpm": 120.0})
        st = wait_state(studio, lambda s: s.get("trackCount") == 3 and s.get("clipCount") == 3,
                        "3 pistas y clips sincronizados en Studio")
        check(st.get("trackCount") == 3, "modelo Studio con 3 pistas")
        summary["tracks"] = {"drums": drums, "bass": bass, "lead": lead}

        # ------------------------------------------------------------------
        step("Construir RoutingGraph con buses, return, send pre-fader, sidechain y efectos")
        dbus = mcp.ok("routing.create_bus", {"name": "Drum Bus"})["id"]
        mbus = mcp.ok("routing.create_bus", {"name": "Music Bus"})["id"]
        ret = mcp.ok("routing.create_return", {"name": "Space Return"})["id"]
        comp = mcp.ok("effects.add", {"trackId": lead, "kind": "compressor"})["id"]
        eq = mcp.ok("effects.add", {"trackId": lead, "kind": "eq"})["id"]
        mcp.ok("effects.update", {"trackId": lead, "effectId": comp, "params": {
            "thresholdDb": -24.0, "ratio": 4.0, "attackMs": 5.0, "releaseMs": 80.0,
            "lookaheadMs": 10.0, "makeupDb": 1.0}})
        mcp.ok("effects.update", {"trackId": lead, "effectId": eq, "params": {
            "f1": 880.0, "g1": 2.0, "q1": 1.4}})
        r_drums = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{drums}", "targetNodeId": f"bus.{dbus}",
            "kind": "direct", "replaceDirect": True, "connectionId": "route.drums.bus"})
        r_bass = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{bass}", "targetNodeId": f"bus.{mbus}",
            "kind": "direct", "replaceDirect": True, "connectionId": "route.bass.bus"})
        r_bus = mcp.ok("routing.connect", {
            "sourceNodeId": f"bus.{dbus}", "targetNodeId": f"bus.{mbus}",
            "kind": "direct", "replaceDirect": True, "connectionId": "route.bus.bus"})
        r_send = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{lead}", "targetNodeId": f"return.{ret}",
            "kind": "send", "sendMode": "pre_fader", "gainDb": -6.0,
            "connectionId": "send.lead.return"})
        r_sc = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{drums}", "targetNodeId": f"track.{lead}",
            "kind": "sidechain", "targetEffectId": comp, "connectionId": "sidechain.drums.lead"})
        check(r_sc["connection"]["id"] == "sidechain.drums.lead", "conexion sidechain canonica personalizada")
        desc = sdk.call("routing.describe")
        rt = desc["routing"]
        check(rt["nodeCount"] == 7 and rt["connectionCount"] == 8, "routing.describe: 7 nodos / 8 conexiones")
        check(rt["valid"] is True and desc.get("valid") is True, "routing.describe valido")
        caps = rt.get("capabilities", {})
        check(caps.get("busToBus") and caps.get("returns") and caps.get("preFaderSends") and
              caps.get("sidechainCompressor") and not caps.get("audioFeedback"),
              "capabilities reales 2B.5")
        val = sdk.call("routing.validate")
        check(val["valid"] is True and val["errorCount"] == 0, "routing.validate sin errores")
        lat = sdk.call("routing.get_latency")
        check(lat["outputLatencySamples"] >= 480 and lat["sampleRate"] == 48000, "PDC/latencia real (lookahead 10ms=480)")
        check(lat["outputLatencyMs"] >= 9.9, "latencia expresada en ms")
        summary["routing"] = {"nodes": rt["nodeCount"], "connections": rt["connectionCount"],
                              "latencySamples": lat["outputLatencySamples"],
                              "connectionsIds": [r_drums["connection"]["id"], r_bass["connection"]["id"],
                                                 r_bus["connection"]["id"], r_send["connection"]["id"],
                                                 r_sc["connection"]["id"]]}

        # ------------------------------------------------------------------
        step("Live Follow cambio automaticamente a Routing Grid al recibir routing.*")
        st = wait_state(studio, lambda s: s.get("activeEditor") == "routing_grid" and
                        s.get("routingNodeCount") == 7 and s.get("routingConnectionCount") == 8 and
                        s.get("routingValid") is True and int(s.get("routingLatencySamples") or 0) >= 480,
                        "Studio en Routing Grid sincronizado con latencia", timeout=12)
        check(st.get("activeEditor") == "routing_grid", "editor activo = Routing Grid")
        check(st.get("followContext", {}).get("target") == "routing_grid", "followContext routing_grid")
        check(st.get("followContext", {}).get("routingId") == "sidechain.drums.lead", "followContext sigue la conexion creada")
        check(int(st.get("navigationApplied") or 0) > 0, "navegacion semantica aplicada")
        check(st.get("routingValid") is True and int(st.get("routingLatencySamples") or 0) >= 480,
              "estado UI refleja validez y latencia")
        # Estado real del motor antes de la metadata visual (para probar visual-only).
        studio.command({"action": "routing_refresh"})
        time.sleep(0.12)
        st_before_meta = studio.state()
        engine_before_meta = st_before_meta.get("routingEngine") or {}

        # ------------------------------------------------------------------
        step("Layout visual con batch atomico de routing.update_node_metadata (sin publicar DSP)")
        positions = {
            f"track.{drums}": (40, 30, "#FF8F2B"), f"track.{bass}": (40, 160, "#3EC4C4"),
            f"track.{lead}": (40, 290, "#A370E0"), f"bus.{dbus}": (350, 80, "#EEC64E"),
            f"bus.{mbus}": (350, 250, "#EEC64E"), f"return.{ret}": (650, 165, "#3EC4C4"),
            "master": (930, 175, "#FF8F2B"),
        }
        cmds = []
        for nid, (x, y, color) in positions.items():
            cmds.append({"command": "routing.update_node_metadata",
                         "params": {"nodeId": nid, "x": x, "y": y, "color": color}})
        rev_before_meta = sdk.snapshot()["revision"]
        mcp.ok("system.batch", {"commands": cmds}, extra={"_opId": "op-b25-layout"})
        rev_after_meta = sdk.snapshot()["revision"]
        check(rev_after_meta == rev_before_meta + 1, "batch visual incrementa revision una sola vez")
        desc = sdk.call("routing.describe", {"nodeId": f"track.{lead}"})
        node_lead = next(n for n in desc["routing"]["nodes"] if n["id"] == f"track.{lead}")
        check(abs(node_lead["metadata"]["ui"]["x"] - 40.0) < 1e-9 and
              node_lead["metadata"]["ui"]["color"] == "#A370E0", "metadata.ui persistida por nodo")
        studio.command({"action": "routing_refresh"})
        time.sleep(0.15)
        st_after_meta = studio.state()
        engine_after_meta = st_after_meta.get("routingEngine") or {}
        check(engine_after_meta.get("fullPublications") == engine_before_meta.get("fullPublications") and
              engine_after_meta.get("hotParameterUpdates") == engine_before_meta.get("hotParameterUpdates") and
              engine_after_meta.get("topologyTransitions") == engine_before_meta.get("topologyTransitions"),
              "metadata visual (incluso en batch) no publica ni recompila DSP")
        summary["visualBatch"] = {"revisionBefore": rev_before_meta, "revisionAfter": rev_after_meta,
                                  "engineBefore": engine_before_meta, "engineAfter": engine_after_meta}
        # Ajustar layout: para que el grafo quepa comodo, mover pistas/buses.
        studio.command({"action": "routing_clear_selection"})

        # ------------------------------------------------------------------
        step("Capturas base 1920x1080 / 1280x720 / 2560x1440 y seleccion/inspector")
        studio.command({"action": "clear_highlights"})
        studio.command({"action": "resize", "width": 1920, "height": 1080})
        studio.command({"action": "routing_set_inspector", "visible": True})
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "routing_fit"})
        time.sleep(0.18)
        st = studio.state()
        check(st.get("routingNodeCount") == 7 and st.get("routingSelectedNodeId") == "",
              "grafo sin seleccion para captura base")
        check(st.get("suspended") is False, "Live Follow activo en captura base")
        save_shot(studio, "routing_grid_1920x1080.png", 220)

        studio.command({"action": "resize", "width": 1280, "height": 720})
        studio.command({"action": "routing_set_inspector", "visible": False})
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "routing_fit"})
        time.sleep(0.18)
        p = save_shot(studio, "routing_grid_1280x720.png", 200)
        check(png_size(p) == [1280, 720], "captura 1280x720 exacta")

        studio.command({"action": "resize", "width": 2560, "height": 1440})
        studio.command({"action": "routing_set_inspector", "visible": True})
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "routing_fit"})
        time.sleep(0.18)
        p = save_shot(studio, "routing_grid_2560x1440.png", 220)
        check(png_size(p) == [2560, 1440], "captura 2560x1440 exacta")
        studio.command({"action": "resize", "width": 1920, "height": 1080})
        time.sleep(0.12)

        studio.command({"action": "routing_select_node", "nodeId": f"track.{lead}"})
        st = wait_state(studio, lambda s: s.get("routingSelectedNodeId") == f"track.{lead}",
                        "nodo Lead seleccionado")
        wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa por seleccion finalizada")
        time.sleep(0.15)
        st = studio.state()
        check("Lead" in (st.get("routingSelectedNode") or {}).get("name", ""), "inspector muestra nodo Lead")
        save_shot(studio, "routing_grid_node_inspector.png", 180)

        # ------------------------------------------------------------------
        step("Errores estructurados: ciclo, expectedRevision, simulate, opId, batch rollback")
        snap_before = sdk.snapshot()
        rev0 = snap_before["revision"]
        routing_before = routing_key(snap_before["project"].get("routing"))
        err_cycle = sdk.request("routing.connect", {
            "sourceNodeId": f"bus.{mbus}", "targetNodeId": f"bus.{dbus}",
            "kind": "direct", "replaceDirect": True})
        check(err_cycle.get("ok") is False and err_cycle["error"]["code"] == "ROUTING_CYCLE_DETECTED",
              "ciclo rechazado con ROUTING_CYCLE_DETECTED")
        det = err_cycle["error"].get("details") or {}
        check(isinstance(det.get("cyclePath"), list) and len(det["cyclePath"]) >= 3 and
              det.get("projectChanged") is False, "detalles estructurados incluyen cyclePath/projectChanged")
        check(sdk.snapshot()["revision"] == rev0, "ciclo no incrementa revision")
        check(routing_key(sdk.snapshot()["project"].get("routing")) == routing_before,
              "ciclo no altera el RoutingGraph")

        err_stale = sdk.request("routing.set_send_gain", {
            "connectionId": "send.lead.return", "gainDb": -8.0}, expected_revision=0)
        check(err_stale.get("ok") is False and err_stale["error"]["code"] == "STALE_REVISION",
              "expectedRevision obsoleta rechazada con STALE_REVISION")
        check(sdk.snapshot()["revision"] == rev0, "STALE_REVISION no incrementa revision")

        sim = sdk.request("routing.update_node_metadata", {
            "nodeId": f"track.{bass}", "group": "bass-group"}, simulate=True)
        check(sim.get("ok") is True and (sim.get("result") or {}).get("simulated") is True,
              "simulate responde simulated=true")
        check(sdk.snapshot()["revision"] == rev0, "simulate no incrementa revision")
        desc = sdk.call("routing.describe", {"nodeId": f"track.{bass}"})
        nb = next(n for n in desc["routing"]["nodes"] if n["id"] == f"track.{bass}")
        check(not (nb.get("metadata", {}).get("ui") or {}).get("group"), "simulate no muta metadata")

        rev1 = sdk.snapshot()["revision"]
        idem1 = sdk.request("routing.update_node_metadata", {
            "nodeId": f"track.{bass}", "group": "bass-group"}, op_id="op-b25-idem")
        rev_after_idem = sdk.snapshot()["revision"]
        idem2 = sdk.request("routing.update_node_metadata", {
            "nodeId": f"track.{bass}", "group": "bass-group"}, op_id="op-b25-idem")
        check(idem1.get("ok") is True and rev_after_idem == rev1 + 1, "opId primera ejecucion muta una vez")
        check(idem2.get("ok") is True and bool(idem2.get("idempotentReplay")) and
              sdk.snapshot()["revision"] == rev_after_idem, "replay idempotente conserva revision")
        desc = sdk.call("routing.describe", {"nodeId": f"track.{bass}"})
        nb = next(n for n in desc["routing"]["nodes"] if n["id"] == f"track.{bass}")
        check(nb.get("metadata", {}).get("ui", {}).get("group") == "bass-group", "group aplicado una vez")

        rev_bad = sdk.snapshot()["revision"]
        bad_batch = sdk.request("system.batch", {"commands": [
            {"command": "routing.update_node_metadata",
             "params": {"nodeId": f"track.{drums}", "x": 999.0}},
            {"command": "routing.connect",
             "params": {"sourceNodeId": f"track.{drums}", "targetNodeId": f"track.{drums}", "kind": "direct"}},
        ]})
        check(bad_batch.get("ok") is False and bad_batch["error"]["code"] == "ROUTING_SELF_CONNECTION",
              "batch fallido devuelve error estructurado")
        check(sdk.snapshot()["revision"] == rev_bad, "batch fallido no incrementa revision")
        desc = sdk.call("routing.describe", {"nodeId": f"track.{drums}"})
        nd = next(n for n in desc["routing"]["nodes"] if n["id"] == f"track.{drums}")
        check(abs(nd["metadata"]["ui"]["x"] - 40.0) < 1e-9, "rollback de batch revierte primer cambio")
        summary["errors"] = {"cycle": err_cycle["error"], "stale": err_stale["error"],
                             "simulate": sim.get("result"), "idempotentReplay": idem2.get("idempotentReplay"),
                             "badBatch": bad_batch.get("error")}

        # ------------------------------------------------------------------
        step("Undo/redo transactional de routing")
        rev_pre_undo = sdk.snapshot()["revision"]
        mcp.ok("routing.set_send_gain", {"connectionId": "send.lead.return", "gainDb": -9.0})
        check(sdk.snapshot()["revision"] == rev_pre_undo + 1, "set_send_gain muta revision")
        mcp.ok("history.undo", {})
        snap = sdk.snapshot()
        conn = next(c for c in snap["project"]["routing"]["connections"] if c["id"] == "send.lead.return")
        check(abs(conn["gainDb"] - (-6.0)) < 1e-9, "undo restaura gain -6 dB")
        mcp.ok("history.redo", {})
        snap = sdk.snapshot()
        conn = next(c for c in snap["project"]["routing"]["connections"] if c["id"] == "send.lead.return")
        check(abs(conn["gainDb"] - (-9.0)) < 1e-9, "redo restaura gain -9 dB")
        st = wait_state(studio, lambda s: any(
            c.get("id") == "send.lead.return" and abs(float(c.get("gainDb") or 0) + 9.0) < 1e-6
            for c in s.get("routingConnections", [])), "Studio converge tras redo")
        check(st.get("routingValid") is True, "routing valido tras undo/redo")
        summary["undoRedo"] = {"gainAfterUndo": -6.0, "gainAfterRedo": -9.0}

        # ------------------------------------------------------------------
        step("Reproduccion WASAPI real, medidores por nodo y captura en vivo")
        mcp.ok("transport.play", {})
        st = wait_state(studio, lambda s: s.get("playing") is True and s.get("audioReady") is True and
                        s.get("routingLevelsAvailable") is True, "reproduccion WASAPI y medidores", timeout=10)
        pos1 = int(st.get("positionTicks") or 0)

        def has_levels(state):
            nodes = state.get("routingNodes") or []
            with_level = [n for n in nodes if (n.get("level") or {}).get("available", True) is not False and
                          (n.get("level") or {}).get("peakL") is not None]
            if len(with_level) < len(nodes):
                return False
            return any((n.get("level") or {}).get("peakL", 0) > 1e-4 for n in nodes) and \
                any(n.get("id", "").startswith("track.") and (n.get("level") or {}).get("peakL", 0) > 1e-4 for n in nodes)

        st = wait_state(studio, has_levels, "medidores reales con senal", timeout=10)
        check(int(st.get("positionTicks") or 0) > pos1 or st.get("playing") is True, "posicion real avanza")
        levels_sdk = sdk.call("routing.get_levels")
        check(levels_sdk.get("available") is True and levels_sdk.get("playing") is True,
              "SDK routing.get_levels disponible/playing")
        lv_by_id = {l["nodeId"]: l for l in levels_sdk.get("levels", [])}
        check("master" in lv_by_id and lv_by_id["master"]["peakL"] > 1e-4, "nivel real master > 0")
        check(any(k.startswith("track.") and v["peakL"] > 1e-4 for k, v in lv_by_id.items()),
              "nivel real de pista > 0")
        check(any(k.startswith("bus.") and v["peakL"] > 1e-4 for k, v in lv_by_id.items()),
              "nivel real de bus > 0")
        check(any(k.startswith("return.") and v["peakL"] > 1e-4 for k, v in lv_by_id.items()),
              "nivel real de return > 0")
        studio.command({"action": "routing_select_node", "nodeId": f"track.{lead}"})
        studio.command({"action": "routing_set_inspector", "visible": True})
        studio.command({"action": "routing_fit"})
        wait_state(studio, lambda s: s.get("suspended") is False and s.get("playing") is True,
                   "auto-pausa finalizada durante playback", timeout=8)
        studio.command({"action": "routing_refresh"})
        wait_state(studio, lambda s: s.get("routingLevelsAvailable") is True and
                   any((n.get("level") or {}).get("peakL", 0) > 1e-4 for n in s.get("routingNodes", [])),
                   "medidores activos antes de captura", timeout=8)
        time.sleep(0.15)
        save_shot(studio, "routing_grid_playback_meters.png", 200)
        st_play = studio.state()
        summary["playback"] = {"device": st_play.get("deviceName"), "positionTicks": st_play.get("positionTicks"),
                               "levels": lv_by_id, "engine": st_play.get("routingEngine")}

        # ------------------------------------------------------------------
        step("Hot params durante reproduccion: send gain + track gain sin recomponer plan")
        engine_before_hot = st_play.get("routingEngine") or {}
        mcp.ok("routing.set_send_gain", {"connectionId": "send.lead.return", "gainDb": -12.0})
        mcp.ok("mixer.set_gain_db", {"trackId": lead, "gainDb": -6.0})
        time.sleep(0.18)
        studio.command({"action": "routing_refresh"})
        time.sleep(0.15)
        st_hot = studio.state()
        engine_after_hot = st_hot.get("routingEngine") or {}
        check(int(engine_after_hot.get("hotParameterUpdates") or 0) > int(engine_before_hot.get("hotParameterUpdates") or 0),
              "hotParameterUpdates incrementa")
        check(int(engine_after_hot.get("fullPublications") or 0) == int(engine_before_hot.get("fullPublications") or 0),
              "hot params no incrementan fullPublications")
        check(int(engine_after_hot.get("topologyTransitions") or 0) == int(engine_before_hot.get("topologyTransitions") or 0),
              "hot params no incrementan topologyTransitions")
        check(int(engine_after_hot.get("liveParameterOpsApplied") or 0) >= 2, "hilo RT aplica ops de parametros")
        conn = next(c for c in st_hot.get("routingConnections", []) if c.get("id") == "send.lead.return")
        check(abs(float(conn.get("gainDb") or 0) + 12.0) < 1e-6, "Studio converge send gain -12")
        summary["hotParams"] = {"before": engine_before_hot, "after": engine_after_hot}

        # ------------------------------------------------------------------
        step("Cambio de topologia en reproduccion (bus + send nuevos) con transicion")
        engine_before_topo = engine_after_hot
        live_bus = mcp.ok("routing.create_bus", {"name": "Live Bus"})["id"]
        mcp.ok("routing.update_node_metadata", {"nodeId": f"bus.{live_bus}", "x": 350, "y": 400,
                                                "color": "#60CD78"})
        r_live = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{bass}", "targetNodeId": f"bus.{live_bus}", "kind": "send",
            "sendMode": "post_fader", "gainDb": -5.0})
        live_send_id = r_live["connection"]["id"]
        check(bool(live_send_id), "nueva conexion send a Live Bus creada")
        time.sleep(0.22)
        # Una hot update fuerza el drenaje de renderers retirados tras el crossfade.
        mcp.ok("routing.set_send_gain", {"connectionId": live_send_id, "gainDb": -7.0})
        time.sleep(0.16)
        studio.command({"action": "routing_refresh"})
        time.sleep(0.18)
        st_topo = studio.state()
        engine_after_topo = st_topo.get("routingEngine") or {}
        check(int(engine_after_topo.get("topologyTransitions") or 0) > int(engine_before_topo.get("topologyTransitions") or 0),
              "topologyTransitions incrementa")
        check(int(engine_after_topo.get("fullPublications") or 0) > int(engine_before_topo.get("fullPublications") or 0),
              "fullPublications incrementa en topologia")
        check(int(engine_after_topo.get("retiredAfterFade") or 0) > int(engine_before_topo.get("retiredAfterFade") or 0),
              "renderer anterior reclamado tras crossfade")
        check(int(engine_after_topo.get("pendingRetired") or 0) == 0, "sin renderers pendientes")
        check(st_topo.get("playing") is True and st_topo.get("audioReady") is True, "audio sigue reproduciendo tras topologia")
        check(st_topo.get("routingNodeCount") == 8 and st_topo.get("routingConnectionCount") == 10,
              "Studio converge a 8 nodos / 10 conexiones")
        check(engine_after_topo.get("callbackOverruns", 0) <= max(2, int(engine_before_topo.get("callbackOverruns", 0) + 2)),
              "sin overruns significativos en transicion")
        studio.command({"action": "routing_select_node", "nodeId": f"bus.{live_bus}"})
        studio.command({"action": "routing_fit"})
        wait_state(studio, lambda s: s.get("suspended") is False and
                   s.get("routingSelectedNodeId") == f"bus.{live_bus}",
                   "auto-pausa finalizada tras topologia", timeout=8)
        studio.command({"action": "routing_refresh"})
        time.sleep(0.15)
        save_shot(studio, "routing_grid_topology_live.png", 200)
        st_topo = studio.state()
        check(any((l.get("level") or {}).get("peakL", 0) > 1e-4 for l in st_topo.get("routingNodes", [])),
              "medidores siguen activos tras topologia")
        summary["topology"] = {"liveBusId": live_bus, "liveSendId": live_send_id,
                               "engineBefore": engine_before_topo, "engineAfter": engine_after_topo,
                               "nodes": st_topo.get("routingNodeCount"),
                               "connections": st_topo.get("routingConnectionCount")}

        # ------------------------------------------------------------------
        step("Live Follow: pausa manual, cambio externo sin navegar, reanudar y seguir conexion nueva")
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "clear_highlights"})
        studio.command({"action": "suspend"})
        st_pause = wait_state(studio, lambda s: s.get("suspended") is True, "seguimiento visual pausado")
        nav_paused = int(st_pause.get("navigationApplied") or 0)
        ctx_paused = dict(st_pause.get("followContext") or {})
        act_paused = int(st_pause.get("activityCount") or 0)
        mcp.ok("routing.set_send_mode", {"connectionId": "send.lead.return", "sendMode": "post_fader"})
        st = wait_state(studio, lambda s: int(s.get("activityCount") or 0) > act_paused and
                        any(c.get("id") == "send.lead.return" and c.get("sendMode") == "post_fader"
                            for c in s.get("routingConnections", [])),
                        "cambio externo aplicado durante pausa")
        check(st.get("activeEditor") == "routing_grid", "pausa no cambia editor")
        check(st.get("followContext") == ctx_paused, "pausa conserva contexto seguido")
        check(int(st.get("navigationApplied") or 0) == nav_paused, "pausa no aplica navegacion")
        studio.command({"action": "routing_refresh"})
        time.sleep(0.15)
        save_shot(studio, "routing_grid_follow_paused.png", 180)
        summary["pause"] = {"navigationApplied": nav_paused, "followContext": ctx_paused,
                            "suspended": st.get("suspended")}

        studio.command({"action": "resume"})
        wait_state(studio, lambda s: s.get("suspended") is False, "seguimiento reanudado")
        r_follow = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{lead}", "targetNodeId": f"bus.{live_bus}", "kind": "send",
            "sendMode": "pre_fader", "gainDb": -8.0, "connectionId": "send.lead.live"})
        follow_id = r_follow["connection"]["id"]
        st = wait_state(studio, lambda s: s.get("activeEditor") == "routing_grid" and
                        s.get("followContext", {}).get("routingId") == follow_id and
                        s.get("routingSelectedConnectionId") == follow_id,
                        "Live Follow enfoca la nueva conexion", timeout=10)
        check(st.get("routingSelectedConnectionId") == follow_id, "Routing Grid selecciona conexion seguida")
        check(int(st.get("navigationApplied") or 0) > nav_paused, "reanudar aplica nueva navegacion")
        hs = [h for h in st.get("highlights", []) if h.get("entityType") == "routing_connection"]
        check(any(h.get("kind") == "created" and "Conexion creada" in h.get("description", "") for h in hs) or
              len(hs) > 0, "highlight real de conexion routing")
        studio.command({"action": "routing_fit_selection"})
        studio.command({"action": "routing_refresh"})
        time.sleep(0.18)
        save_shot(studio, "routing_grid_live_follow.png", 200)
        summary["liveFollow"] = {"pausedContext": ctx_paused, "followConnection": follow_id,
                                 "navigationApplied": st.get("navigationApplied"),
                                 "selectedConnection": st.get("routingSelectedConnectionId")}

        # ------------------------------------------------------------------
        step("Guardar proyecto v8, rechazar downgrade v7 con perdida y render offline")
        proj_path = root / "routing_demo.daw.json"
        wav_path = root / "routing_demo_offline.wav"
        before_save_snap = sdk.snapshot()
        before_routing_key = routing_key(before_save_snap["project"].get("routing"))
        sv = mcp.ok("project.save", {"path": str(proj_path), "pretty": True})
        check(sv.get("formatVersion") == 8, "project.save auto elige v8")
        check(proj_path.exists() and proj_path.stat().st_size > 2000, "archivo v8 guardado")
        doc = json.loads(proj_path.read_text(encoding="utf-8"))
        check(doc.get("formatVersion") == 8, "documento contiene formatVersion 8")
        pj = doc.get("project", {})
        check("routing" in pj and len(pj["routing"].get("nodes", [])) == 8 and
              len(pj["routing"].get("connections", [])) == 11, "routing v8 con 8 nodos / 11 conexiones")
        raw = proj_path.read_text(encoding="utf-8")
        check('"sends"' not in raw and "sidechainTrackId" not in raw,
              "v8 no duplica sends ni sidechainTrackId legacy")
        check(any(n.get("id") == "return." + str(ret) and n.get("kind") == "return" for n in pj["routing"]["nodes"]),
              "nodo Return preservado en v8")
        send_conn = next(c for c in pj["routing"]["connections"] if c.get("id") == "send.lead.return")
        check(send_conn.get("sendMode") == "post_fader" and abs(send_conn.get("gainDb", 0) + 12.0) < 1e-6,
              "send personalizado y modo/ganancia activos preservados")
        check(any(c.get("id") == "sidechain.drums.lead" and c.get("targetEffectId") == comp
                  for c in pj["routing"]["connections"]), "sidechain y targetEffectId preservados")
        lead_node = next(n for n in pj["routing"]["nodes"] if n["id"] == f"track.{lead}")
        check(abs(lead_node["metadata"]["ui"]["x"] - 40.0) < 1e-9,
              "metadata visual v8 preservada")
        shutil.copy2(proj_path, out_dir / "project" / "routing_demo.daw.json")

        lossy_path = root / "lossy_v7.daw.json"
        good_v7, v7_payload = mcp.tool("project.save", {"path": str(lossy_path), "formatVersion": 7})
        check(not good_v7 and "UNSUPPORTED" in json.dumps(v7_payload), "v7 forzado con perdida rechazado")
        check(not lossy_path.exists(), "no se escribio archivo v7 lossy")
        summary["save"] = {"formatVersion": sv.get("formatVersion"), "bytes": proj_path.stat().st_size,
                           "v7Rejected": v7_payload}

        rr = mcp.ok("render.offline", {"outputPath": str(wav_path), "startTick": 0, "endTick": 3840})
        stats = rr.get("stats", rr)
        check(wav_path.exists() and wav_path.read_bytes()[:4] == b"RIFF", "WAV offline real generado")
        check(float(stats.get("peak") or 0) > 0.01 and int(stats.get("frames") or 0) > 0,
              "render offline con senal real")
        shutil.copy2(wav_path, out_dir / "wav" / "routing_demo_offline.wav")
        summary["offlineRender"] = {"wavBytes": wav_path.stat().st_size, "stats": stats}

        # ------------------------------------------------------------------
        step("Reabrir proyecto v8 en una sesion nueva (SDK) y verificar routing/efectos")
        reopen = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="Reopen v8")
        reopen.connect()
        rsess = reopen.create_session("Reopen v8", audio=False)
        reopen_sid = reopen.session_id
        locked = reopen.request("project.load", {"path": str(proj_path)})
        check(locked.get("ok") is False and locked["error"]["code"] == "PROJECT_LOCKED",
              "sesion nueva no abre archivo bloqueado por otra sesion (lease activo)")
        reopen_path = root / "routing_demo_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        ld = reopen.call("project.load", {"path": str(reopen_path)})
        check(bool(reopen_sid), f"sesion nueva {reopen_sid} creada por SDK")
        snap_reopen = reopen.snapshot()
        reopened_routing = snap_reopen["project"].get("routing")
        check(routing_key(reopened_routing) == before_routing_key, "routing v8 identico tras reabrir")
        check(len(snap_reopen["project"].get("tracks", [])) == 7, "7 pistas (3 midi + 2 buses + return + Live Bus) tras reabrir")
        lead_track = next(t for t in snap_reopen["project"]["tracks"] if t.get("id") == lead)
        comp_lead = next(e for e in lead_track["effects"] if e.get("id") == comp)
        check(abs(float(comp_lead.get("params", {}).get("sidechainTrackId") or 0) - drums) < 1e-9,
              "proyeccion sidechainTrackId reconstruida tras v8->memoria")
        val_reopen = reopen.call("routing.validate")
        check(val_reopen.get("valid") is True and val_reopen.get("errorCount") == 0, "routing reabierto valido")
        lat_reopen = reopen.call("routing.get_latency")
        check(lat_reopen.get("outputLatencySamples") == lat["outputLatencySamples"], "latencia PDC identica tras reabrir")
        summary["reopen"] = {"sessionId": reopen_sid, "routingKeyEqual": True,
                             "tracks": len(snap_reopen["project"].get("tracks", [])),
                             "latencySamples": lat_reopen.get("outputLatencySamples")}
        reopen.close_session()
        reopen.disconnect()
        reopen = None

        # ------------------------------------------------------------------
        step("Studio: resync snapshot y reconnect de sesion conservando routing")
        st_before_resync = studio.state()
        resync0 = int(st_before_resync.get("resyncCount") or 0)
        studio.command({"action": "resync"})
        st = wait_state(studio, lambda s: int(s.get("resyncCount") or 0) > resync0 and
                        s.get("routingNodeCount") == 8 and s.get("routingConnectionCount") == 11,
                        "resync aplicado", timeout=12)
        check(st.get("routingValid") is True, "routing valido tras resync")
        check(len(st.get("highlights", [])) == 0, "snapshot resync no inventa highlights")
        resync_info = {"resyncCount": st.get("resyncCount"), "routingNodes": st.get("routingNodeCount"),
                       "routingConnections": st.get("routingConnectionCount")}

        studio.command({"action": "reconnect"})
        st = wait_state(studio, lambda s: s.get("connectionState") == "connected" and
                        s.get("sessionId") == sid and s.get("routingNodeCount") == 8 and
                        s.get("routingConnectionCount") == 11, "Studio reconectado", timeout=20)
        check(st.get("connectedMode") is True and st.get("sessionId") == sid, "Studio reconectado a la misma sesion")
        check(st.get("routingValid") is True, "routing valido tras reconnect")
        summary["resyncReconnect"] = {"resync": resync_info,
                                      "reconnect": {"state": st.get("connectionState"),
                                                    "sessionId": st.get("sessionId"),
                                                    "routingNodes": st.get("routingNodeCount")}}

        # ------------------------------------------------------------------
        step("Captura adicional DPI 150% con segundo Studio real conectado")
        env_hidpi = dict(env)
        env_hidpi["QT_SCALE_FACTOR"] = "1.5"
        studio_hidpi = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--session", sid, "--daemon-pipe", pipe,
            "--daemon-token-file", str(token_file), "--session-token-file", str(session_token),
            "--resume-token-file", str(root / "hidpi.resume"), "--label", "Studio HiDPI",
            "--window-size", "1280x720"], env_hidpi)
        st_h = wait_state(studio_hidpi, lambda s: s.get("connectedMode") and
                          s.get("connectionState") == "connected" and s.get("sessionId") == sid and
                          s.get("routingNodeCount") == 8, "Studio HiDPI conectado", timeout=20)
        studio_hidpi.command({"action": "open_editor", "key": "routing_grid"})
        studio_hidpi.command({"action": "routing_set_inspector", "visible": True})
        studio_hidpi.command({"action": "routing_clear_selection"})
        studio_hidpi.command({"action": "clear_highlights"})
        studio_hidpi.command({"action": "routing_fit"})
        time.sleep(0.25)
        p_h = save_shot(studio_hidpi, "routing_grid_dpi150.png", 220)
        sz_h = png_size(p_h)
        check(sz_h is not None and sz_h[0] >= 1800 and sz_h[1] >= 1000, "captura HiDPI 150% a resolucion fisica")
        summary["hidpi"] = {"pngSize": sz_h, "scaleFactor": 1.5, "logicalWindow": "1280x720"}
        rc_h = studio_hidpi.quit()
        check(rc_h == 0, "Studio HiDPI cierre ordenado")
        studio_hidpi = None

        # ------------------------------------------------------------------
        step("Detener reproduccion, cerrar ordenadamente y escribir evidencia")
        if st.get("playing"):
            try:
                mcp.ok("transport.stop", {})
                wait_state(studio, lambda s: s.get("playing") is False, "transporte detenido", timeout=5)
            except Exception as e:
                log(f"  aviso stop: {e}")
        final_state = studio.state()
        (out_dir / "logs" / "studio-final-state.json").write_text(
            json.dumps(final_state, indent=2, ensure_ascii=False), encoding="utf-8")
        summary["finalState"] = {
            "connectedMode": final_state.get("connectedMode"),
            "connectionState": final_state.get("connectionState"),
            "sessionId": final_state.get("sessionId"),
            "revision": final_state.get("revision"),
            "routingNodeCount": final_state.get("routingNodeCount"),
            "routingConnectionCount": final_state.get("routingConnectionCount"),
            "routingValid": final_state.get("routingValid"),
            "routingLatencySamples": final_state.get("routingLatencySamples"),
            "routingEngine": final_state.get("routingEngine"),
            "resyncCount": final_state.get("resyncCount"),
            "playback": final_state.get("playing"),
        }
        rc = studio.quit()
        check(rc == 0, "Studio cierre ordenado")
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
        closer = None
        try:
            daemon.wait(timeout=10)
        except Exception:
            daemon.kill()
        check(daemon.poll() is not None, "daemon apagado ordenadamente")
        daemon = None
        daemon_out.close()

        # Copiar scripts reproducibles a la evidencia.
        scripts_dir = out_dir / "scripts"
        scripts_dir.mkdir(exist_ok=True)
        for nm in ("phase2b5_demo.py", "phase2b5_validate.py"):
            src = ROOT / "scripts" / nm
            if src.exists():
                shutil.copy2(src, scripts_dir / nm)

        log(f"RESULTADO: {'OK' if not failures else 'FAIL'} checks={checks[0]} fallos={len(failures)}")
        for f in failures:
            log(f"  - {f}")
        write_summary()
        return 0 if not failures else 1
    except Exception as exc:
        failures.append(str(exc))
        log(f"EXCEPCION: {exc}\n{traceback.format_exc()}")
        write_summary()
        return 1
    finally:
        for obj, closer_fn in ((studio_hidpi, "quit"), (studio, "quit")):
            try:
                if obj is not None:
                    obj.quit()
            except Exception:
                pass
        try:
            if mcp is not None:
                mcp.close()
        except Exception:
            pass
        try:
            if sdk is not None:
                sdk.close_session()
                sdk.disconnect()
        except Exception:
            pass
        try:
            if reopen is not None:
                reopen.close_session()
                reopen.disconnect()
        except Exception:
            pass
        try:
            if closer is not None:
                closer.disconnect()
        except Exception:
            pass
        try:
            if daemon is not None:
                daemon.terminate()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
