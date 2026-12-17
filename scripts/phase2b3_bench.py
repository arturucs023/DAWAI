#!/usr/bin/env python3
"""Fase 2B.3: benchmark de proceso Studio real con Live Follow.

Mide CPU/memoria en reposo e intenso del proceso dawai-studio.exe, latencia de
poll de estado/UI durante una rafaga de 400 ediciones externas, agrupacion,
colas pendientes, resync y reconexion reales. Salida JSON (--out).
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

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
sys.path.insert(0, str(HERE))
from dawai import SharedSessionClient  # noqa: E402
from phase2b3_live_follow_demo import StudioHarness, find_exe_dir, qt_env  # noqa: E402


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


def pct(vals, p):
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = min(len(s) - 1, max(0, int(round(p / 100.0 * (len(s) - 1)))))
    return s[idx]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out", default=str(ROOT / "docs" / "qt6-migration" / "phase2b3" / "perf_live_follow_process.json"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    env = qt_env(exe_dir)
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b3-bench-"))
    pipe = "dawai-2b3-bench-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    session_token = root / "session.token"
    resume = root / "studio.resume"
    daemon = None
    studio = None
    sdk = None
    results = {}
    try:
        daemon = subprocess.Popen([str(exe_dir / "dawai-core.exe"), "--pipe", pipe,
                                   "--token-file", str(token_file), "--allow-dir", str(root)],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(250):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        studio = StudioHarness(exe_dir, root, pipe, token_file, [
            "--connect", "--create-session", "--session-name", "Bench Live Follow",
            "--daemon-pipe", pipe, "--daemon-token-file", str(token_file),
            "--session-token-file", str(session_token), "--resume-token-file", str(resume),
            "--label", "bench-studio", "--no-audio"], env)
        deadline = time.time() + 15
        st = None
        while time.time() < deadline:
            st = studio.state()
            if st.get("connectedMode") and st.get("connectionState") == "connected" and st.get("sessionId"):
                break
            time.sleep(0.08)
        sid = st["sessionId"]
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token_file=str(session_token), label="Bench Agent")
        sdk.connect_and_attach()
        studio.command({"action": "follow_client", "actor": sdk.actor})
        tid = sdk.call("track.create", {"kind": "midi", "name": "Bench Track"})["id"]
        cid = sdk.call("midi.create_clip", {"trackId": tid, "name": "Bench Clip", "startTick": 0,
                                            "lengthTicks": 15360})["id"]
        cmds = [{"command": "midi.add_note",
                 "params": {"trackId": tid, "clipId": cid, "pitch": 48 + (i % 24),
                            "startTick": i * 30, "lengthTicks": 25, "velocity": 90}} for i in range(400)]
        sdk.call_batch(cmds)
        deadline = time.time() + 10
        while time.time() < deadline:
            st = studio.state()
            if st.get("noteCount") == 400 and st.get("selectedClipId") == cid and st.get("activeEditor") == "piano_roll":
                break
            time.sleep(0.05)
        if st.get("noteCount") != 400:
            raise RuntimeError(f"setup incompleto: {json.dumps(st)[:800]}")
        snap = sdk.snapshot()
        note_ids = [n["id"] for n in snap["project"]["tracks"][0]["midiClips"][0]["notes"][:400]]
        results["setup"] = {"sessionId": sid, "revision": sdk.revision, "notes": 400}

        # 1) Reposo: 2 s sin actividad externa.
        mem0, cpu0 = proc_metrics(studio.proc.pid)
        idle_polls = []
        deadline = time.time() + 2.0
        while time.time() < deadline:
            t0 = time.perf_counter()
            studio.state()
            idle_polls.append((time.perf_counter() - t0) * 1000.0)
            time.sleep(0.1)
        mem1, cpu1 = proc_metrics(studio.proc.pid)
        results["idle"] = {
            "durationS": 2.0,
            "studioCpuPercent": ((cpu1 - cpu0) / 2.0 * 100.0) if cpu0 is not None else None,
            "workingSetMb": (mem1 / (1024 * 1024)) if mem1 else None,
            "statePollMsAvg": statistics.mean(idle_polls),
            "statePollMsP95": pct(idle_polls, 95),
            "statePollSamples": len(idle_polls),
        }
        print(f"[2b3-bench] idle cpu={results['idle']['studioCpuPercent']:.2f}% "
              f"mem={results['idle']['workingSetMb']:.1f} MB "
              f"poll={results['idle']['statePollMsAvg']:.2f} ms", flush=True)

        # 2) Rafaga intensa: 400 updates de nota por SDK con polls de estado/UI.
        st0 = studio.state()
        groups0 = st0.get("activityCount", 0)
        coalesced0 = st0.get("coalescedEvents", 0)
        burst_polls = []
        pending_max = 0
        mem_b0, cpu_b0 = proc_metrics(studio.proc.pid)
        t0 = time.perf_counter()
        for i, nid in enumerate(note_ids[:400]):
            vel = 40 + (i % 80)
            if vel == 90:
                vel = 91  # la velocidad inicial del setup es 90: evitar no-ops reales
            sdk.call("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": nid,
                                          "velocity": vel})
            if i % 10 == 0:
                tp = time.perf_counter()
                s = studio.state()
                burst_polls.append((time.perf_counter() - tp) * 1000.0)
                pending_max = max(pending_max, int(s.get("pendingCount", 0)))
        burst_wall = time.perf_counter() - t0
        # Esperar convergencia del estado de presentacion al ultimo revision.
        deadline = time.time() + 8
        st1 = st0
        while time.time() < deadline:
            st1 = studio.state()
            if st1.get("revision") == sdk.revision and st1.get("activityCount", 0) > groups0:
                la = (st1.get("activity") or [{}])[-1]
                if la.get("description") and ("modificada" in la.get("description", "")):
                    break
            time.sleep(0.05)
        mem_b1, cpu_b1 = proc_metrics(studio.proc.pid)
        la = (st1.get("activity") or [{}])[-1]
        results["burst400"] = {
            "operations": 400,
            "wallMs": burst_wall * 1000.0,
            "serverOpsPerSecond": 400.0 / max(0.001, burst_wall),
            "studioCpuPercentDuringBurst": ((cpu_b1 - cpu_b0) / max(0.001, burst_wall) * 100.0) if cpu_b0 is not None else None,
            "workingSetMbAfter": (mem_b1 / (1024 * 1024)) if mem_b1 else None,
            "workingSetDeltaMb": ((mem_b1 - mem_b0) / (1024 * 1024)) if mem_b0 and mem_b1 else None,
            "activityGroupsAdded": st1.get("activityCount", 0) - groups0,
            "coalescedDelta": st1.get("coalescedEvents", 0) - coalesced0,
            "lastActivityDescription": la.get("description"),
            "lastActivityMergedEvents": la.get("mergedEvents"),
            "highlightCount": st1.get("highlightCount"),
            "recentGroups": [(g.get("description"), g.get("mergedEvents"), g.get("operation"), g.get("result"))
                             for g in (st1.get("activity") or [])[-14:]],
            "pendingCountMax": pending_max,
            "statePollMsAvg": statistics.mean(burst_polls) if burst_polls else None,
            "statePollMsP95": pct(burst_polls, 95),
            "statePollMsMax": max(burst_polls) if burst_polls else None,
            "finalRevision": st1.get("revision"),
        }
        print(f"[2b3-bench] burst400 wall={burst_wall*1000:.1f} ms "
              f"groupsAdded={results['burst400']['activityGroupsAdded']} "
              f"coalescedDelta={results['burst400']['coalescedDelta']} "
              f"pollP95={results['burst400']['statePollMsP95']:.2f} ms "
              f"cpu={results['burst400']['studioCpuPercentDuringBurst']:.1f}%", flush=True)

        # 3) Resync real.
        before = studio.state()
        resync_before = before.get("resyncCount", 0)
        t0 = time.perf_counter()
        studio.command({"action": "resync"})
        deadline = time.time() + 8
        after = before
        while time.time() < deadline:
            after = studio.state()
            if after.get("resyncCount", 0) > resync_before and after.get("noteCount") == 400 and \
                    after.get("connectionState") == "connected":
                break
            time.sleep(0.03)
        results["resync"] = {
            "ms": (time.perf_counter() - t0) * 1000.0,
            "resyncCountBefore": resync_before,
            "resyncCountAfter": after.get("resyncCount"),
            "noteCountAfter": after.get("noteCount"),
            "highlightCountAfter": after.get("highlightCount"),
            "lastResyncReason": after.get("lastResyncReason"),
            "converged": after.get("noteCount") == 400 and after.get("resyncCount", 0) > resync_before,
        }
        print(f"[2b3-bench] resync {results['resync']['ms']:.1f} ms "
              f"converged={results['resync']['converged']}", flush=True)

        # 4) Reconexion real (fetch snapshot + stream).
        before = studio.state()
        resync_before = before.get("resyncCount", 0)
        t0 = time.perf_counter()
        studio.command({"action": "reconnect"})
        deadline = time.time() + 10
        after = before
        while time.time() < deadline:
            after = studio.state()
            if after.get("connectionState") == "connected" and after.get("trackCount") == 1 and \
                    after.get("resyncCount", 0) > resync_before and after.get("noteCount") == 400:
                break
            time.sleep(0.03)
        results["reconnect"] = {
            "ms": (time.perf_counter() - t0) * 1000.0,
            "connectionState": after.get("connectionState"),
            "resyncCountAfter": after.get("resyncCount"),
            "trackCountAfter": after.get("trackCount"),
            "noteCountAfter": after.get("noteCount"),
            "converged": after.get("connectionState") == "connected" and after.get("resyncCount", 0) > resync_before,
        }
        print(f"[2b3-bench] reconnect {results['reconnect']['ms']:.1f} ms "
              f"converged={results['reconnect']['converged']}", flush=True)

        results["models"] = {
            "activityCount": after.get("activityCount"),
            "highlightCount": after.get("highlightCount"),
            "activityMaxEntries": 200,
            "highlightMaxEntries": 256,
        }
        results["ok"] = all([
            results["burst400"]["activityGroupsAdded"] <= 2,
            results["burst400"]["coalescedDelta"] >= 350,
            results["resync"]["converged"],
            results["reconnect"]["converged"],
        ])
        results["daemon"] = {"sessionId": sid}
        out_path.write_text(json.dumps(results, indent=2), encoding="utf-8")
        print(f"[2b3-bench] RESULTADO: {'OK' if results['ok'] else 'FAIL'} -> {out_path}", flush=True)

        studio_rc = studio.quit()
        studio = None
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
        return 0 if results["ok"] and studio_rc == 0 else 1
    finally:
        try:
            if sdk is not None:
                sdk.disconnect()
        except Exception:
            pass
        try:
            if studio is not None:
                studio.kill()
        except Exception:
            pass
        try:
            if daemon is not None and daemon.poll() is None:
                daemon.kill()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
