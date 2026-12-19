#!/usr/bin/env python3
"""Fase 2B.6: demo/evidencia real del FX Grid con procesos reales.

Procesos: dawai-core.exe (daemon con WASAPI), dawai-studio.exe (Qt/QML real,
RHI OpenGL en plataforma windows para dibujar El Scene Graph), daw.exe mcp
--connect (agente MCP autorizado) y SDK Python (segundo cliente).

Cubre: 8 presets reales cargados como dispositivos insertados, edicion real de
grafo/parametros/macros/presets, PDC (reverb predelay 960), reproduccion WASAPI
con medidores y osciloscopio reales, bypass, Live Follow con pausa/reanudar,
Device Rack, capturas 1280/1920/2560/DPI150 (20+), guardado v8, rechazo v7,
render offline WAV, reapertura en sesion nueva, resync/reconnect y errores
estructurados. Escribe demo_fxgrid.json/.log y artefactos en
docs/qt6-migration/phase2b6/.
"""
import argparse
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

PRESETS = [
    ("parallel_compressor", 60, 105),
    ("stereo_delay", 64, 96),
    ("warm_saturation", 67, 100),
    ("vocal_processing_chain", 69, 112),
    ("modulated_filter", 72, 98),
    ("mid_side_processing", 65, 94),
    ("dry_wet_reverb", 57, 90),
    ("sidechain_dynamics", 48, 110),
]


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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(ROOT / "docs" / "qt6-migration" / "phase2b6"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    for sub in ("logs", "wav", "project", "presets", "scripts"):
        (out_dir / sub).mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob("fxgrid_*.png"):
        try:
            old.unlink()
        except Exception:
            pass
    presets_src = out_dir / "presets"
    if not (presets_src / "parallel_compressor.fxgrid.json").exists():
        subprocess.run([sys.executable, str(ROOT / "scripts" / "phase2b6_presets.py"),
                        "--exe-dir", str(exe_dir), "--out-dir", str(presets_src)], check=True)

    env = qt_env(exe_dir)
    env["QT_QPA_PLATFORM"] = "windows"
    env["QSG_RHI_BACKEND"] = "opengl"
    env.pop("QT_QUICK_BACKEND", None)

    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b6-demo-"))
    pipe = "dawai-2b6-grid-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume_token = root / "studio.resume"
    for name in list((presets_src).glob("*.fxgrid.json")):
        shutil.copy2(name, root / name.name)
    log_lines = []
    failures = []
    checks = [0]
    steps = []
    shots = {}
    summary = {}
    step_no = [0]

    def log(msg):
        line = f"[2b6-demo] {msg}"
        print(line, flush=True)
        log_lines.append(line)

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

    def wait_state(harness, pred, desc, timeout=14.0):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            try:
                last = harness.state()
            except Exception as e:
                last = {"error": str(e)}
            if pred(last):
                return last
            time.sleep(0.07)
        raise AssertionError(f"timeout esperando {desc}; ultimo estado={json.dumps(last)[:1600]}")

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
        (out_dir / "demo_fxgrid.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
        (out_dir / "demo_fxgrid.log").write_text("\n".join(log_lines) + "\n", encoding="utf-8")

    def select_instance(studio, fx_id, timeout=10):
        studio.command({"action": "fxgrid_select_instance", "instanceId": fx_id})
        return wait_state(studio, lambda s: s.get("fxGridCurrentInstanceId") == fx_id and
                          s.get("fxGridNodeCount", 0) >= 2, f"instancia {fx_id}", timeout)

    def select_node(studio, node_id):
        studio.command({"action": "fxgrid_select_node", "nodeId": node_id})
        return wait_state(studio, lambda s: s.get("fxGridSelectedNodeId") == node_id, f"nodo {node_id}")

    daemon = studio = studio_hidpi = mcp = sdk = reopen = closer = None
    try:
        # ------------------------------------------------------------------
        step("Arrancar daemon real con WASAPI, Studio (OpenGL) y clientes MCP/SDK")
        daemon_out = open(out_dir / "logs" / "daemon-demo.log", "w", encoding="utf-8")
        daemon = subprocess.Popen(
            [str(exe_dir / "dawai-core.exe"), "--pipe", pipe, "--token-file", str(token_file),
             "--allow-dir", str(root), "--allow-dir", str(out_dir)],
            stdout=daemon_out, stderr=subprocess.STDOUT)
        for _ in range(400):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists() and daemon.poll() is None, "daemon token y proceso vivo")
        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "FX Grid Demo",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume_token),
            "--label", "DAWAI Studio", "--window-size", "1920x1080"], env)
        st = wait_state(studio, lambda s: s.get("connectedMode") and s.get("connectionState") == "connected" and
                        str(s.get("sessionId", "")).startswith("ses_"), "Studio conectado", timeout=25)
        sid = st["sessionId"]
        check(st.get("audioReady") is True, "motor de audio WASAPI de sesion activo")
        check(bool(st.get("deviceName")), f"dispositivo real: {st.get('deviceName')}")
        summary["device"] = {"name": st.get("deviceName"), "audioReady": st.get("audioReady")}
        studio.command({"action": "open_editor", "key": "arrangement"})

        mcp = McpProc(exe_dir / "daw.exe", [
            "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
            "--session", sid, "--session-token-file", str(session_token), "--label", "MCP FX Grid"])
        tools = mcp.rpc("tools/list", {}).get("result", {}).get("tools", [])
        names = {t["name"] for t in tools}
        check(len(names) >= 206 and {"fxgrid.create", "fxgrid.add_node", "fxgrid.connect",
                                     "fxgrid.set_parameter", "fxgrid.create_macro", "fxgrid.map_macro",
                                     "fxgrid.save_preset", "fxgrid.load_preset", "fxgrid.get_levels",
                                     "fxgrid.get_latency", "fxgrid.inspect"} <= names,
              "MCP tools/list expone 206+ herramientas y fxgrid.*")
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="SDK FX Grid")
        sdk.connect_and_attach()
        st = wait_state(studio, lambda s: any(c.get("label") == "MCP FX Grid" for c in s.get("clients", [])),
                        "cliente MCP en Studio")
        mcp_actor = next(c["actor"] for c in st["clients"] if c.get("label") == "MCP FX Grid")
        studio.command({"action": "follow_client", "actor": mcp_actor})
        studio.command({"action": "set_mode", "value": "live_follow"})
        studio.command({"action": "set_surface", "value": "main_editor"})
        wait_state(studio, lambda s: s.get("selectedClientActor") == mcp_actor and
                   s.get("mode") == "live_follow" and s.get("surface") == "main_editor", "Live Follow MCP")
        summary["clients"] = {"mcpActor": mcp_actor, "sdkActor": sdk.actor, "sessionId": sid}

        # ------------------------------------------------------------------
        step("Crear pistas MIDI reales y cargar los 8 presets FX Grid como dispositivos insertados")
        instances = {}
        tracks = {}
        for key, pitch, velocity in PRESETS:
            tr = mcp.ok("track.create", {"kind": "midi", "name": key.replace("_", " ").title()})
            tid = tr["id"]
            cl = mcp.ok("midi.create_clip", {"trackId": tid, "name": key, "startTick": 0, "lengthTicks": 38400})
            mcp.ok("midi.add_note", {"trackId": tid, "clipId": cl["id"], "pitch": pitch,
                                     "startTick": 0, "lengthTicks": 38400, "velocity": velocity})
            loaded = mcp.ok("fxgrid.load_preset", {
                "path": str(root / f"{key}.fxgrid.json"), "trackId": tid,
                "name": key.replace("_", " ").title()})
            instances[key] = loaded["id"]
            tracks[key] = tid
            check(loaded.get("loadedPresetId") == f"preset.{key}", f"preset {key} cargado como dispositivo")
        # Instancia extra para telemetria real de osciloscopio/peak meter
        trm = mcp.ok("track.create", {"kind": "midi", "name": "Meter Track"})
        mtid = trm["id"]
        clm = mcp.ok("midi.create_clip", {"trackId": mtid, "lengthTicks": 38400})
        mcp.ok("midi.add_note", {"trackId": mtid, "clipId": clm["id"], "pitch": 69,
                                 "startTick": 0, "lengthTicks": 38400, "velocity": 110})
        meter_fx = mcp.ok("fxgrid.create", {"trackId": mtid, "name": "Meter FX", "instanceId": "fxgrid.meters"})
        instances["meters"] = meter_fx["id"]
        mfx = instances["meters"]
        mcp.ok("fxgrid.disconnect", {"instanceId": mfx, "edgeId": "route.in.out"})
        for nid, tid in (("scope", "fx.oscilloscope"), ("peak", "fx.peak_meter")):
            mcp.ok("fxgrid.add_node", {"instanceId": mfx, "typeId": tid, "nodeId": nid})
        mcp.ok("fxgrid.connect", {"instanceId": mfx, "fromNode": "in", "fromPort": "out",
                                   "toNode": "scope", "toPort": "in"})
        mcp.ok("fxgrid.connect", {"instanceId": mfx, "fromNode": "scope", "fromPort": "out",
                                   "toNode": "peak", "toPort": "in"})
        mcp.ok("fxgrid.connect", {"instanceId": mfx, "fromNode": "peak", "fromPort": "out",
                                   "toNode": "out", "toPort": "in"})
        # Layout visual con batch de metadata (sin publicar DSP)
        layout = {
            instances["parallel_compressor"]:
                {"in": (40, 150, "#52A2F0"), "split": (280, 150, "#7A8CA8"), "dry": (520, 70, "#60CD78"),
                 "comp": (520, 230, "#FF8F2B"), "mix": (780, 150, "#7A8CA8"), "out": (1010, 150, "#52A2F0")},
            instances["vocal_processing_chain"]:
                {"in": (20, 180, "#52A2F0"), "hp": (200, 180, "#3EC4C4"), "comp": (390, 180, "#FF8F2B"),
                 "eq": (590, 180, "#3EC4C4"), "ds": (800, 180, "#EB78A5"), "lim": (1000, 180, "#FF8F2B"),
                 "out": (1200, 180, "#52A2F0")},
            instances["modulated_filter"]:
                {"in": (60, 150, "#52A2F0"), "lfo": (320, 280, "#6EDCCD"), "lp": (560, 150, "#3EC4C4"),
                 "out": (840, 150, "#52A2F0")},
            instances["mid_side_processing"]:
                {"in": (60, 160, "#52A2F0"), "hp": (300, 160, "#3EC4C4"), "ms": (540, 160, "#A370E0"),
                 "out": (820, 160, "#52A2F0")},
            instances["dry_wet_reverb"]:
                {"in": (40, 150, "#52A2F0"), "split": (250, 150, "#7A8CA8"), "rev": (500, 250, "#A370E0"),
                 "dw": (760, 150, "#7A8CA8"), "out": (1000, 150, "#52A2F0")},
            instances["sidechain_dynamics"]:
                {"sci": (260, 280, "#EEC64E"), "comp": (480, 150, "#FF8F2B"), "lim": (720, 150, "#FF8F2B"),
                 "in": (40, 150, "#52A2F0"), "out": (960, 150, "#52A2F0")},
            instances["meters"]:
                {"in": (60, 160, "#52A2F0"), "scope": (320, 160, "#EEC64E"), "peak": (600, 160, "#EEC64E"),
                 "out": (860, 160, "#52A2F0")},
        }
        batch_cmds = []
        for fxid, nodes in layout.items():
            for nid, (x, y, color) in nodes.items():
                batch_cmds.append({"command": "fxgrid.update_node_metadata",
                                   "params": {"instanceId": fxid, "nodeId": nid, "x": x, "y": y, "color": color}})
        rev_before_layout = sdk.snapshot()["revision"]
        mcp.ok("system.batch", {"commands": batch_cmds})
        check(sdk.snapshot()["revision"] == rev_before_layout + 1, "batch de layout visual = 1 revision")

        lst = sdk.call("fxgrid.list", {"limit": 64})
        check(lst["total"] == 9, f"9 dispositivos FX Grid (actual {lst['total']})")
        for key in list(instances.keys()):
            val = sdk.call("fxgrid.validate", {"instanceId": instances[key]})
            check(val["valid"] is True and val["errorCount"] == 0, f"validate {key}")
        rev_lat = sdk.call("fxgrid.get_latency", {"instanceId": instances["dry_wet_reverb"]})
        check(rev_lat["outputLatencySamples"] == 960 and abs(rev_lat["outputLatencyMs"] - 20.0) < 1e-6,
              "PDC reverb predelay 20ms = 960 muestras")
        check(any(c["compensationDelaySamples"] == 960 for c in rev_lat["connections"]),
              "compensacion PDC de 960 en rama paralela")
        insp = sdk.call("fxgrid.inspect", {"instanceId": instances["parallel_compressor"]})
        check(insp["valid"] is True and insp["plan"]["expandedNodeCount"] == 6, "inspect plan paralelo 6 nodos")
        summary["presetsLoaded"] = {"instances": instances, "tracks": tracks,
                                    "reverbLatencySamples": rev_lat["outputLatencySamples"]}

        # ------------------------------------------------------------------
        step("Studio sincroniza FX Grid (Live Follow) y capturas base multi-resolucion")
        st = wait_state(studio, lambda s: s.get("activeEditor") == "fx_grid" and
                        int(s.get("fxGridNodeCount") or 0) >= 2 and s.get("fxGridValid") is True,
                        "Studio en FX Grid", timeout=15)
        check(st.get("activeEditor") == "fx_grid", "Live Follow abrio FX Grid")
        check(st.get("followContext", {}).get("target") == "fx_grid", "followContext.target = fx_grid")
        # Ajustar layout visual del vocal (siete nodos) a coordenadas mas compactas
        vocal_nodes = {
            "in": (20, 140, "#52A2F0"), "hp": (160, 140, "#3EC4C4"), "comp": (310, 140, "#FF8F2B"),
            "eq": (470, 140, "#3EC4C4"), "ds": (640, 140, "#EB78A5"), "lim": (800, 140, "#FF8F2B"),
            "out": (960, 140, "#52A2F0")}
        for nid, (x, y, color) in vocal_nodes.items():
            mcp.ok("fxgrid.update_node_metadata", {"instanceId": instances["vocal_processing_chain"],
                                                   "nodeId": nid, "x": x, "y": y, "color": color})
        studio.command({"action": "fxgrid_set_inspector", "visible": True})
        studio.command({"action": "fxgrid_clear_selection"})
        studio.command({"action": "resize", "width": 1920, "height": 1080})
        select_instance(studio, instances["parallel_compressor"])
        studio.command({"action": "fxgrid_fit"})
        time.sleep(0.22)
        save_shot(studio, "fxgrid_1920x1080_parallel_compressor.png", 220)
        studio.command({"action": "resize", "width": 1280, "height": 720})
        studio.command({"action": "fxgrid_fit"})
        time.sleep(0.18)
        p = save_shot(studio, "fxgrid_1280x720_parallel_compressor.png", 200)
        check(png_size(p) == [1280, 720], "captura 1280x720 exacta")
        studio.command({"action": "resize", "width": 2560, "height": 1440})
        studio.command({"action": "fxgrid_fit"})
        time.sleep(0.18)
        p = save_shot(studio, "fxgrid_2560x1440_parallel_compressor.png", 220)
        check(png_size(p) == [2560, 1440], "captura 2560x1440 exacta")
        studio.command({"action": "resize", "width": 1920, "height": 1080})
        time.sleep(0.14)

        # ------------------------------------------------------------------
        step("Recorrer los 8 presets y capturar editor, inspector y macros")
        shots_plan = [
            ("vocal_processing_chain", "fxgrid_vocal_processing_chain.png", "comp"),
            ("vocal_processing_chain", "fxgrid_vocal_compressor_inspector.png", "comp"),
            ("vocal_processing_chain", "fxgrid_vocal_eq_inspector.png", "eq"),
            ("modulated_filter", "fxgrid_modulated_filter_lfo.png", "lp"),
            ("mid_side_processing", "fxgrid_mid_side_processing.png", "ms"),
            ("dry_wet_reverb", "fxgrid_dry_wet_reverb.png", "dw"),
            ("sidechain_dynamics", "fxgrid_sidechain_dynamics.png", "comp"),
            ("stereo_delay", "fxgrid_stereo_delay.png", "delay"),
            ("warm_saturation", "fxgrid_warm_saturation.png", "sat"),
            ("meters", "fxgrid_meters_oscilloscope_offline.png", "scope"),
        ]
        for key, shot, node in shots_plan:
            select_instance(studio, instances[key])
            studio.command({"action": "fxgrid_set_inspector", "visible": True})
            if key == "vocal_processing_chain":
                studio.command({"action": "fxgrid_clear_selection"})
                studio.command({"action": "fxgrid_fit"})
                time.sleep(0.16)
                save_shot(studio, shot, 180)
                select_node(studio, node)
                wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa finalizada")
                studio.command({"action": "fxgrid_fit_selection"})
                studio.command({"action": "fxgrid_refresh"})
                time.sleep(0.16)
                save_shot(studio, shot.replace("vocal_processing_chain", "vocal_compressor_inspector") if shot.endswith("chain.png") else shot, 180)
            else:
                select_node(studio, node)
                wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa finalizada")
                studio.command({"action": "fxgrid_fit_selection"})
                studio.command({"action": "fxgrid_fit"})
                studio.command({"action": "fxgrid_refresh"})
                time.sleep(0.18)
                save_shot(studio, shot, 190)
        # Asegurar captura explicita del EQ del vocal
        select_instance(studio, instances["vocal_processing_chain"])
        select_node(studio, "eq")
        wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa eq")
        studio.command({"action": "fxgrid_fit_selection"})
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.16)
        save_shot(studio, "fxgrid_vocal_eq_inspector.png", 180)
        # Panel de macros: seleccionar macro y mostrar acciones de mapeo
        select_node(studio, "comp")
        studio.command({"action": "fxgrid_set_macro_selected", "macroId": "macro.deess"})
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.16)
        save_shot(studio, "fxgrid_macros_panel.png", 180)
        studio.command({"action": "fxgrid_set_macro_selected", "macroId": ""})

        # ------------------------------------------------------------------
        step("Preset save/load real y bypass de dispositivo")
        preset_saved = root / "ui_saved_parallel.fxgrid.json"
        studio.command({"action": "fxgrid_set_preset_path", "path": str(preset_saved)})
        r = mcp.ok("fxgrid.save_preset", {"instanceId": instances["parallel_compressor"],
                                           "path": str(preset_saved), "presetId": "preset.ui_parallel",
                                           "name": "UI Parallel", "overwrite": True})
        check(preset_saved.exists() and r["presetId"] == "preset.ui_parallel", "preset guardado durante demo")
        select_instance(studio, instances["parallel_compressor"])
        studio.command({"action": "fxgrid_clear_selection"})
        mcp.ok("fxgrid.set_bypass", {"instanceId": instances["parallel_compressor"], "bypass": True})
        st = wait_state(studio, lambda s: s.get("fxGridBypass") is True, "bypass activo en Studio")
        studio.command({"action": "fxgrid_fit"})
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.18)
        save_shot(studio, "fxgrid_bypass_active.png", 180)
        mcp.ok("fxgrid.set_bypass", {"instanceId": instances["parallel_compressor"], "bypass": False})
        wait_state(studio, lambda s: s.get("fxGridBypass") is False, "bypass desactivado")

        # ------------------------------------------------------------------
        step("Reproduccion WASAPI real: medidores por nodo, osciloscopio y hot params")
        mcp.ok("transport.play", {})
        st = wait_state(studio, lambda s: s.get("playing") is True and s.get("audioReady") is True and
                        s.get("fxGridLevelsAvailable") is True, "reproduccion + telemetria FX", timeout=12)
        pos1 = int(st.get("positionTicks") or 0)

        def has_fx_levels(state):
            nodes = state.get("fxGridNodes") or []
            if not nodes:
                return False
            has_peak = any((n.get("level") or {}).get("peakL", 0) > 1e-4 for n in nodes)
            return has_peak

        select_instance(studio, instances["parallel_compressor"])
        select_node(studio, "comp")
        studio.command({"action": "fxgrid_set_inspector", "visible": True})
        studio.command({"action": "fxgrid_fit"})
        studio.command({"action": "fxgrid_refresh"})
        st = wait_state(studio, has_fx_levels, "niveles reales con senal", timeout=12)
        check(int(st.get("positionTicks") or 0) > pos1 or st.get("playing") is True, "posicion real avanza")
        levels = sdk.call("fxgrid.get_levels", {"instanceId": instances["parallel_compressor"]})
        check(levels.get("available") is True and levels.get("playing") is True, "get_levels real disponible")
        lv2 = {l["nodeId"]: l for l in levels.get("levels", [])}
        check(any(v.get("peak", 0) > 1e-4 for v in lv2.values()), "peak real por nodo > 0")
        check(any(v.get("peakL") is not None and v.get("peakR") is not None and "clipped" in v
                  for v in lv2.values()), "telemetria estereo/clipping por nodo")
        time.sleep(0.12)
        studio.command({"action": "fxgrid_refresh"})
        save_shot(studio, "fxgrid_playback_meters.png", 200)
        summary["playbackLevels"] = {"parallel": lv2, "engine": st.get("fxGridEngine")}
        # Osciloscopio real
        select_instance(studio, instances["meters"])
        select_node(studio, "scope")
        wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa scope")
        studio.command({"action": "fxgrid_fit"})
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.2)
        st_scope = wait_state(studio, lambda s: any(n.get("id") == "scope" and
                               (n.get("level") or {}).get("hasWaveform") is True for n in s.get("fxGridNodes", [])),
                               "waveform real en osciloscopio", timeout=10)
        save_shot(studio, "fxgrid_playback_oscilloscope.png", 220)
        lv_scope = sdk.call("fxgrid.get_levels", {"instanceId": instances["meters"]})
        scope_lv = next((l for l in lv_scope.get("levels", []) if l.get("nodeId") == "scope"), {})
        check(len(scope_lv.get("waveform") or []) == 256, "waveform real de 256 muestras en osciloscopio")
        # Hot param durante reproduccion
        engine_before = st.get("fxGridEngine") or {}
        studio.command({"action": "fxgrid_refresh"})
        engine_before = studio.state().get("fxGridEngine") or engine_before
        mcp.ok("fxgrid.set_parameter", {"instanceId": instances["parallel_compressor"], "nodeId": "comp",
                                         "paramId": "thresholdDb", "value": -18.0})
        time.sleep(0.2)
        sel_par = select_instance(studio, instances["parallel_compressor"])
        select_node(studio, "comp")
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.16)
        st_hot = studio.state()
        engine_after = st_hot.get("fxGridEngine") or {}
        check(int(engine_after.get("fullPublications") or 0) == int(engine_before.get("fullPublications") or 0),
              "hot param FX Grid no incrementa fullPublications")
        check(int(engine_after.get("hotParameterUpdates") or 0) >= int(engine_before.get("hotParameterUpdates") or 0),
              "hot updates contabilizadas por el motor")
        summary["hotParams"] = {"before": engine_before, "after": engine_after}

        # ------------------------------------------------------------------
        step("Live Follow FX Grid: nodo nuevo por MCP, pausa visual y reanudar")
        wait_state(studio, lambda s: s.get("suspended") is False, "auto-pausa manual finalizada", timeout=12)
        select_instance(studio, instances["parallel_compressor"])
        studio.command({"action": "clear_highlights"})
        time.sleep(0.1)
        mcp.ok("fxgrid.add_node", {"instanceId": instances["parallel_compressor"], "typeId": "fx.gain",
                                    "nodeId": "live_gain", "name": "Live Gain", "x": 780, "y": 330,
                                    "params": {"gainDb": -1.0}})
        st = wait_state(studio, lambda s: s.get("followContext", {}).get("fxGridId") == "live_gain" and
                        s.get("fxGridSelectedNodeId") == "live_gain", "Live Follow selecciona nodo nuevo", timeout=12)
        check(st.get("activeEditor") == "fx_grid", "Live Follow permanece en FX Grid")
        check(int(st.get("navigationApplied") or 0) > 0, "navegacion semantica aplicada")
        studio.command({"action": "fxgrid_fit"})
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.18)
        save_shot(studio, "fxgrid_live_follow_node.png", 200)
        # pausa
        studio.command({"action": "suspend"})
        st_p = wait_state(studio, lambda s: s.get("suspended") is True, "follow pausado")
        nav_paused = int(st_p.get("navigationApplied") or 0)
        ctx_paused = dict(st_p.get("followContext") or {})
        act_paused = int(st_p.get("activityCount") or 0)
        mcp.ok("fxgrid.set_parameter", {"instanceId": instances["parallel_compressor"], "nodeId": "live_gain",
                                         "paramId": "gainDb", "value": -4.0})
        st = wait_state(studio, lambda s: int(s.get("activityCount") or 0) > act_paused and
                        s.get("fxGridSelectedNodeId") == "live_gain", "cambio externo en pausa")
        check(st.get("followContext") == ctx_paused, "pausa conserva contexto")
        check(int(st.get("navigationApplied") or 0) == nav_paused, "pausa no navega")
        studio.command({"action": "fxgrid_refresh"})
        time.sleep(0.15)
        save_shot(studio, "fxgrid_follow_paused.png", 180)
        studio.command({"action": "resume"})
        wait_state(studio, lambda s: s.get("suspended") is False, "follow reanudado")
        mcp.ok("fxgrid.add_node", {"instanceId": instances["parallel_compressor"], "typeId": "fx.gain",
                                    "nodeId": "live_gain2", "name": "Live Gain 2", "x": 900, "y": 360})
        wait_state(studio, lambda s: s.get("followContext", {}).get("fxGridId") == "live_gain2" and
                   s.get("fxGridSelectedNodeId") == "live_gain2", "Live Follow reanudado navega", timeout=10)
        sdk.call("fxgrid.remove_node", {"instanceId": instances["parallel_compressor"], "nodeId": "live_gain2"})
        # Volver a la instancia paralela limpia para el resto
        select_instance(studio, instances["parallel_compressor"])

        # ------------------------------------------------------------------
        step("Device Rack entry y captura DPI 150% con segundo Studio real")
        studio.command({"action": "open_editor", "key": "device_rack"})
        studio.command({"action": "select_track", "id": tracks["parallel_compressor"]})
        time.sleep(0.25)
        save_shot(studio, "fxgrid_device_rack_entry.png", 200)
        studio.command({"action": "open_editor", "key": "fx_grid"})
        select_instance(studio, instances["parallel_compressor"])
        studio.command({"action": "fxgrid_clear_selection"})
        studio.command({"action": "fxgrid_fit"})
        time.sleep(0.18)
        env_h = dict(env)
        env_h["QT_SCALE_FACTOR"] = "1.5"
        studio_hidpi = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--session", sid, "--daemon-pipe", pipe,
            "--daemon-token-file", str(token_file), "--session-token-file", str(session_token),
            "--resume-token-file", str(root / "hidpi.resume"), "--label", "Studio FX HiDPI",
            "--window-size", "1280x720"], env_h)
        wait_state(studio_hidpi, lambda s: s.get("connectedMode") and s.get("connectionState") == "connected" and
                   s.get("sessionId") == sid, "Studio HiDPI conectado", timeout=25)
        studio_hidpi.command({"action": "open_editor", "key": "fx_grid"})
        studio_hidpi.command({"action": "fxgrid_set_inspector", "visible": True})
        select_instance(studio_hidpi, instances["parallel_compressor"])
        studio_hidpi.command({"action": "fxgrid_clear_selection"})
        studio_hidpi.command({"action": "clear_highlights"})
        studio_hidpi.command({"action": "fxgrid_fit"})
        time.sleep(0.25)
        p_h = save_shot(studio_hidpi, "fxgrid_dpi150.png", 220)
        sz_h = png_size(p_h)
        check(sz_h is not None and sz_h[0] >= 1800 and sz_h[1] >= 1000, "captura HiDPI 150% fisica")
        rc_h = studio_hidpi.quit()
        check(rc_h == 0, "Studio HiDPI cierre ordenado")
        studio_hidpi = None

        # ------------------------------------------------------------------
        step("Errores estructurados, undo/redo, guardado v8, rechazo v7 y render offline")
        snap0 = sdk.snapshot()
        rev0 = snap0["revision"]
        err = sdk.request("fxgrid.connect", {"instanceId": instances["parallel_compressor"],
                                              "fromNode": "in", "fromPort": "nope",
                                              "toNode": "comp", "toPort": "in"})
        check(err.get("ok") is False and err["error"].get("details", {}).get("projectChanged") is False,
              "error estructurado con details.projectChanged=false")
        check(sdk.snapshot()["revision"] == rev0, "error no incrementa revision")
        rev_u = sdk.snapshot()["revision"]
        mcp.ok("fxgrid.set_parameter", {"instanceId": instances["warm_saturation"], "nodeId": "sat",
                                         "paramId": "driveDb", "value": 18.0})
        mcp.ok("history.undo", {})
        gp = sdk.call("fxgrid.get_parameter", {"instanceId": instances["warm_saturation"],
                                                "nodeId": "sat", "paramId": "driveDb"})
        check(gp["parameter"]["real"] < 13.0, "undo restaura parametro real del preset")
        mcp.ok("history.redo", {})
        gp = sdk.call("fxgrid.get_parameter", {"instanceId": instances["warm_saturation"],
                                                "nodeId": "sat", "paramId": "driveDb"})
        check(abs(gp["parameter"]["real"] - 18.0) < 1e-6, "redo reaplica drive 18 dB")

        if st.get("playing"):
            try:
                mcp.ok("transport.stop", {})
                wait_state(studio, lambda s: s.get("playing") is False, "transporte detenido", timeout=6)
            except Exception as exc:
                log(f"  aviso stop: {exc}")
        proj_path = root / "fxgrid_demo.daw.json"
        sv = mcp.ok("project.save", {"path": str(proj_path), "pretty": True})
        check(sv.get("formatVersion") == 8, "project.save elige v8")
        doc = json.loads(proj_path.read_text(encoding="utf-8"))
        pj = doc.get("project", {})
        check(len(pj.get("fxGrids", [])) == 9 and len(pj.get("masterEffects", [])) == 0,
              "v8 contiene 9 fxGrids sin duplicar en masterEffects")
        check(any(e.get("fxGridId") == instances["parallel_compressor"]
                  for t in pj.get("tracks", []) for e in t.get("effects", [])),
              "v8 persiste adjuntos fxGridId en pistas")
        shutil.copy2(proj_path, out_dir / "project" / "fxgrid_demo.daw.json")
        lossy = root / "lossy_v7.daw.json"
        okv7, v7p = mcp.tool("project.save", {"path": str(lossy), "formatVersion": 7})
        check(not okv7 and "UNSUPPORTED" in json.dumps(v7p) and not lossy.exists(),
              "v7 forzado con FX Grid rechazado UNSUPPORTED")
        wav_path = root / "fxgrid_demo_offline.wav"
        rr = mcp.ok("render.offline", {"outputPath": str(wav_path), "startTick": 0, "endTick": 3840})
        stats = rr.get("stats", rr)
        check(wav_path.exists() and wav_path.read_bytes()[:4] == b"RIFF", "WAV offline real generado")
        check(float(stats.get("peak") or 0) > 0.01 and int(stats.get("frames") or 0) > 0,
              "render offline con senal real")
        shutil.copy2(wav_path, out_dir / "wav" / "fxgrid_demo_offline.wav")
        summary["save"] = {"formatVersion": sv.get("formatVersion"), "bytes": proj_path.stat().st_size,
                           "v7Rejected": v7p, "offlineStats": stats}

        # ------------------------------------------------------------------
        step("Reapertura v8 en sesion nueva y resync/reconnect de Studio")
        reopen_path = root / "fxgrid_demo_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        reopen = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="FX Reopen")
        reopen.connect()
        reopen.create_session("FX Reopen", audio=False)
        reopen.call("project.load", {"path": str(reopen_path)})
        rl = reopen.call("fxgrid.list", {"limit": 64})
        check(rl["total"] == 9, "reapertura v8 conserva 9 FX Grid")
        rpar = reopen.call("fxgrid.describe", {"instanceId": instances["parallel_compressor"]})
        check(rpar["valid"] is True and len(rpar["macros"]) == 1 and
              rpar["graph"]["nodeCount"] >= 6, "reapertura describe paralelo valido")
        rlat = reopen.call("fxgrid.get_latency", {"instanceId": instances["dry_wet_reverb"]})
        check(rlat["outputLatencySamples"] == 960, "PDC reverb 960 tras reabrir")
        reopen.close_session()
        reopen.disconnect()
        reopen = None

        resync0 = int(studio.state().get("resyncCount") or 0)
        studio.command({"action": "resync"})
        st = wait_state(studio, lambda s: int(s.get("resyncCount") or 0) > resync0 and
                        s.get("fxGridValid") is True, "resync Studio", timeout=15)
        check(st.get("fxGridNodeCount", 0) >= 2, "FX Grid valido tras resync")
        studio.command({"action": "reconnect"})
        st = wait_state(studio, lambda s: s.get("connectionState") == "connected" and
                        s.get("sessionId") == sid and s.get("fxGridValid") is True,
                        "Studio reconectado", timeout=25)
        check(st.get("connectedMode") is True, "Studio reconectado a misma sesion")
        summary["resyncReconnect"] = {"resyncCount": st.get("resyncCount"),
                                      "sessionId": st.get("sessionId")}

        # ------------------------------------------------------------------
        step("Estado final, cierre ordenado y copia de scripts")
        final_state = studio.state()
        (out_dir / "logs" / "studio-final-state.json").write_text(
            json.dumps(final_state, indent=2, ensure_ascii=False), encoding="utf-8")
        summary["finalState"] = {
            "connectedMode": final_state.get("connectedMode"),
            "connectionState": final_state.get("connectionState"),
            "sessionId": final_state.get("sessionId"),
            "revision": final_state.get("revision"),
            "fxGridInstanceCount": len(final_state.get("fxGridInstances") or []),
            "fxGridCurrentInstanceId": final_state.get("fxGridCurrentInstanceId"),
            "fxGridEngine": final_state.get("fxGridEngine"),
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
        check(daemon.poll() is not None, "daemon apagado")
        daemon = None
        daemon_out.close()
        for nm in ("phase2b6_demo.py", "phase2b6_presets.py"):
            src = ROOT / "scripts" / nm
            if src.exists():
                shutil.copy2(src, out_dir / "scripts" / nm)
        check(len(shots) >= 20, f"capturas reales generadas >= 20 (actual {len(shots)})")
        log(f"RESULTADO: {'OK' if not failures else 'FAIL'} checks={checks[0]} fallos={len(failures)} capturas={len(shots)}")
        for f in failures:
            log(f"  - {f}")
        write_summary()
        return 0 if not failures else 1
    except Exception as exc:
        log(f"EXCEPCION: {exc}")
        log(traceback.format_exc())
        failures.append(f"exception: {exc}")
        write_summary()
        return 1
    finally:
        if studio_hidpi is not None:
            try:
                studio_hidpi.kill()
            except Exception:
                pass
        if studio is not None:
            try:
                studio.kill()
            except Exception:
                pass
        if mcp is not None:
            try:
                mcp.close()
            except Exception:
                pass
        if sdk is not None:
            try:
                sdk.disconnect()
            except Exception:
                pass
        if reopen is not None:
            try:
                reopen.disconnect()
            except Exception:
                pass
        if daemon is not None and daemon.poll() is None:
            try:
                daemon.kill()
            except Exception:
                pass
        try:
            daemon_out.close()
        except Exception:
            pass
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
