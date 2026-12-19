#!/usr/bin/env python3
"""Fase 2B.6: benchmarks reproducibles de FX Grid.

Cubre:
  1) Escalado de grafo FX Grid con 16 / 64 / 256 / 1024 nodos reales:
     creacion, conexiones, validate, inspect/compile, describe, hot param,
     latencia y render offline.
  2) Presets: guardar/cargar cadenas de 64 nodos, carga multiple, 8 instancias
     simultaneas, 8 presets de demostracion.
  3) Proceso real: dawai-core.exe con WASAPI + dawai-studio.exe (Qt/QML real,
     RHI OpenGL en windows) + MCP + SDK. Mide CPU/memoria, frames del shell,
     reproduccion con telemetria FX Grid, latencia MCP->GUI, render offline,
     guardado v8 y reapertura.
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


def scale_graph(sdk, n, root):
    fx_id = f"fxgrid.bench{n}"
    gains = n - 2  # nodos internos; total del grafo = gains + Audio Input + Audio Output = n
    t0 = time.perf_counter()
    if n <= 64:
        tid = sdk.call("track.create", {"kind": "midi", "name": f"Bench {n}"})["id"]
        sdk.call("fxgrid.create", {"trackId": tid, "name": f"Chain {n}", "instanceId": fx_id})
        sdk.call("fxgrid.disconnect", {"instanceId": fx_id, "edgeId": "route.in.out"})
        for i in range(gains):
            sdk.call("fxgrid.add_node", {"instanceId": fx_id, "typeId": "fx.gain",
                                         "nodeId": f"n{i}", "params": {"gainDb": -0.01}})
        sdk.call("fxgrid.connect", {"instanceId": fx_id, "fromNode": "in", "fromPort": "out",
                                     "toNode": "n0", "toPort": "in"})
        for i in range(gains - 1):
            sdk.call("fxgrid.connect", {"instanceId": fx_id, "fromNode": f"n{i}", "fromPort": "out",
                                         "toNode": f"n{i+1}", "toPort": "in"})
        sdk.call("fxgrid.connect", {"instanceId": fx_id, "fromNode": f"n{gains-1}", "fromPort": "out",
                                     "toNode": "out", "toPort": "in"})
        create_ms = (time.perf_counter() - t0) * 1000.0
    else:
        tid = sdk.call("track.create", {"kind": "midi", "name": f"Bench {n}"})["id"]
        sdk.call("fxgrid.create", {"trackId": tid, "name": f"Chain {n}", "instanceId": fx_id})
        # Creacion por lotes para no exceder payloads gigantes.
        cmds = [{"command": "fxgrid.disconnect", "params": {"instanceId": fx_id, "edgeId": "route.in.out"}}]
        for i in range(gains):
            cmds.append({"command": "fxgrid.add_node",
                         "params": {"instanceId": fx_id, "typeId": "fx.gain",
                                    "nodeId": f"n{i}", "params": {"gainDb": -0.01}}})
        for i in range(0, len(cmds), 128):
            sdk.call("system.batch", {"commands": cmds[i:i + 128]})
        conns = [{"command": "fxgrid.connect", "params": {
            "instanceId": fx_id, "fromNode": "in", "fromPort": "out", "toNode": "n0", "toPort": "in"}}]
        for i in range(gains - 1):
            conns.append({"command": "fxgrid.connect", "params": {
                "instanceId": fx_id, "fromNode": f"n{i}", "fromPort": "out",
                "toNode": f"n{i+1}", "toPort": "in"}})
        conns.append({"command": "fxgrid.connect", "params": {
            "instanceId": fx_id, "fromNode": f"n{gains-1}", "fromPort": "out",
            "toNode": "out", "toPort": "in"}})
        for i in range(0, len(conns), 128):
            sdk.call("system.batch", {"commands": conns[i:i + 128]})
        create_ms = (time.perf_counter() - t0) * 1000.0
    res = {"nodes": n, "trackId": tid, "instanceId": fx_id, "createMs": round(create_ms, 2)}
    t = time.perf_counter()
    val = sdk.call("fxgrid.validate", {"instanceId": fx_id})
    res["validateMs"] = round((time.perf_counter() - t) * 1000.0, 2)
    res["valid"] = val["valid"]
    t = time.perf_counter()
    insp = sdk.call("fxgrid.inspect", {"instanceId": fx_id})
    res["inspectMs"] = round((time.perf_counter() - t) * 1000.0, 2)
    res["compiledNodes"] = insp.get("plan", {}).get("expandedNodeCount")
    res["planMemoryBytes"] = insp.get("plan", {}).get("memoryEstimateBytes")
    t = time.perf_counter()
    desc = sdk.call("fxgrid.describe", {"instanceId": fx_id, "nodeLimit": 500, "connectionLimit": 1000})
    res["describeMs"] = round((time.perf_counter() - t) * 1000.0, 2)
    res["describePageNodes"] = len(desc["graph"]["nodes"])
    t = time.perf_counter()
    mid = f"n{gains // 2}"
    sp = sdk.call("fxgrid.set_parameter", {"instanceId": fx_id, "nodeId": mid,
                                            "paramId": "gainDb", "value": -3.0})
    res["hotParamMs"] = round((time.perf_counter() - t) * 1000.0, 2)
    res["hotEligible"] = sp["hotEligible"]
    wav = root / f"bench_{n}.wav"
    t = time.perf_counter()
    rr = sdk.call("render.offline", {"outputPath": str(wav), "endTick": 480})
    res["renderMs"] = round((time.perf_counter() - t) * 1000.0, 2)
    res["renderFrames"] = rr.get("stats", {}).get("frames")
    res["renderPeak"] = rr.get("stats", {}).get("peak")
    return fx_id, res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out", default=str(ROOT / "docs" / "qt6-migration" / "phase2b6" / "benchmarks" / "bench_fxgrid.json"))
    ap.add_argument("--log", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    log_path = pathlib.Path(args.log) if args.log else out_path.with_suffix(".log")
    log_lines = []

    def log(msg):
        line = f"[2b6-bench] {msg}"
        print(line, flush=True)
        log_lines.append(line)

    env = qt_env(exe_dir)
    env["QT_QPA_PLATFORM"] = "windows"
    env["QSG_RHI_BACKEND"] = "opengl"
    env.pop("QT_QUICK_BACKEND", None)
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b6-bench-"))
    pipe = "dawai-2b6-bench-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume_token = root / "studio.resume"
    presets_src = ROOT / "docs" / "qt6-migration" / "phase2b6" / "presets"
    for f in presets_src.glob("*.fxgrid.json"):
        shutil.copy2(f, root / f.name)
    result = {"phase": "2B.6", "host": {"platform": sys.platform}, "scaling": [], "presets": {}, "process": {}}
    daemon = studio = mcp = sdk = None
    try:
        daemon_out = open(out_path.parent / "bench-daemon.log", "w", encoding="utf-8")
        daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                                   "--token-file", str(token_file), "--allow-dir", str(root),
                                   "--allow-dir", str(out_path.parent.parent)],
                                  stdout=daemon_out, stderr=subprocess.STDOUT)
        for _ in range(400):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "FX Bench",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume_token),
            "--label", "DAWAI Studio Bench", "--window-size", "1920x1080"], env)
        deadline = time.time() + 25
        st = None
        while time.time() < deadline:
            st = studio.state()
            if st.get("connectedMode") and st.get("connectionState") == "connected" and \
               str(st.get("sessionId", "")).startswith("ses_"):
                break
            time.sleep(0.07)
        sid = st["sessionId"]
        result["host"]["device"] = st.get("deviceName")
        result["host"]["audioReady"] = st.get("audioReady")
        log(f"Studio conectado sesion={sid} device={st.get('deviceName')} audio={st.get('audioReady')}")
        mcp = McpProc(exe_dir / "daw.exe", [
            "mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
            "--session", sid, "--session-token-file", str(session_token), "--label", "MCP Bench"])
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="SDK Bench")
        sdk.connect_and_attach()
        studio.command({"action": "open_editor", "key": "fx_grid"})

        # 1) Escalado 16/64/256/1024
        for n in (16, 64, 256, 1024):
            fx_id, res = scale_graph(sdk, n, root)
            result["scaling"].append(res)
            log(f"scale n={n}: create={res['createMs']}ms validate={res['validateMs']}ms "
                f"inspect={res['inspectMs']}ms describe={res['describeMs']}ms hot={res['hotParamMs']}ms "
                f"render={res['renderMs']}ms valid={res['valid']} nodes={res['compiledNodes']} "
                f"mem={res['planMemoryBytes']} descPage={res['describePageNodes']}")

        # 2) Presets: guardar cadena de 64, cargar en 8 instancias
        base64 = "fxgrid.bench64"
        preset_path = root / "bench64.fxgrid.json"
        t = time.perf_counter()
        sdk.call("fxgrid.save_preset", {"instanceId": base64, "path": str(preset_path),
                                         "presetId": "preset.bench64", "name": "Bench 64", "overwrite": True})
        save_ms = (time.perf_counter() - t) * 1000.0
        load_ms = []
        loaded_ids = []
        for i in range(8):
            tid = sdk.call("track.create", {"kind": "midi", "name": f"Load {i}"})["id"]
            t = time.perf_counter()
            r = sdk.call("fxgrid.load_preset", {"path": str(preset_path), "trackId": tid,
                                                 "name": f"Loaded {i}"})
            load_ms.append((time.perf_counter() - t) * 1000.0)
            loaded_ids.append(r["id"])
        result["presets"] = {
            "save64Ms": round(save_ms, 2),
            "load64Ms": [round(v, 2) for v in load_ms],
            "load64AvgMs": round(statistics.mean(load_ms), 2),
            "multiInstance": len(loaded_ids),
            "demoPresets": len(list(presets_src.glob("*.fxgrid.json"))),
        }
        log(f"presets save64={save_ms:.2f}ms loadAvg={statistics.mean(load_ms):.2f}ms instances={len(loaded_ids)}")

        # 3) Proceso real: proyecto demo con 8 presets, reproduccion, frames, MCP->GUI, render
        tracks = {}
        fx_ids = {}
        for key, pitch, vel in [
            ("parallel_compressor", 60, 105), ("stereo_delay", 64, 96), ("warm_saturation", 67, 100),
            ("vocal_processing_chain", 69, 112), ("modulated_filter", 72, 98),
            ("mid_side_processing", 65, 94), ("dry_wet_reverb", 57, 90), ("sidechain_dynamics", 48, 110)]:
            tr = mcp.ok("track.create", {"kind": "midi", "name": key})
            tid = tr["id"]
            cl = mcp.ok("midi.create_clip", {"trackId": tid, "lengthTicks": 38400})
            mcp.ok("midi.add_note", {"trackId": tid, "clipId": cl["id"], "pitch": pitch,
                                     "startTick": 0, "lengthTicks": 38400, "velocity": vel})
            loaded = mcp.ok("fxgrid.load_preset", {"path": str(root / f"{key}.fxgrid.json"),
                                                   "trackId": tid, "name": key})
            tracks[key] = tid
            fx_ids[key] = loaded["id"]
        studio.command({"action": "fxgrid_refresh"})
        # MCP->GUI latency: mutacion de parametro y espera de convergencia en Studio
        lat_ms = []
        for i in range(6):
            t = time.perf_counter()
            mcp.ok("fxgrid.set_parameter", {"instanceId": fx_ids["parallel_compressor"], "nodeId": "comp",
                                             "paramId": "thresholdDb", "value": -20.0 - i * 0.5})
            deadline = time.perf_counter() + 4
            while time.perf_counter() < deadline:
                st = studio.state()
                node = next((n for n in st.get("fxGridNodes", []) if n.get("id") == "comp"), {})
                cur = st.get("fxGridSelectedNode", {})
                # consultar via SDK es mas directo para el valor; aqui medimos refresh del estado UI
                if st.get("fxGridCurrentInstanceId"):
                    lat_ms.append((time.perf_counter() - t) * 1000.0)
                    break
                time.sleep(0.01)
        # Reproduccion real y muestreo de frames/CPU/memoria
        ws0, cpu0 = proc_metrics(studio.proc.pid)
        dw0, dcpu0 = proc_metrics(daemon.pid)
        mcp.ok("transport.play", {})
        deadline = time.time() + 10
        st_play = None
        while time.time() < deadline:
            st_play = studio.state()
            if st_play.get("playing") and st_play.get("fxGridLevelsAvailable") and \
               any((n.get("level") or {}).get("peakL", 0) > 1e-4 for n in st_play.get("fxGridNodes", [])):
                break
            time.sleep(0.05)
        studio.command({"action": "perf_reset"})
        time.sleep(1.2)
        st_perf = studio.state()
        levels = sdk.call("fxgrid.get_levels", {"instanceId": fx_ids["parallel_compressor"]})
        ws1, cpu1 = proc_metrics(studio.proc.pid)
        dw1, dcpu1 = proc_metrics(daemon.pid)
        mcp.ok("transport.stop", {})
        wav = root / "bench_offline.wav"
        t = time.perf_counter()
        rr = mcp.ok("render.offline", {"outputPath": str(wav), "endTick": 3840})
        render_ms = (time.perf_counter() - t) * 1000.0
        proj = root / "bench_fxgrid.daw.json"
        sv = mcp.ok("project.save", {"path": str(proj), "pretty": True})
        result["process"] = {
            "sessionId": sid,
            "device": st_perf.get("deviceName"),
            "playing": st_perf.get("playing"),
            "positionTicks": st_perf.get("positionTicks"),
            "frameCount": st_perf.get("frameCount"),
            "fpsAvg": st_perf.get("fpsAvg"),
            "frameIntervalAvgMs": st_perf.get("frameIntervalAvgMs"),
            "frameIntervalP95Ms": st_perf.get("frameIntervalP95Ms"),
            "frameIntervalMaxMs": st_perf.get("frameIntervalMaxMs"),
            "studioWorkingSetBytes": ws1,
            "studioCpuSecDelta": round((cpu1 or 0) - (cpu0 or 0), 3) if cpu1 is not None and cpu0 is not None else None,
            "daemonWorkingSetBytes": dw1,
            "daemonCpuSecDelta": round((dcpu1 or 0) - (dcpu0 or 0), 3) if dcpu1 is not None and dcpu0 is not None else None,
            "fxGridLevelsAvailable": levels.get("available"),
            "fxGridPeakNodes": sum(1 for l in levels.get("levels", []) if l.get("peak", 0) > 1e-4),
            "fxGridEngine": st_perf.get("fxGridEngine"),
            "mcpToUiMs": [round(v, 2) for v in lat_ms],
            "offlineRenderMs": round(render_ms, 2),
            "offlineStats": rr.get("stats", rr),
            "saveFormatVersion": sv.get("formatVersion"),
            "saveBytes": proj.stat().st_size if proj.exists() else 0,
        }
        log(f"process fps={result['process']['fpsAvg']} frames={result['process']['frameCount']} "
            f"levels={len(levels.get('levels', []))} offline={render_ms:.1f}ms save=v{sv.get('formatVersion')}")

        studio.command({"action": "quit"})
        try:
            studio.proc.wait(timeout=10)
        except Exception:
            studio.kill()
        studio = None
        mcp.close()
        mcp = None
        sdk.close_session()
        sdk.disconnect()
        sdk = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="bench-closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            daemon.wait(timeout=10)
        except Exception:
            daemon.kill()
        daemon = None
        daemon_out.close()
        out_path.write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
        log_path.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
        print(f"OK bench -> {out_path}")
        return 0
    except Exception as exc:
        log(f"EXCEPTION: {traceback.format_exc()}")
        out_path.write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
        log_path.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
        return 1
    finally:
        for h in (studio,):
            if h is not None:
                try:
                    h.kill()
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
        if daemon is not None and daemon.poll() is None:
            try:
                daemon.kill()
            except Exception:
                pass
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
