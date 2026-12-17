#!/usr/bin/env python3
"""Fase 2B.2: benchmark de sesion compartida (stress 50 pistas / 300 clips / 20k notas).

Mide latencia IPC/request, latencia push de ChangeSet, tamano de ChangeSet,
snapshot completo, reconexion/resync, batch grande, comportamiento durante
reproduccion real, CPU/memoria en reposo del daemon. Usa daemon y SDK reales.

Uso: python scripts/phase2b2_bench.py [--exe-dir build/core-release/Release] [--out docs/qt6-migration/phase2b2/perf_results.json]
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import pathlib
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import SessionEventStream, SharedSessionClient  # noqa: E402


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("DAWAI_EXE_DIR")
    if env:
        return pathlib.Path(env)
    for rel in ("build/core-release/Release", "build/qt-release/Release"):
        p = ROOT / rel
        if (p / "dawai-core.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


def pct(values, p):
    if not values:
        return 0.0
    s = sorted(values)
    idx = min(len(s) - 1, max(0, int(round((p / 100.0) * (len(s) - 1)))))
    return s[idx]


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]


def proc_metrics(pid):
    """Devuelve (working_set_bytes, cpu_seconds) o (None, None)."""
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    core_exe = exe_dir / "dawai-core.exe"
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-bench-"))
    pipe = "dawai-bench-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    daemon = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                               "--allow-dir", str(root)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    results = {}
    try:
        for _ in range(200):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        c = SharedSessionClient(pipe_name=pipe, token_file=str(token_file),
                                session_token_file=str(root / "session.token"), label="bench")
        c.connect()
        c.create_session("Bench Stress", audio=True)
        print(f"[bench] sesion {c.session_id} creada", flush=True)

        # --- Stress: 50 pistas / 300 clips / 20.000 notas por lotes ---
        t0 = time.perf_counter()
        tracks_cmds = [{"command": "track.create", "params": {"kind": "midi", "name": f"T{i:02d}"}}
                       for i in range(50)]
        rb = c.call_batch(tracks_cmds)
        track_ids = [r["result"]["id"] for r in rb["results"]]
        assert len(track_ids) == 50
        t_tracks = time.perf_counter() - t0

        t0 = time.perf_counter()
        clip_ids = []
        clip_cmds = []
        for ti, tid in enumerate(track_ids):
            for k in range(6):
                clip_cmds.append({"command": "midi.create_clip",
                                  "params": {"trackId": tid, "name": f"C{ti:02d}-{k}",
                                             "startTick": k * 15360, "lengthTicks": 15360}})
        # 300 clips en lotes de 60
        for off in range(0, len(clip_cmds), 60):
            r = c.call_batch(clip_cmds[off:off + 60])
            clip_ids.extend(x["result"]["id"] for x in r["results"])
        assert len(clip_ids) == 300
        t_clips = time.perf_counter() - t0

        # 20.000 notas repartidas en los 300 clips
        note_cmds = []
        for n in range(20000):
            ci = n % 300
            tid = track_ids[ci // 6]
            cid = clip_ids[ci]
            local = (n // 300)
            note_cmds.append({"command": "midi.add_note",
                              "params": {"trackId": tid, "clipId": cid,
                                         "pitch": 36 + (n % 48),
                                         "startTick": (local * 120) % 15120,
                                         "lengthTicks": 110,
                                         "velocity": 40 + (n % 88)}})
        t0 = time.perf_counter()
        batch_latencies = []
        batch_sizes = []
        for off in range(0, len(note_cmds), 100):
            batch = note_cmds[off:off + 100]
            tb = time.perf_counter()
            r = c.call_batch(batch)
            batch_latencies.append((time.perf_counter() - tb) * 1000.0)
            ok = all(x.get("ok", True) for x in r["results"])
            if not ok or len(r["results"]) != len(batch):
                raise RuntimeError(f"batch de notas fallo en offset {off}")
        t_notes = time.perf_counter() - t0
        print(f"[bench] stress creado: 50 pistas ({t_tracks*1000:.1f} ms), 300 clips ({t_clips*1000:.1f} ms), "
              f"20000 notas en {len(batch_latencies)} lotes ({t_notes*1000:.1f} ms)", flush=True)

        # --- ChangeSet / latencia de edicion individual + push ---
        snap0 = c.snapshot()
        total_tracks = len(snap0["project"]["tracks"])
        total_clips = sum(len(t.get("midiClips", [])) for t in snap0["project"]["tracks"])
        total_notes = sum(len(cl.get("notes", [])) for t in snap0["project"]["tracks"]
                          for cl in t.get("midiClips", []))
        assert total_tracks == 50 and total_clips == 300 and total_notes == 20000, \
            (total_tracks, total_clips, total_notes)
        snap_time_ms = None
        t0 = time.perf_counter()
        snap = c.snapshot()
        snap_time_ms = (time.perf_counter() - t0) * 1000.0
        snap_bytes = len(json.dumps(snap, separators=(",", ":")))
        print(f"[bench] snapshot 50/300/20000: {snap_time_ms:.1f} ms, {snap_bytes} bytes, "
              f"revision={snap['revision']}", flush=True)

        first_track = snap["project"]["tracks"][0]
        tid = first_track["id"]
        cid = first_track["midiClips"][0]["id"]
        nid = first_track["midiClips"][0]["notes"][0]["id"]
        c.event_seq = max(c.event_seq, c.session_info().get("eventSeq", 0))
        stream = SessionEventStream(pipe, c.daemon_token, c.session_id, c.session_token,
                                    c.resume_token, since_seq=c.event_seq, label="bench-events")
        stream.start()
        latencies_ms = []
        push_ms = []
        cs_sizes = []
        cs_changes = []
        for i in range(50):
            rev = c.revision
            t_start = time.perf_counter()
            c.call("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": nid,
                                        "velocity": 40 + (i % 80)},
                   expected_revision=rev, op_id=f"bench-note-{i}")
            t_reply = time.perf_counter()
            latencies_ms.append((t_reply - t_start) * 1000.0)
            # esperar el changeset push correspondiente
            ev = None
            deadline = time.time() + 2.0
            while time.time() < deadline:
                e = stream.get_event(timeout=0.5)
                if e and e.get("type") == "changeset" and e.get("command") == "midi.update_note":
                    ev = e
                    break
            if ev is None:
                raise RuntimeError("no llego ChangeSet push")
            push_ms.append((time.perf_counter() - t_start) * 1000.0)
            raw = json.dumps(ev, separators=(",", ":")).encode("utf-8")
            cs_sizes.append(len(raw))
            cs_changes.append(len(ev.get("changeSet", {}).get("changes", [])))
        print(f"[bench] single-note update IPC: avg={statistics.mean(latencies_ms):.2f} ms "
              f"p50={pct(latencies_ms,50):.2f} p95={pct(latencies_ms,95):.2f} max={max(latencies_ms):.2f}", flush=True)
        print(f"[bench] push request->ChangeSet: avg={statistics.mean(push_ms):.2f} ms "
              f"p50={pct(push_ms,50):.2f} p95={pct(push_ms,95):.2f} max={max(push_ms):.2f}", flush=True)
        print(f"[bench] ChangeSet single-note bytes: min={min(cs_sizes)} avg={statistics.mean(cs_sizes):.1f} "
              f"max={max(cs_sizes)} changes_min={min(cs_changes)} max={max(cs_changes)}", flush=True)

        # --- Batch grande (200 updates de notas distintas) ---
        distinct_notes = []
        for tr in snap["project"]["tracks"]:
            for cl in tr.get("midiClips", []):
                for nt in cl.get("notes", []):
                    distinct_notes.append((tr["id"], cl["id"], nt["id"]))
                    if len(distinct_notes) >= 200:
                        break
                if len(distinct_notes) >= 200:
                    break
            if len(distinct_notes) >= 200:
                break
        big_batch = [{"command": "midi.update_note",
                      "params": {"trackId": t_, "clipId": c_, "noteId": n_, "velocity": 50 + (i % 70)}}
                     for i, (t_, c_, n_) in enumerate(distinct_notes)]
        rev_before = c.revision
        t0 = time.perf_counter()
        rb = c.call_batch(big_batch)
        big_batch_ms = (time.perf_counter() - t0) * 1000.0
        assert c.revision == rev_before + 1
        # consumir su changeset
        big_cs_bytes = 0
        deadline = time.time() + 2.0
        while time.time() < deadline:
            e = stream.get_event(timeout=0.5)
            if e and e.get("type") == "changeset" and e.get("command") == "system.batch":
                big_cs_bytes = len(json.dumps(e, separators=(",", ":")))
                break
        print(f"[bench] batch 200 updates: {big_batch_ms:.2f} ms, revision +1, ChangeSet={big_cs_bytes} bytes",
              flush=True)

        # --- Reproduccion real y latencia de edicion durante playback ---
        audio = {"audioReady": False}
        play_latencies = []
        peak_during = 0.0
        tel = c.telemetry()
        audio["audioReady"] = bool(tel.get("audioReady"))
        audio["deviceName"] = tel.get("deviceName", "")
        try:
            c.call("transport.play", {})
            time.sleep(0.2)
            for i in range(30):
                rev = c.revision
                t0 = time.perf_counter()
                c.call("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": nid,
                                            "velocity": 60 + (i % 40)},
                       expected_revision=rev, op_id=f"bench-play-{i}")
                play_latencies.append((time.perf_counter() - t0) * 1000.0)
                t = c.telemetry()
                peak_during = max(peak_during, float(t.get("outputPeak", 0.0)))
            t_after = c.telemetry()
            audio["playingDuring"] = bool(t_after.get("playing"))
            audio["peak"] = peak_during
            c.call("transport.stop", {})
            print(f"[bench] durante playback real: device='{audio.get('deviceName')}' "
                  f"peak={peak_during:.5f} playing={audio.get('playingDuring')} "
                  f"edit_avg={statistics.mean(play_latencies):.2f} ms "
                  f"p95={pct(play_latencies,95):.2f} ms", flush=True)
        except Exception as ex:
            audio["error"] = str(ex)
            print(f"[bench] playback no disponible: {ex}", flush=True)

        # --- Reconexion / resync ---
        stream.stop()
        t0 = time.perf_counter()
        c.reconnect()
        reconnect_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        resync_snap = c.snapshot()
        resync_ms = (time.perf_counter() - t0) * 1000.0
        print(f"[bench] reconnect={reconnect_ms:.2f} ms (mismo clientId, resumed), "
              f"resync snapshot={resync_ms:.2f} ms ({len(json.dumps(resync_snap))} bytes)", flush=True)

        # --- Reposo: CPU/memoria del daemon y del cliente Python durante 2 s ---
        ws1, cpu1 = proc_metrics(daemon.pid)
        time.sleep(2.0)
        ws2, cpu2 = proc_metrics(daemon.pid)
        idle_cpu_pct = ((cpu2 - cpu1) / 2.0 * 100.0) if cpu1 is not None else None
        print(f"[bench] daemon idle: working_set={ws2} bytes ({ws2/1024/1024:.2f} MiB), "
              f"cpu={idle_cpu_pct:.3f}%", flush=True)

        results = {
            "sessionId": c.session_id,
            "stress": {
                "tracks": 50, "clips": 300, "notes": 20000,
                "createTracksMs": round(t_tracks * 1000.0, 2),
                "createClipsMs": round(t_clips * 1000.0, 2),
                "createNotesMs": round(t_notes * 1000.0, 2),
                "noteBatchCount": len(batch_latencies),
                "noteBatchAvgMs": round(statistics.mean(batch_latencies), 3),
                "noteBatchP95Ms": round(pct(batch_latencies, 95), 3),
            },
            "snapshot": {"ms": round(snap_time_ms, 2), "bytes": snap_bytes, "revision": snap["revision"]},
            "singleNoteEdit": {
                "ipcAvgMs": round(statistics.mean(latencies_ms), 3),
                "ipcP50Ms": round(pct(latencies_ms, 50), 3),
                "ipcP95Ms": round(pct(latencies_ms, 95), 3),
                "pushAvgMs": round(statistics.mean(push_ms), 3),
                "pushP50Ms": round(pct(push_ms, 50), 3),
                "pushP95Ms": round(pct(push_ms, 95), 3),
                "changeSetBytesMin": min(cs_sizes), "changeSetBytesAvg": round(statistics.mean(cs_sizes), 1),
                "changeSetBytesMax": max(cs_sizes),
                "changesPerEvent": max(cs_changes),
            },
            "bigBatch": {"commands": 200, "ms": round(big_batch_ms, 2), "changeSetBytes": big_cs_bytes,
                         "revisionDelta": 1},
            "playback": {
                "audioReady": audio.get("audioReady"), "device": audio.get("deviceName"),
                "peak": peak_during, "playingDuring": audio.get("playingDuring"),
                "editAvgMs": round(statistics.mean(play_latencies), 3) if play_latencies else None,
                "editP95Ms": round(pct(play_latencies, 95), 3) if play_latencies else None,
                "error": audio.get("error"),
            },
            "reconnectMs": round(reconnect_ms, 2),
            "resyncSnapshotMs": round(resync_ms, 2),
            "daemonIdle": {"workingSetBytes": ws2, "cpuPercentOver2s": round(idle_cpu_pct, 4)
                           if idle_cpu_pct is not None else None},
        }
        if args.out:
            out = pathlib.Path(args.out)
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_text(json.dumps(results, indent=2), encoding="utf-8")
            print(f"[bench] resultados escritos en {out}", flush=True)
        print(f"[bench] RESULT JSON: {json.dumps(results)}", flush=True)

        c.close_session()
        c.disconnect()
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        daemon.wait(timeout=10)
        return 0
    finally:
        if daemon.poll() is None:
            daemon.kill()


if __name__ == "__main__":
    raise SystemExit(main())
