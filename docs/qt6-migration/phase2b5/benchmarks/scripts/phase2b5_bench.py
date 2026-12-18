#!/usr/bin/env python3
"""Fase 2B.5: benchmarks reproducibles de Routing Grid y motor de routing.

Cubre:
  1) Proyecto de referencia 50 pistas / 300 clips / 20.000 notas (creacion,
     snapshot, routing.describe/validate, guardado automatico, reapertura).
  2) Escalado del RoutingGraph con 16 / 64 / 256 / 1024 nodos (cadena de buses
     hasta master): creacion, validate, describe paginado, inspect/compilacion
     de plan, get_latency, metadata visual, guardado v8 y reapertura.
  3) Proceso real: dawai-core.exe con WASAPI + dawai-studio.exe (Qt/QML real,
     RHI OpenGL en plataforma windows) + agente daw.exe mcp --connect + SDK.
     Mide CPU/memoria, frames reales del Scene Graph (frameSwapped) en reposo,
     reproduccion con medidores/hot params y zoom interactivo, latencia
     MCP->GUI observable, Live Follow, resync/reconnect, render offline,
     guardado v8 y reapertura en sesion nueva.

Uso:
  python scripts/phase2b5_bench.py --exe-dir build/qt-release/Release \
      --out docs/qt6-migration/phase2b5/benchmarks/bench_routing.json
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import pathlib
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
sys.path.insert(0, str(ROOT / "scripts"))
from dawai import SharedSessionClient  # noqa: E402
from phase2b3_live_follow_demo import McpProc, StudioHarness, find_exe_dir, qt_env  # noqa: E402


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]


def proc_metrics(pid):
    try:
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        psapi = ctypes.WinDLL("psapi", use_last_error=True)
        k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
        k32.OpenProcess.restype = wt.HANDLE
        k32.GetProcessTimes.argtypes = [wt.HANDLE] + [ctypes.POINTER(wt.FILETIME)] * 4
        k32.GetProcessTimes.restype = wt.BOOL
        k32.CloseHandle.argtypes = [wt.HANDLE]
        psapi.GetProcessMemoryInfo.argtypes = [wt.HANDLE, ctypes.POINTER(PROCESS_MEMORY_COUNTERS), wt.DWORD]
        psapi.GetProcessMemoryInfo.restype = wt.BOOL
        h = k32.OpenProcess(0x0400 | 0x0010, False, int(pid))
        if not h:
            return None, None
        try:
            c, e, kt, ut = wt.FILETIME(), wt.FILETIME(), wt.FILETIME(), wt.FILETIME()
            k32.GetProcessTimes(h, ctypes.byref(c), ctypes.byref(e), ctypes.byref(kt), ctypes.byref(ut))
            cpu = ((kt.dwHighDateTime << 32) | kt.dwLowDateTime) + ((ut.dwHighDateTime << 32) | ut.dwLowDateTime)
            pmc = PROCESS_MEMORY_COUNTERS()
            pmc.cb = ctypes.sizeof(pmc)
            psapi.GetProcessMemoryInfo(h, ctypes.byref(pmc), pmc.cb)
            return int(pmc.WorkingSetSize), cpu / 1e7
        finally:
            k32.CloseHandle(h)
    except Exception:
        return None, None


def pct(values, p):
    if not values:
        return 0.0
    s = sorted(values)
    idx = min(len(s) - 1, max(0, int(round(p / 100.0 * (len(s) - 1)))))
    return s[idx]


def lat_summary(vals):
    if not vals:
        return {"count": 0, "avgMs": 0.0, "p50Ms": 0.0, "p95Ms": 0.0, "maxMs": 0.0}
    return {"count": len(vals),
            "avgMs": round(statistics.mean(vals), 3),
            "p50Ms": round(pct(vals, 50), 3),
            "p95Ms": round(pct(vals, 95), 3),
            "maxMs": round(max(vals), 3)}


def start_daemon(exe_dir, root, pipe, token_file, log_path=None):
    out = open(log_path, "w", encoding="utf-8") if log_path else subprocess.DEVNULL
    proc = subprocess.Popen(
        [str(exe_dir / "dawai-core.exe"), "--pipe", pipe, "--token-file", str(token_file),
         "--allow-dir", str(root)],
        stdout=out, stderr=subprocess.STDOUT if log_path else subprocess.DEVNULL)
    for _ in range(400):
        if token_file.exists() and token_file.read_text().strip():
            break
        time.sleep(0.02)
    return proc, out


def stop_daemon(daemon, daemon_out=None):
    try:
        if daemon is not None and daemon.poll() is None:
            daemon.terminate()
            try:
                daemon.wait(timeout=5)
            except Exception:
                daemon.kill()
    finally:
        if daemon_out not in (None, subprocess.DEVNULL):
            try:
                daemon_out.close()
            except Exception:
                pass


def bench_reference_project(exe_dir, root):
    """Proyecto historico de referencia 50 pistas / 300 clips / 20.000 notas."""
    pipe = "dawai-2b5-ref-" + os.urandom(4).hex()
    token_file = root / "ref-daemon.token"
    daemon, _ = start_daemon(exe_dir, root, pipe, token_file)
    res = {}
    c = None
    re_open = None
    try:
        c = SharedSessionClient(pipe_name=pipe, token_file=str(token_file),
                                session_token_file=str(root / "ref-session.token"), label="bench-reference")
        c.connect()
        c.create_session("Bench Reference", audio=True)
        print(f"[2b5-bench] referencia: sesion {c.session_id}", flush=True)

        t0 = time.perf_counter()
        rb = c.call_batch([{"command": "track.create", "params": {"kind": "midi", "name": f"T{i:02d}"}}
                           for i in range(50)])
        track_ids = [r["result"]["id"] for r in rb["results"]]
        t_tracks = (time.perf_counter() - t0) * 1000.0
        assert len(track_ids) == 50

        t0 = time.perf_counter()
        clip_cmds = []
        for ti, tid in enumerate(track_ids):
            for k in range(6):
                clip_cmds.append({"command": "midi.create_clip",
                                  "params": {"trackId": tid, "name": f"C{ti:02d}-{k}",
                                             "startTick": k * 15360, "lengthTicks": 15360}})
        clip_ids = []
        for off in range(0, len(clip_cmds), 60):
            r = c.call_batch(clip_cmds[off:off + 60])
            clip_ids.extend(x["result"]["id"] for x in r["results"])
        t_clips = (time.perf_counter() - t0) * 1000.0
        assert len(clip_ids) == 300

        note_cmds = []
        for n in range(20000):
            ci = n % 300
            tid = track_ids[ci // 6]
            cid = clip_ids[ci]
            local = n // 300
            note_cmds.append({"command": "midi.add_note",
                              "params": {"trackId": tid, "clipId": cid,
                                         "pitch": 36 + (n % 48),
                                         "startTick": (local * 120) % 15120,
                                         "lengthTicks": 110,
                                         "velocity": 40 + (n % 88)}})
        t0 = time.perf_counter()
        batch_latencies = []
        for off in range(0, len(note_cmds), 100):
            batch = note_cmds[off:off + 100]
            tb = time.perf_counter()
            r = c.call_batch(batch)
            batch_latencies.append((time.perf_counter() - tb) * 1000.0)
            if len(r["results"]) != len(batch) or any(not x.get("ok", True) for x in r["results"]):
                raise RuntimeError(f"batch de notas fallo en offset {off}")
        t_notes = (time.perf_counter() - t0) * 1000.0

        t0 = time.perf_counter()
        snap = c.snapshot()
        snap_ms = (time.perf_counter() - t0) * 1000.0
        snap_bytes = len(json.dumps(snap, separators=(",", ":")))
        tracks = snap["project"]["tracks"]
        total_clips = sum(len(t.get("midiClips", [])) for t in tracks)
        total_notes = sum(len(cl.get("notes", [])) for t in tracks for cl in t.get("midiClips", []))
        assert len(tracks) == 50 and total_clips == 300 and total_notes == 20000, \
            (len(tracks), total_clips, total_notes)

        def timed_cmd(name, params=None, n=5):
            vals = []
            out = None
            for _ in range(n):
                t0 = time.perf_counter()
                out = c.call(name, params or {})
                vals.append((time.perf_counter() - t0) * 1000.0)
            return vals, out

        desc_vals, desc = timed_cmd("routing.describe", {"nodeLimit": 500, "connectionLimit": 1000}, 3)
        val_vals, val = timed_cmd("routing.validate", {}, 3)
        insp_vals, insp = timed_cmd("routing.inspect", {}, 3)

        proj_path = root / "reference_50_300_20000.daw.json"
        t0 = time.perf_counter()
        sv = c.call("project.save", {"path": str(proj_path), "pretty": False})
        save_ms = (time.perf_counter() - t0) * 1000.0
        save_bytes = proj_path.stat().st_size

        reopen_path = root / "reference_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        re_open = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="bench-reference-reopen")
        re_open.connect()
        re_open.create_session("Bench Reference Reopen", audio=False)
        t0 = time.perf_counter()
        re_open.call("project.load", {"path": str(reopen_path)})
        reopen_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        rs = re_open.snapshot()
        reopen_snap_ms = (time.perf_counter() - t0) * 1000.0
        rtracks = rs["project"]["tracks"]
        rclips = sum(len(t.get("midiClips", [])) for t in rtracks)
        rnotes = sum(len(cl.get("notes", [])) for t in rtracks for cl in t.get("midiClips", []))
        rval = re_open.call("routing.validate", {})
        res = {
            "tracks": 50, "clips": 300, "notes": 20000,
            "createTracksMs": round(t_tracks, 2),
            "createClipsMs": round(t_clips, 2),
            "createNotesMs": round(t_notes, 2),
            "noteBatchCount": len(batch_latencies),
            "noteBatchAvgMs": round(statistics.mean(batch_latencies), 3),
            "noteBatchP95Ms": round(pct(batch_latencies, 95), 3),
            "snapshotMs": round(snap_ms, 2),
            "snapshotBytes": snap_bytes,
            "routingNodes": desc["routing"]["nodeCount"],
            "routingConnections": desc["routing"]["connectionCount"],
            "describeLatency": lat_summary(desc_vals),
            "validateLatency": lat_summary(val_vals),
            "validateValid": bool(val.get("valid")),
            "inspectLatency": lat_summary(insp_vals),
            "inspectOutputLatencySamples": insp.get("outputLatencySamples"),
            "save": {"formatVersion": sv.get("formatVersion"), "ms": round(save_ms, 2),
                     "fileBytes": save_bytes},
            "reopen": {"ms": round(reopen_ms, 2), "snapshotMs": round(reopen_snap_ms, 2),
                       "tracks": len(rtracks), "clips": rclips, "notes": rnotes,
                       "valid": bool(rval.get("valid"))},
        }
        res["ok"] = (res["reopen"]["tracks"] == 50 and res["reopen"]["clips"] == 300 and
                     res["reopen"]["notes"] == 20000 and res["reopen"]["valid"] and
                     res["validateValid"] and res["save"]["formatVersion"] in (7, 8))
        print(f"[2b5-bench] referencia ok={res['ok']} save v{res['save']['formatVersion']} "
              f"{save_bytes}B ({save_ms:.1f} ms) reopen={reopen_ms:.1f} ms "
              f"inspect={res['inspectLatency']['avgMs']:.2f} ms", flush=True)
        return res
    finally:
        try:
            if re_open is not None:
                re_open.close_session()
                re_open.disconnect()
        except Exception:
            pass
        try:
            if c is not None:
                c.close_session()
                c.disconnect()
        except Exception:
            pass
        stop_daemon(daemon)


def bench_routing_scale(exe_dir, root):
    """Escalado 16/64/256/1024 nodos (buses en cadena hasta master)."""
    pipe = "dawai-2b5-scale-" + os.urandom(4).hex()
    token_file = root / "scale-daemon.token"
    daemon, _ = start_daemon(exe_dir, root, pipe, token_file)
    c = None
    results = []
    try:
        c = SharedSessionClient(pipe_name=pipe, token_file=str(token_file),
                                session_token_file=str(root / "scale-session.token"), label="bench-scale")
        c.connect()
        c.create_session("Bench Routing Scale", audio=False)
        print(f"[2b5-bench] escala: sesion {c.session_id}", flush=True)

        bus_ids = []
        node_ids = []
        last_bus_node = None
        targets = [16, 64, 256, 1024]
        for target in targets:
            buses_needed = target - 1
            add = buses_needed - len(bus_ids)
            t0 = time.perf_counter()
            new_ids = []
            new_nodes = []
            for off in range(0, add, 25):
                chunk = min(25, add - off)
                cmds = [{"command": "routing.create_bus",
                         "params": {"name": f"Bus {len(bus_ids) + off + k:04d}"}}
                        for k in range(chunk)]
                r = c.call_batch(cmds)
                if len(r["results"]) != chunk:
                    raise RuntimeError("batch create_bus incompleto")
                for item in r["results"]:
                    tr = item["result"]
                    new_ids.append(tr["id"])
                    new_nodes.append(tr["nodeId"])
            t_buses = (time.perf_counter() - t0) * 1000.0
            # Encadenar: ultimo bus previo -> primer bus nuevo -> ... -> ultimo
            # (el ultimo bus conserva su direct a master). replaceDirect=true.
            chain_cmds = []
            if last_bus_node is not None:
                chain_cmds.append({"command": "routing.connect",
                                   "params": {"sourceNodeId": last_bus_node,
                                              "targetNodeId": new_nodes[0],
                                              "kind": "direct", "replaceDirect": True,
                                              "connectionId": f"chain.{last_bus_node}.{new_nodes[0]}"}})
            for i in range(len(new_nodes) - 1):
                chain_cmds.append({"command": "routing.connect",
                                   "params": {"sourceNodeId": new_nodes[i],
                                              "targetNodeId": new_nodes[i + 1],
                                              "kind": "direct", "replaceDirect": True,
                                              "connectionId": f"chain.{new_nodes[i]}.{new_nodes[i + 1]}"}})
            t0 = time.perf_counter()
            for off in range(0, len(chain_cmds), 25):
                r = c.call_batch(chain_cmds[off:off + 25])
                if len(r["results"]) != len(chain_cmds[off:off + 25]):
                    raise RuntimeError("batch chain incompleto")
            t_chain = (time.perf_counter() - t0) * 1000.0
            bus_ids.extend(new_ids)
            node_ids.extend(new_nodes)
            last_bus_node = new_nodes[-1]

            # Validacion / describe paginado / inspeccion / latencia / metadata
            vals_desc = []
            vals_val = []
            vals_insp = []
            vals_lat = []
            insp_out = None
            desc_bytes = 0
            for it in range(5):
                t0 = time.perf_counter()
                v = c.call("routing.validate", {})
                vals_val.append((time.perf_counter() - t0) * 1000.0)
                if not v.get("valid") or v.get("errorCount") != 0:
                    raise RuntimeError(f"routing invalido en escala {target}: {v}")
            for it in range(3):
                t0 = time.perf_counter()
                d = c.call("routing.inspect", {})
                vals_insp.append((time.perf_counter() - t0) * 1000.0)
                insp_out = d
            for it in range(3):
                t0 = time.perf_counter()
                l = c.call("routing.get_latency", {})
                vals_lat.append((time.perf_counter() - t0) * 1000.0)
            # routing.describe completo paginado (limites maximos)
            t0 = time.perf_counter()
            node_total = conn_total = 0
            n_off = c_off = 0
            first = True
            while True:
                params = {"nodeOffset": n_off, "nodeLimit": 500,
                          "connectionOffset": c_off, "connectionLimit": 1000}
                resp = c.request("routing.describe", params)
                if not resp.get("ok"):
                    raise RuntimeError(f"describe fallo: {resp}")
                raw = json.dumps(resp, separators=(",", ":")).encode("utf-8")
                desc_bytes += len(raw)
                vals_desc.append((time.perf_counter() - t0) * 1000.0)
                pg = resp["result"]["pagination"]
                node_total = pg["nodeTotal"]
                conn_total = pg["connectionTotal"]
                if first:
                    if node_total < target or pg["nodeTotal"] != target:
                        raise RuntimeError(f"nodeTotal {node_total} != {target}")
                    first = False
                nn = pg["nextNodeOffset"]
                nc = pg["nextConnectionOffset"]
                if nn < 0 and nc < 0:
                    break
                if nn >= 0:
                    n_off = nn
                if nc >= 0:
                    c_off = nc
                t0 = time.perf_counter()
            describe_total_ms = sum(vals_desc)
            describe_pages = len(vals_desc)
            if conn_total != target - 1:
                raise RuntimeError(f"connectionTotal {conn_total} != {target - 1}")

            # Metadata visual (hot/no publica DSP en core, aqui coste comando)
            meta_vals = []
            meta_bytes = []
            node_for_meta = node_ids[-1]
            for it in range(10):
                t0 = time.perf_counter()
                resp = c.request("routing.update_node_metadata",
                                 {"nodeId": node_for_meta, "x": 40.0 + it, "y": 60.0})
                meta_vals.append((time.perf_counter() - t0) * 1000.0)
                meta_bytes.append(len(json.dumps(resp, separators=(",", ":")).encode("utf-8")))
                if not resp.get("ok"):
                    raise RuntimeError(f"update_node_metadata fallo: {resp}")

            # Guardado v8 + reapertura en sesion nueva
            proj_path = root / f"scale_{target}.daw.json"
            t0 = time.perf_counter()
            sv = c.call("project.save", {"path": str(proj_path), "pretty": False})
            save_ms = (time.perf_counter() - t0) * 1000.0
            save_bytes = proj_path.stat().st_size
            reopen_path = root / f"scale_{target}_reopen.daw.json"
            shutil.copy2(proj_path, reopen_path)
            ro = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label=f"scale-reopen-{target}")
            ro.connect()
            ro.create_session(f"Scale Reopen {target}", audio=False)
            t0 = time.perf_counter()
            ro.call("project.load", {"path": str(reopen_path)})
            reopen_ms = (time.perf_counter() - t0) * 1000.0
            t0 = time.perf_counter()
            rv = ro.call("routing.validate", {})
            reopen_validate_ms = (time.perf_counter() - t0) * 1000.0
            rd = ro.call("routing.describe", {"nodeLimit": 1, "connectionLimit": 1})
            rnodes = rd["pagination"]["nodeTotal"]
            rconns = rd["pagination"]["connectionTotal"]
            ro.close_session()
            ro.disconnect()

            entry = {
                "nodes": target, "connections": target - 1,
                "addBusesMs": round(t_buses, 2),
                "chainConnectionsMs": round(t_chain, 2),
                "buildTotalMs": round(t_buses + t_chain, 2),
                "validate": lat_summary(vals_val),
                "describe": {"pages": describe_pages, "totalMs": round(describe_total_ms, 2),
                             "bytes": desc_bytes, "nodeTotal": node_total, "connectionTotal": conn_total},
                "inspect": {**lat_summary(vals_insp),
                            "jsonBytes": len(json.dumps(insp_out, separators=(",", ":")).encode("utf-8")),
                            "outputLatencySamples": insp_out.get("outputLatencySamples")},
                "getLatency": lat_summary(vals_lat),
                "updateMetadata": {**lat_summary(meta_vals),
                                   "responseBytesAvg": round(statistics.mean(meta_bytes), 1)},
                "save": {"formatVersion": sv.get("formatVersion"), "ms": round(save_ms, 2),
                         "fileBytes": save_bytes},
                "reopen": {"ms": round(reopen_ms, 2), "validateMs": round(reopen_validate_ms, 2),
                           "nodes": rnodes, "connections": rconns, "valid": bool(rv.get("valid"))},
            }
            entry["ok"] = (entry["save"]["formatVersion"] == 8 and entry["reopen"]["valid"] and
                           rnodes == target and rconns == target - 1 and
                           insp_out.get("valid") is True)
            results.append(entry)
            print(f"[2b5-bench] escala {target:4d} nodos: build={entry['buildTotalMs']:.1f} ms "
                  f"validate={entry['validate']['avgMs']:.2f} ms inspect={entry['inspect']['avgMs']:.2f} ms "
                  f"describe={entry['describe']['totalMs']:.2f} ms/{describe_pages}p "
                  f"save={save_ms:.1f} ms ({save_bytes}B) reopen={reopen_ms:.1f} ms", flush=True)
        return results
    finally:
        try:
            if c is not None:
                c.close_session()
                c.disconnect()
        except Exception:
            pass
        stop_daemon(daemon)


def bench_studio_process(exe_dir, root, logs_dir):
    """Proceso Studio real + daemon WASAPI + MCP + SDK (16 nodos, 18 aristas)."""
    pipe = "dawai-2b5-uibench-" + os.urandom(4).hex()
    token_file = root / "uibench-daemon.token"
    session_token = root / "uibench-session.token"
    resume = root / "uibench.resume"
    daemon = studio = mcp = sdk = reopen = closer = None
    daemon_out = None
    summary = {}
    failures = []

    def check(cond, msg):
        if not cond:
            failures.append(msg)
            print(f"[2b5-bench]   FALLO: {msg}", flush=True)
        else:
            print(f"[2b5-bench]   ok: {msg}", flush=True)
        return bool(cond)

    def wait_state(pred, desc, timeout=15.0):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            try:
                last = studio.state()
            except Exception as e:
                last = {"error": str(e)}
            if pred(last):
                return last
            time.sleep(0.005)
        raise AssertionError(f"timeout esperando {desc}: {json.dumps(last)[:1200]}")

    def studio_cpu_mem():
        return proc_metrics(studio.proc.pid)

    try:
        env = qt_env(exe_dir)
        env["QT_QPA_PLATFORM"] = "windows"
        env["QSG_RHI_BACKEND"] = "opengl"
        env.pop("QT_QUICK_BACKEND", None)
        daemon_out = open(logs_dir / "bench-daemon.log", "w", encoding="utf-8")
        daemon = subprocess.Popen(
            [str(exe_dir / "dawai-core.exe"), "--pipe", pipe, "--token-file", str(token_file),
             "--allow-dir", str(root)],
            stdout=daemon_out, stderr=subprocess.STDOUT)
        for _ in range(400):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists() and daemon.poll() is None, "daemon real iniciado")

        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "Routing Grid Bench",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume),
            "--label", "DAWAI Studio", "--window-size", "1920x1080"], env)
        st = wait_state(lambda s: s.get("connectedMode") and s.get("connectionState") == "connected" and
                        str(s.get("sessionId", "")).startswith("ses_") and s.get("audioReady") is True,
                        "Studio conectado con audio", timeout=20)
        sid = st["sessionId"]
        check(bool(st.get("deviceName")), f"dispositivo WASAPI real: {st.get('deviceName')}")
        studio.command({"action": "open_editor", "key": "arrangement"})

        mcp = McpProc(exe_dir / "daw.exe", [
            "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
            "--session", sid, "--session-token-file", str(session_token), "--label", "MCP Bench"])
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="SDK Bench")
        sdk.connect_and_attach()
        st = wait_state(lambda s: any(c.get("label") == "MCP Bench" for c in s.get("clients", [])),
                        "MCP visible en presencia")
        mcp_actor = next(c["actor"] for c in st["clients"] if c.get("label") == "MCP Bench")
        studio.command({"action": "follow_client", "actor": mcp_actor})
        studio.command({"action": "set_mode", "value": "live_follow"})
        studio.command({"action": "set_surface", "value": "main_editor"})
        wait_state(lambda s: s.get("selectedClientActor") == mcp_actor and s.get("mode") == "live_follow",
                   "Live Follow sobre MCP")

        # --- Construir grafo de 16 nodos / 18 conexiones --------------------
        t0 = time.perf_counter()
        tracks = {}
        for name, pitch in (("Drums", 45), ("Bass", 40), ("Keys", 57), ("Lead", 69)):
            tr = mcp.ok("track.create", {"kind": "midi", "name": name})
            tid = tr["id"]
            cl = mcp.ok("midi.create_clip", {"trackId": tid, "name": name + " Clip",
                                             "startTick": 0, "lengthTicks": 3840})
            mcp.ok("midi.add_note", {"trackId": tid, "clipId": cl["id"], "pitch": pitch,
                                     "startTick": 0, "lengthTicks": 3840, "velocity": 108})
            tracks[name] = tid
        mcp.ok("instrument.set_native", {"trackId": tracks["Lead"], "instrumentId": "dawai.piano",
                                         "preset": "Grand"})
        buses = [mcp.ok("routing.create_bus", {"name": f"Bus {i:02d}"})["id"] for i in range(10)]
        ret = mcp.ok("routing.create_return", {"name": "Space Return"})["id"]
        comp = mcp.ok("effects.add", {"trackId": tracks["Lead"], "kind": "compressor"})["id"]
        eq = mcp.ok("effects.add", {"trackId": tracks["Lead"], "kind": "eq"})["id"]
        mcp.ok("effects.update", {"trackId": tracks["Lead"], "effectId": comp, "params": {
            "thresholdDb": -24.0, "ratio": 4.0, "attackMs": 5.0, "releaseMs": 80.0,
            "lookaheadMs": 10.0, "makeupDb": 1.0}})
        mcp.ok("effects.update", {"trackId": tracks["Lead"], "effectId": eq, "params": {
            "f1": 880.0, "g1": 2.0, "q1": 1.4}})
        # tracks -> buses 0..3
        for idx, name in enumerate(("Drums", "Bass", "Keys", "Lead")):
            mcp.ok("routing.connect", {"sourceNodeId": f"track.{tracks[name]}",
                                       "targetNodeId": f"bus.{buses[idx]}", "kind": "direct",
                                       "replaceDirect": True,
                                       "connectionId": f"route.{name.lower()}.bus"})
        # cadena buses 3..9 y buses 0..2 hacia 5..7
        chain = [(buses[3], buses[4]), (buses[4], buses[5]), (buses[5], buses[6]),
                 (buses[6], buses[7]), (buses[7], buses[8]), (buses[8], buses[9]),
                 (buses[0], buses[5]), (buses[1], buses[6]), (buses[2], buses[7])]
        for a, b in chain:
            mcp.ok("routing.connect", {"sourceNodeId": f"bus.{a}", "targetNodeId": f"bus.{b}",
                                       "kind": "direct", "replaceDirect": True,
                                       "connectionId": f"chain.{a}.{b}"})
        send_lead = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{tracks['Lead']}", "targetNodeId": f"return.{ret}",
            "kind": "send", "sendMode": "pre_fader", "gainDb": -6.0,
            "connectionId": "send.lead.return"})["connection"]["id"]
        send_drums = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{tracks['Drums']}", "targetNodeId": f"bus.{buses[8]}",
            "kind": "send", "sendMode": "post_fader", "gainDb": -9.0,
            "connectionId": "send.drums.bus8"})["connection"]["id"]
        sidechain = mcp.ok("routing.connect", {
            "sourceNodeId": f"track.{tracks['Drums']}", "targetNodeId": f"track.{tracks['Lead']}",
            "kind": "sidechain", "targetEffectId": comp,
            "connectionId": "sidechain.drums.lead"})["connection"]["id"]
        # metadata visual: layout compacto (sin publicar DSP)
        layout = {}
        for i, name in enumerate(("Drums", "Bass", "Keys", "Lead")):
            layout[f"track.{tracks[name]}"] = (40, 30 + i * 115, ["#FF8F2B", "#3EC4C4", "#6FB6FF", "#A370E0"][i])
        for i, bid in enumerate(buses):
            col = i // 5
            row = i % 5
            layout[f"bus.{bid}"] = (330 + col * 170, 40 + row * 92, "#EEC64E")
        layout[f"return.{ret}"] = (700, 165, "#3EC4C4")
        layout["master"] = (900, 190, "#FF8F2B")
        cmds = [{"command": "routing.update_node_metadata",
                 "params": {"nodeId": nid, "x": x, "y": y, "color": c}}
                for nid, (x, y, c) in layout.items()]
        rev_before = sdk.snapshot()["revision"]
        mcp.ok("system.batch", {"commands": cmds}, extra={"_opId": "bench-layout"})
        setup_ms = (time.perf_counter() - t0) * 1000.0
        st = wait_state(lambda s: s.get("activeEditor") == "routing_grid" and
                        s.get("routingNodeCount") == 16 and s.get("routingConnectionCount") == 18 and
                        s.get("routingValid") is True and int(s.get("routingLatencySamples") or 0) >= 480,
                        "Studio con Routing Grid 16 nodos / 18 conexiones", timeout=15)
        check(sdk.snapshot()["revision"] == rev_before + 1, "batch visual incrementa revision una vez")
        check(st.get("routingLatencySamples", 0) >= 480, "PDC/latencia real >= 480")
        studio.command({"action": "routing_set_inspector", "visible": True})
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "clear_highlights"})
        studio.command({"action": "routing_fit"})
        time.sleep(0.25)

        # --- Reposo ---------------------------------------------------------
        studio.command({"action": "perf_reset"})
        mem0, cpu0 = studio_cpu_mem()
        t_idle = time.perf_counter()
        time.sleep(2.0)
        mem1, cpu1 = studio_cpu_mem()
        st_idle = studio.state()
        idle_cpu = ((cpu1 - cpu0) / max(0.001, time.perf_counter() - t_idle) * 100.0) if cpu0 is not None else None
        print(f"[2b5-bench] studio idle cpu={idle_cpu:.2f}% mem={mem1/1048576:.1f} MB "
              f"frames={st_idle.get('frameCount')}", flush=True)

        # --- Resync / reconnect (con routing real) --------------------------
        resync0 = int(st_idle.get("resyncCount") or 0)
        t0 = time.perf_counter()
        studio.command({"action": "resync"})
        st_res = wait_state(lambda s: int(s.get("resyncCount") or 0) > resync0 and
                            s.get("routingNodeCount") == 16 and s.get("routingConnectionCount") == 18 and
                            s.get("routingValid") is True and s.get("connectionState") == "connected",
                            "resync con routing", timeout=10)
        resync_ms = (time.perf_counter() - t0) * 1000.0
        rc0 = int(st_res.get("resyncCount") or 0)
        t0 = time.perf_counter()
        studio.command({"action": "reconnect"})
        st_rc = wait_state(lambda s: s.get("connectionState") == "connected" and
                           s.get("sessionId") == sid and int(s.get("resyncCount") or 0) > rc0 and
                           s.get("routingNodeCount") == 16 and s.get("routingConnectionCount") == 18 and
                           s.get("routingValid") is True, "reconnect con routing", timeout=20)
        reconnect_ms = (time.perf_counter() - t0) * 1000.0
        studio.command({"action": "routing_fit"})
        time.sleep(0.15)
        check(st_rc.get("sessionId") == sid, "reconnect conserva sesion")
        print(f"[2b5-bench] resync={resync_ms:.1f} ms reconnect={reconnect_ms:.1f} ms", flush=True)

        # --- Reproduccion real + hot params + frames medidores --------------
        mcp.ok("transport.play", {})
        st = wait_state(lambda s: s.get("playing") is True and s.get("audioReady") is True and
                        s.get("routingLevelsAvailable") is True, "reproduccion WASAPI", timeout=10)
        # Esperar medidores reales
        deadline = time.time() + 8
        st = studio.state()
        while time.time() < deadline:
            st = studio.state()
            nodes_w = st.get("routingNodes") or []
            if any((n.get("level") or {}).get("peakL", 0) > 1e-4 for n in nodes_w):
                break
            time.sleep(0.05)
        studio.command({"action": "routing_refresh"})
        st_before = studio.state()
        eng_before = st_before.get("routingEngine") or {}
        studio.command({"action": "perf_reset"})
        mem_p0, cpu_p0 = studio_cpu_mem()
        t0 = time.perf_counter()
        hot_mcp_ms = []
        hot_values = [-6.0, -7.5, -9.0, -10.5]
        i = 0
        while time.perf_counter() - t0 < 3.0:
            ts = time.perf_counter()
            mcp.tool("routing.set_send_gain", {"connectionId": send_lead,
                                                "gainDb": hot_values[i % len(hot_values)]})
            hot_mcp_ms.append((time.perf_counter() - ts) * 1000.0)
            i += 1
            rest = 0.12 - (time.perf_counter() - ts)
            if rest > 0:
                time.sleep(rest)
        playback_wall = time.perf_counter() - t0
        mem_p1, cpu_p1 = studio_cpu_mem()
        st_after = studio.state()
        eng_after = st_after.get("routingEngine") or {}
        playback_cpu = ((cpu_p1 - cpu_p0) / playback_wall * 100.0) if cpu_p0 is not None else None
        check(st_after.get("playing") is True, "audio sigue reproduciendo")
        check(int(eng_after.get("callbackOverruns") or 0) <= 2,
              f"callbackOverruns reales={eng_after.get('callbackOverruns')}")
        check(int(eng_after.get("hotParameterUpdates") or 0) > int(eng_before.get("hotParameterUpdates") or 0),
              "hotParameterUpdates incrementa durante playback")
        check(int(eng_after.get("fullPublications") or 0) == int(eng_before.get("fullPublications") or 0),
              "hot params no incrementan fullPublications")
        check(int(eng_after.get("topologyTransitions") or 0) == int(eng_before.get("topologyTransitions") or 0),
              "hot params no incrementan topologyTransitions")
        frames_play = {
            "elapsedMs": round(st_after.get("perfElapsedMs", 0.0), 1),
            "frames": st_after.get("frameCount"),
            "fpsAvg": round(st_after.get("fpsAvg", 0.0), 2),
            "intervalAvgMs": round(st_after.get("frameIntervalAvgMs", 0.0), 2),
            "intervalP95Ms": round(st_after.get("frameIntervalP95Ms", 0.0), 2),
            "intervalMaxMs": round(st_after.get("frameIntervalMaxMs", 0.0), 2),
        }
        playback = {
            "wallMs": round(playback_wall * 1000.0, 1),
            "device": st_after.get("deviceName"),
            "cpuPercent": round(playback_cpu, 2) if playback_cpu is not None else None,
            "mcpHotUpdates": len(hot_mcp_ms),
            "mcpHotLatency": lat_summary(hot_mcp_ms),
            "frames": frames_play,
            "engineBefore": eng_before, "engineAfter": eng_after,
            "levelsAvailable": st_after.get("routingLevelsAvailable"),
            "nodesWithSignal": sum(1 for n in (st_after.get("routingNodes") or [])
                                   if (n.get("level") or {}).get("peakL", 0) > 1e-4),
            "positionTicks": st_after.get("positionTicks"),
        }
        print(f"[2b5-bench] playback cpu={playback_cpu:.1f}% fps={frames_play['fpsAvg']:.1f} "
              f"frames={frames_play['frames']} hotUpdates={len(hot_mcp_ms)} "
              f"hotP95={playback['mcpHotLatency']['p95Ms']:.2f} ms "
              f"overruns={eng_after.get('callbackOverruns')} signals={playback['nodesWithSignal']}", flush=True)

        # --- Latencia MCP -> GUI (set_send_gain) ----------------------------
        gui_vals = []
        mcp_vals = []
        for it in range(16):
            val = -11.0 if it % 2 == 0 else -12.5
            t0 = time.perf_counter()
            ok, payload = mcp.tool("routing.set_send_gain", {"connectionId": send_lead, "gainDb": val})
            t_mcp = time.perf_counter()
            mcp_vals.append((t_mcp - t0) * 1000.0)
            if not ok:
                raise RuntimeError(f"set_send_gain fallo: {payload}")
            deadline = time.time() + 2.0
            matched = False
            while time.time() < deadline:
                s = studio.state()
                for c in s.get("routingConnections") or []:
                    if c.get("id") == send_lead and abs(float(c.get("gainDb") or 0) - val) < 1e-6:
                        matched = True
                        break
                if matched:
                    break
            if not matched:
                raise AssertionError(f"Studio no convergio gain {val}")
            gui_vals.append((time.perf_counter() - t0) * 1000.0)
            time.sleep(0.03)
        gui_lat = lat_summary(gui_vals)
        mcp_lat = lat_summary(mcp_vals)
        print(f"[2b5-bench] MCP->GUI set_send_gain: avg={gui_lat['avgMs']:.2f} "
              f"p95={gui_lat['p95Ms']:.2f} max={gui_lat['maxMs']:.2f} ms "
              f"(MCP RTT avg={mcp_lat['avgMs']:.2f} ms)", flush=True)

        # --- Live Follow: navegacion entre nodos por metadata visual --------
        nav_vals = []
        follow_ok = True
        node_a = f"track.{tracks['Drums']}"
        node_b = f"track.{tracks['Bass']}"
        studio.command({"action": "routing_set_inspector", "visible": True})
        for it in range(10):
            nid = node_a if it % 2 == 0 else node_b
            x = 42.0 + (it % 3)
            y = (31.0 if nid == node_a else 146.0) + (it % 2)
            t0 = time.perf_counter()
            ok, payload = mcp.tool("routing.update_node_metadata",
                                   {"nodeId": nid, "x": x, "y": y})
            if not ok:
                raise RuntimeError(f"update_node_metadata fallo: {payload}")
            deadline = time.time() + 2.0
            matched = False
            while time.time() < deadline:
                s = studio.state()
                if (s.get("followContext") or {}).get("routingId") == nid and \
                        s.get("routingSelectedNodeId") == nid:
                    matched = True
                    break
                time.sleep(0.004)
            if not matched:
                follow_ok = False
                break
            nav_vals.append((time.perf_counter() - t0) * 1000.0)
            time.sleep(0.04)
        nav_lat = lat_summary(nav_vals)
        check(follow_ok, "Live Follow navega a nodos alternos durante playback")
        print(f"[2b5-bench] Live Follow nav: avg={nav_lat['avgMs']:.2f} "
              f"p95={nav_lat['p95Ms']:.2f} ms", flush=True)

        # --- Frames bajo zoom interactivo real ------------------------------
        studio.command({"action": "routing_clear_selection"})
        studio.command({"action": "routing_fit"})
        time.sleep(0.12)
        studio.command({"action": "perf_reset"})
        mem_z0, cpu_z0 = studio_cpu_mem()
        t0 = time.perf_counter()
        ack_vals = []
        commands = 0
        zoom_in = True
        while time.perf_counter() - t0 < 2.0:
            ts = time.perf_counter()
            studio.command({"action": "routing_zoom_in" if zoom_in else "routing_zoom_out"})
            ack_vals.append((time.perf_counter() - ts) * 1000.0)
            zoom_in = not zoom_in
            commands += 1
        zoom_wall = time.perf_counter() - t0
        st_zoom = studio.state()
        mem_z1, cpu_z1 = studio_cpu_mem()
        zoom_cpu = ((cpu_z1 - cpu_z0) / zoom_wall * 100.0) if cpu_z0 is not None else None
        studio.command({"action": "routing_fit"})
        frames_zoom = {
            "elapsedMs": round(st_zoom.get("perfElapsedMs", 0.0), 1),
            "frames": st_zoom.get("frameCount"),
            "fpsAvg": round(st_zoom.get("fpsAvg", 0.0), 2),
            "intervalAvgMs": round(st_zoom.get("frameIntervalAvgMs", 0.0), 2),
            "intervalP95Ms": round(st_zoom.get("frameIntervalP95Ms", 0.0), 2),
            "intervalMaxMs": round(st_zoom.get("frameIntervalMaxMs", 0.0), 2),
        }
        zoom = {"wallMs": round(zoom_wall * 1000.0, 1), "commands": commands,
                "ackLatency": lat_summary(ack_vals), "cpuPercent": round(zoom_cpu, 2),
                "frames": frames_zoom}
        print(f"[2b5-bench] zoom interactivo: commands={commands} fps={frames_zoom['fpsAvg']:.1f} "
              f"frames={frames_zoom['frames']} p95Frame={frames_zoom['intervalP95Ms']:.2f} ms "
              f"cpu={zoom_cpu:.1f}%", flush=True)

        # --- Render offline + guardado v8 + reapertura ----------------------
        mcp.ok("transport.stop", {})
        wait_state(lambda s: s.get("playing") is False, "transporte detenido", timeout=5)
        wav_path = root / "bench_offline.wav"
        t0 = time.perf_counter()
        rr = mcp.ok("render.offline", {"outputPath": str(wav_path), "startTick": 0, "endTick": 3840})
        offline_ms = (time.perf_counter() - t0) * 1000.0
        stats = rr.get("stats", rr)
        check(wav_path.exists() and wav_path.read_bytes()[:4] == b"RIFF" and
              float(stats.get("peak") or 0) > 0.01, "render offline real con senal")

        proj_path = root / "routing_bench_16.daw.json"
        t0 = time.perf_counter()
        sv = mcp.ok("project.save", {"path": str(proj_path), "pretty": True})
        bench_save_ms = (time.perf_counter() - t0) * 1000.0
        doc = json.loads(proj_path.read_text(encoding="utf-8"))
        check(sv.get("formatVersion") == 8 and doc.get("formatVersion") == 8, "guardado v8")
        pj = doc.get("project", {})
        check(len(pj.get("routing", {}).get("nodes", [])) == 16 and
              len(pj.get("routing", {}).get("connections", [])) == 18, "v8 contiene 16 nodos / 18 conexiones")
        raw = proj_path.read_text(encoding="utf-8")
        check('"sends"' not in raw and "sidechainTrackId" not in raw,
              "v8 sin duplicar proyecciones legacy")

        reopen = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="bench-reopen")
        reopen.connect()
        reopen.create_session("Bench Reopen", audio=False)
        reopen_path = root / "routing_bench_16_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        t0 = time.perf_counter()
        reopen.call("project.load", {"path": str(reopen_path)})
        bench_reopen_ms = (time.perf_counter() - t0) * 1000.0
        rv = reopen.call("routing.validate", {})
        rd = reopen.call("routing.describe", {"nodeLimit": 1, "connectionLimit": 1})
        check(bool(rv.get("valid")) and rd["pagination"]["nodeTotal"] == 16 and
              rd["pagination"]["connectionTotal"] == 18, "reapertura v8 valida con routing intacto")
        reopen.close_session()
        reopen.disconnect()
        reopen = None

        summary = {
            "ok": len(failures) == 0,
            "failures": failures,
            "sessionId": sid,
            "setup": {"ms": round(setup_ms, 1), "nodes": 16, "connections": 18,
                      "tracks": 4, "buses": 10, "returns": 1,
                      "sendLead": send_lead, "sendDrums": send_drums, "sidechain": sidechain},
            "device": {"name": st.get("deviceName"), "audioReady": st.get("audioReady")},
            "idle": {
                "durationS": 2.0,
                "studioCpuPercent": round(idle_cpu, 3) if idle_cpu is not None else None,
                "studioWorkingSetMb": round(mem1 / 1048576.0, 2) if mem1 else None,
                "framesRendered": st_idle.get("frameCount"),
                "notes": "render bajo demanda: sin animacion no hay frames nuevos",
            },
            "resync": {"ms": round(resync_ms, 2), "converged": True},
            "reconnect": {"ms": round(reconnect_ms, 2), "converged": True,
                          "sessionId": st_rc.get("sessionId")},
            "playback": playback,
            "mcpToGui": {"setSendGain": gui_lat, "mcpRoundTrip": mcp_lat},
            "liveFollowNavigation": {**nav_lat, "navigated": follow_ok},
            "interactiveZoom": zoom,
            "offlineRender": {"ms": round(offline_ms, 2), "stats": stats,
                              "wavBytes": wav_path.stat().st_size},
            "saveReopen": {"saveMs": round(bench_save_ms, 2), "fileBytes": proj_path.stat().st_size,
                           "formatVersion": sv.get("formatVersion"),
                           "reopenMs": round(bench_reopen_ms, 2)},
        }
        print(f"[2b5-bench] offline={offline_ms:.1f} ms save={bench_save_ms:.1f} ms "
              f"reopen={bench_reopen_ms:.1f} ms ok={summary['ok']}", flush=True)
        return summary
    finally:
        for obj in (reopen,):
            try:
                if obj is not None:
                    obj.close_session()
                    obj.disconnect()
            except Exception:
                pass
        for obj in (studio,):
            try:
                if obj is not None:
                    rc = obj.quit()
                    print(f"[2b5-bench] Studio cierre rc={rc}", flush=True)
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
            if closer is None and token_file.exists() and pipe:
                closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="bench-closer")
                closer.connect()
                closer._meta("daemon.shutdown")
                closer.disconnect()
        except Exception:
            pass
        if daemon is not None:
            try:
                daemon.wait(timeout=8)
            except Exception:
                stop_daemon(daemon)
        if daemon_out is not None:
            try:
                daemon_out.close()
            except Exception:
                pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out", default=str(ROOT / "docs" / "qt6-migration" / "phase2b5" /
                                        "benchmarks" / "bench_routing.json"))
    ap.add_argument("--skip-ui", action="store_true")
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    logs_dir = out_path.parent.parent / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b5-bench-"))
    log_lines = []
    log_path = out_path.parent / "bench_routing.log"
    log_file = open(log_path, "w", encoding="utf-8")
    orig_stdout = sys.stdout

    class _Tee:
        def __init__(self, a, b):
            self.a = a
            self.b = b

        def write(self, s):
            self.a.write(s)
            self.b.write(s)
            return len(s)

        def flush(self):
            self.a.flush()
            self.b.flush()

    sys.stdout = _Tee(orig_stdout, log_file)

    def log(msg):
        print(msg, flush=True)
        log_lines.append(msg)

    results = {"exeDir": str(exe_dir), "startedAt": time.strftime("%Y-%m-%dT%H:%M:%S"),
               "scale": [], "ok": False}
    try:
        log(f"[2b5-bench] root={root}")
        t0 = time.time()
        ref = bench_reference_project(exe_dir, root)
        results["referenceProject"] = ref
        log(f"[2b5-bench] referencia completada en {time.time() - t0:.1f}s")
        try:
            scale = bench_routing_scale(exe_dir, root)
            results["scale"] = scale
            results["routingScale"] = scale
        except Exception as exc:
            results["scaleError"] = f"{exc}\n{traceback.format_exc()}"
            log(f"[2b5-bench] ERROR escala: {exc}\n{traceback.format_exc()}")
        if not args.skip_ui:
            ui = bench_studio_process(exe_dir, root, logs_dir)
            results["studioProcess"] = ui
        results["ok"] = bool(ref.get("ok") and results.get("scale") and
                             all(s.get("ok") for s in results["scale"]) and
                             (args.skip_ui or (results.get("studioProcess") or {}).get("ok")))
        results["elapsedSeconds"] = round(time.time() - t0, 1)
        out_path.write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        scripts_dir = out_path.parent / "scripts"
        scripts_dir.mkdir(exist_ok=True)
        shutil.copy2(pathlib.Path(__file__), scripts_dir / "phase2b5_bench.py")
        log(f"[2b5-bench] RESULTADO: {'OK' if results['ok'] else 'FAIL'} -> {out_path}")
        return 0 if results["ok"] else 1
    except Exception as exc:
        results["error"] = f"{exc}\n{traceback.format_exc()}"
        log(f"[2b5-bench] EXCEPCION: {exc}\n{traceback.format_exc()}")
        out_path.write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        return 1
    finally:
        sys.stdout = orig_stdout
        try:
            log_file.flush()
            log_file.close()
        except Exception:
            pass
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
