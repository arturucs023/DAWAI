#!/usr/bin/env python3
"""Valida y captura evidencia de Fase 2B.2 (Release y opcionalmente Debug).

Uso: python scripts/phase2b2_validate.py --stage release|debug|all
Escribe logs en docs/qt6-migration/phase2b2/logs/.
"""
import argparse
import ctypes
import os
import pathlib
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "qt6-migration" / "phase2b2" / "logs"
OUT.mkdir(parents=True, exist_ok=True)


def run(cmd, log_path, cwd=None, env=None, timeout=1800, append=False):
    t0 = time.time()
    mode = "ab" if append else "wb"
    with open(log_path, mode) as f:
        f.write((f"$ {' '.join(str(c) for c in cmd)}\n").encode("utf-8"))
        f.flush()
        try:
            p = subprocess.run([str(c) for c in cmd], cwd=str(cwd or ROOT), env=env,
                               stdout=f, stderr=subprocess.STDOUT, timeout=timeout)
            code = p.returncode
        except subprocess.TimeoutExpired:
            f.write(b"\nTIMEOUT\n")
            code = 124
    dur = time.time() - t0
    with open(log_path, "ab") as f:
        f.write(f"\n[exit={code} wall={dur:.2f}s]\n".encode("utf-8"))
    print(f"[validate] {' '.join(str(c) for c in cmd[:4])}... -> exit={code} ({dur:.1f}s) log={log_path.name}", flush=True)
    return code


def cmd_redirect(cmd, log_path, timeout=1200):
    # Evita pipes de PowerShell/MSBuild que heredan handles; aqui usamos subprocess directo.
    return run(["cmd", "/c", cmd], log_path, timeout=timeout)


def qt_env():
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    env["PATH"] = str(ROOT / "build" / "qt-release" / "Release") + r";C:\Qt\6.12.1\msvc2022_64\bin;" + env.get("PATH", "")
    return env


def gui_win32_smoke(exe):
    out = OUT / "gui-win32-smoke.txt"
    lines = [f"exe={exe}"]
    proc = subprocess.Popen([str(exe)])
    user32 = ctypes.windll.user32
    hwnd = 0
    for _ in range(200):
        hwnd = user32.FindWindowW("DawaiStudioWindow", None)
        if hwnd:
            break
        if proc.poll() is not None:
            break
        time.sleep(0.05)
    lines.append(f"started_alive={proc.poll() is None}")
    lines.append(f"hwnd={hwnd} visible={bool(user32.IsWindowVisible(hwnd)) if hwnd else False}")
    ok = bool(hwnd) and bool(user32.IsWindowVisible(hwnd))
    if hwnd:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE
        try:
            proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            proc.kill()
            ok = False
    lines.append(f"exit_code={proc.returncode}")
    lines.append(f"RESULTADO: {'OK' if ok and proc.returncode == 0 else 'FAIL'}")
    out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"[validate] Win32 GUI smoke -> {'OK' if ok and proc.returncode == 0 else 'FAIL'}", flush=True)
    return 0 if ok and proc.returncode == 0 else 1


def stage_release():
    failures = []
    run(["cmake", "--preset", "windows-core-release"], OUT / "configure-core-release.txt")
    if run(["cmake", "--build", "--preset", "core-release", "--parallel", "8"], OUT / "build-core-release.txt") != 0:
        failures.append("build-core-release")
    run(["cmake", "--preset", "windows-qt-release"], OUT / "configure-qt-release.txt")
    if run(["cmake", "--build", "--preset", "qt-release", "--parallel", "8"], OUT / "build-qt-release.txt") != 0:
        failures.append("build-qt-release")

    # Core tests Release (516/37) en core-release y qt-release.
    for label, exe_dir in (("core-release", ROOT / "build" / "core-release" / "Release"),
                           ("qt-release", ROOT / "build" / "qt-release" / "Release")):
        exe = exe_dir / "daw_tests.exe"
        report = ROOT / "docs" / "qt6-migration" / "phase2b2" / f"core-tests-{label}.json"
        txt = OUT / f"core-tests-{label}.txt"
        with open(txt, "wb") as f:
            p = subprocess.run([sys.executable, "scripts/run_tests.py", "--exe", str(exe),
                                "--level", "full", "--jobs", "4", "--report", str(report)],
                               cwd=str(ROOT), stdout=f, stderr=subprocess.STDOUT)
        if p.returncode != 0:
            failures.append(f"core-tests-{label}")
        print(f"[validate] core-tests-{label} -> exit={p.returncode}", flush=True)

    # tst_daemon (251), tst_sync (145) y SDK Python (34).
    for label, exe_dir in (("core-release", ROOT / "build" / "core-release" / "Release"),
                           ("qt-release", ROOT / "build" / "qt-release" / "Release")):
        env = qt_env() if label == "qt-release" else dict(os.environ)
        env["PATH"] = str(exe_dir) + ";" + env.get("PATH", "")
        for t in ("tst_daemon", "tst_sync"):
            rc = run([exe_dir / f"{t}.exe"], OUT / f"{t}-{label}.txt", env=env, timeout=600)
            if rc != 0:
                failures.append(f"{t}-{label}")
        rc = run([sys.executable, "tests/python/test_shared_session.py", "--exe-dir", str(exe_dir)],
                 OUT / f"tst-python-sdk-{label}.txt", env=env, timeout=300)
        if rc != 0:
            failures.append(f"python-sdk-{label}")

    # CTest Release core y Qt.
    rc = run(["ctest", "--test-dir", "build/core-release", "-C", "Release", "--output-on-failure"],
             OUT / "ctest-core-release.txt", timeout=1200)
    if rc != 0:
        failures.append("ctest-core-release")
    rc = run(["ctest", "--test-dir", "build/qt-release", "-C", "Release", "--output-on-failure"],
             OUT / "ctest-release.txt", timeout=1800)
    if rc != 0:
        failures.append("ctest-release")

    # Smoke ejecutable Qt y render standalone.
    env = qt_env()
    rc = run([ROOT / "build" / "qt-release" / "Release" / "dawai-studio.exe", "--smoke-test"],
             OUT / "dawai-studio-smoke.txt", env=env, timeout=60)
    if rc != 0:
        failures.append("dawai-studio-smoke")
    rc = run([ROOT / "build" / "core-release" / "Release" / "daw.exe", "render",
              "tests/fixtures/phase2_demo.daw.json",
              str(pathlib.Path(os.environ.get("TEMP", ".")) / "dawai_standalone_render.wav")],
             OUT / "daw-render-standalone.txt", timeout=120)
    if rc != 0:
        failures.append("daw-render-standalone")
    run([ROOT / "build" / "core-release" / "Release" / "daw.exe", "info"],
        OUT / "daw-info.json", timeout=60)
    run([ROOT / "build" / "core-release" / "Release" / "dawai-core.exe", "--version"],
        OUT / "dawai-core-version.txt", timeout=30)
    run([ROOT / "build" / "core-release" / "Release" / "dawai-client.exe", "--help"],
        OUT / "dawai-client-help.txt", timeout=30)

    # Win32 GUI smoke.
    rc = gui_win32_smoke(ROOT / "build" / "core-release" / "Release" / "daw-gui.exe")
    if rc != 0:
        failures.append("gui-win32-smoke")

    # Evidencia de demo real y benchmark.
    run([sys.executable, "scripts/phase2b2_musical_test.py", "--exe-dir",
         str(ROOT / "build" / "core-release" / "Release")],
        ROOT / "docs" / "qt6-migration" / "phase2b2" / "musical_piano_test.log", timeout=180)
    run([sys.executable, "scripts/phase2b2_bench.py", "--exe-dir",
         str(ROOT / "build" / "core-release" / "Release"), "--out",
         str(ROOT / "docs" / "qt6-migration" / "phase2b2" / "perf_results.json")],
        OUT / "perf-session.log", timeout=240)
    run([ROOT / "build" / "core-release" / "Release" / "bench_2b2.exe",
         "tests/fixtures/phase2_demo.daw.json"],
        ROOT / "docs" / "qt6-migration" / "phase2b2" / "perf_render_block.json", timeout=120)
    run([sys.executable, "scripts/phase2b2_studio_process_demo.py", "--exe-dir",
         str(ROOT / "build" / "qt-release" / "Release"), "--out-dir",
         str(ROOT / "docs" / "qt6-migration" / "phase2b2")],
        OUT / "studio-live-demo.log", timeout=180)

    print(f"[validate] RELEASE FAILURES: {failures}", flush=True)
    return 0 if not failures else 1


def stage_debug():
    failures = []
    run(["cmake", "--preset", "windows-core-debug"], OUT / "configure-core-debug.txt")
    if run(["cmake", "--build", "--preset", "core-debug", "--parallel", "8"], OUT / "build-core-debug.txt") != 0:
        failures.append("build-core-debug")
    run(["cmake", "--preset", "windows-qt-debug"], OUT / "configure-qt-debug.txt")
    if run(["cmake", "--build", "--preset", "qt-debug", "--parallel", "8"], OUT / "build-qt-debug.txt") != 0:
        failures.append("build-qt-debug")
    rc = run(["ctest", "--test-dir", "build/core-debug", "-C", "Debug", "--output-on-failure"],
             OUT / "ctest-core-debug.txt", timeout=1800)
    if rc != 0:
        failures.append("ctest-core-debug")
    rc = run(["ctest", "--test-dir", "build/qt-debug", "-C", "Debug", "--output-on-failure"],
             OUT / "ctest-debug.txt", timeout=2700)
    if rc != 0:
        failures.append("ctest-debug")
    print(f"[validate] DEBUG FAILURES: {failures}", flush=True)
    return 0 if not failures else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", choices=["release", "debug", "all"], default="release")
    args = ap.parse_args()
    if args.stage == "release":
        return stage_release()
    if args.stage == "debug":
        return stage_debug()
    return stage_release() or stage_debug()


if __name__ == "__main__":
    raise SystemExit(main())
