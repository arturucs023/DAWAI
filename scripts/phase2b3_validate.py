#!/usr/bin/env python3
"""Valida y captura evidencia de Fase 2B.3 (Release y Debug).

Uso: python scripts/phase2b3_validate.py --stage release|debug|all
Escribe logs en docs/qt6-migration/phase2b3/logs/ y resultados en
docs/qt6-migration/phase2b3/.
"""
import argparse
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "qt6-migration" / "phase2b3"
LOGS = OUT / "logs"
LOGS.mkdir(parents=True, exist_ok=True)


def run(cmd, log_path, cwd=None, env=None, timeout=1800, append=False, label=None):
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
    print(f"[validate-2b3] {label or ' '.join(str(c) for c in cmd[:3])} -> exit={code} ({dur:.1f}s) log={log_path.name}", flush=True)
    return code


def qt_env(exe_dir=None, debug=False):
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    qt_bin = r"C:\Qt\6.12.1\msvc2022_64\bin"
    qt_plugins = r"C:\Qt\6.12.1\msvc2022_64\plugins"
    if os.path.isdir(qt_plugins):
        env["QT_PLUGIN_PATH"] = qt_plugins
    parts = []
    if exe_dir:
        parts.append(str(exe_dir))
    if os.path.isdir(qt_bin):
        parts.append(qt_bin)
    if env.get("PATH"):
        parts.append(env["PATH"])
    env["PATH"] = ";".join(parts)
    return env


def stage_release():
    failures = []
    core_dir = ROOT / "build" / "core-release" / "Release"
    qt_dir = ROOT / "build" / "qt-release" / "Release"

    run(["cmake", "--preset", "windows-core-release"], LOGS / "configure-core-release.txt")
    if run(["cmake", "--build", "--preset", "core-release", "--parallel", "8"],
           LOGS / "build-core-release.txt", timeout=1800) != 0:
        failures.append("build-core-release")
    run(["cmake", "--preset", "windows-qt-release"], LOGS / "configure-qt-release.txt")
    if run(["cmake", "--build", "--preset", "qt-release", "--parallel", "8"],
           LOGS / "build-qt-release.txt", timeout=1800) != 0:
        failures.append("build-qt-release")

    # Núcleo preservado (516/37) en ambas configuraciones.
    for label, exe_dir in (("core-release", core_dir), ("qt-release", qt_dir)):
        exe = exe_dir / "daw_tests.exe"
        report = OUT / f"core-tests-{label}.json"
        rc = run([sys.executable, "scripts/run_tests.py", "--exe", str(exe),
                  "--level", "full", "--jobs", "4", "--report", str(report)],
                 LOGS / f"core-tests-{label}.txt", timeout=1200)
        if rc != 0:
            failures.append(f"core-tests-{label}")

    # tst_daemon (251), tst_sync (145), Python SDK (34) y nuevos tests 2B.3.
    for label, exe_dir in (("core-release", core_dir), ("qt-release", qt_dir)):
        env = qt_env(exe_dir) if label == "qt-release" else dict(os.environ)
        env["PATH"] = str(exe_dir) + ";" + env.get("PATH", "")
        for t in ("tst_daemon", "tst_sync"):
            rc = run([exe_dir / f"{t}.exe"], LOGS / f"{t}-{label}.txt", env=env, timeout=900)
            if rc != 0:
                failures.append(f"{t}-{label}")
        for script, tag in (("tests/python/test_shared_session.py", "tst-python-sdk"),
                            ("tests/python/test_live_follow_core.py", "tst-python-live-follow-core")):
            rc = run([sys.executable, script, "--exe-dir", str(exe_dir)],
                     LOGS / f"{tag}-{label}.txt", env=env, timeout=600)
            if rc != 0:
                failures.append(f"{tag}-{label}")
        if label == "qt-release":
            rc = run([sys.executable, "tests/python/test_live_follow_studio.py", "--exe-dir", str(exe_dir)],
                     LOGS / "tst-python-live-follow-studio.txt", env=env, timeout=300)
            if rc != 0:
                failures.append("tst-python-live-follow-studio")

    # Tests Qt nuevos detallados (además de CTest).
    qenv = qt_env(qt_dir)
    for t in ("tst_live_follow", "tst_live_follow_ui"):
        exe = qt_dir / f"{t}.exe"
        if exe.exists():
            rc = run([exe, "-o", str(LOGS / f"{t}.txt") + ",txt"], LOGS / f"{t}-console.txt",
                     env=qenv, timeout=300)
            if rc != 0:
                failures.append(t)

    # CTest Release core y Qt.
    rc = run(["ctest", "--test-dir", "build/core-release", "-C", "Release", "--output-on-failure"],
             LOGS / "ctest-core-release.txt", timeout=1800)
    if rc != 0:
        failures.append("ctest-core-release")
    rc = run(["ctest", "--test-dir", "build/qt-release", "-C", "Release", "--output-on-failure"],
             LOGS / "ctest-release.txt", timeout=2700)
    if rc != 0:
        failures.append("ctest-release")

    # Smoke standalone/headless y versión.
    rc = run([qt_dir / "dawai-studio.exe", "--smoke-test"], LOGS / "dawai-studio-smoke.txt",
             env=qenv, timeout=60)
    if rc != 0:
        failures.append("dawai-studio-smoke")
    run([core_dir / "dawai-core.exe", "--version"], LOGS / "dawai-core-version.txt", timeout=30)
    run([core_dir / "dawai-client.exe", "--help"], LOGS / "dawai-client-help.txt", timeout=30)
    run([core_dir / "daw.exe", "info"], LOGS / "daw-info.json", timeout=60)
    tmp_wav = pathlib.Path(os.environ.get("TEMP", ".")) / "dawai_2b3_standalone_render.wav"
    rc = run([core_dir / "daw.exe", "render", "tests/fixtures/phase2_demo.daw.json", str(tmp_wav)],
             LOGS / "daw-render-standalone.txt", timeout=120)
    if rc != 0:
        failures.append("daw-render-standalone")

    # Demos reales: 30 pasos Live Follow + regresión capturas 2B.2 + musical.
    rc = run([sys.executable, "scripts/phase2b3_live_follow_demo.py", "--exe-dir", str(qt_dir),
              "--out-dir", str(OUT)], LOGS / "live-follow-demo-console.txt", env=qenv, timeout=360)
    if rc != 0:
        failures.append("live-follow-demo")
    rc = run([sys.executable, "scripts/phase2b2_studio_process_demo.py", "--exe-dir", str(qt_dir)],
             LOGS / "phase2b2-studio-demo-rerun.txt", env=qenv, timeout=240)
    if rc != 0:
        failures.append("phase2b2-studio-demo-rerun")
    rc = run([sys.executable, "scripts/phase2b2_musical_test.py", "--exe-dir", str(core_dir)],
             LOGS / "musical-piano-test-rerun.txt", timeout=240)
    if rc != 0:
        failures.append("musical-piano-test-rerun")

    # Benchmarks: repetir 2B.2 (50/300/20k) + nuevos benchmarks 2B.3.
    run([core_dir / "bench_2b2.exe", "tests/fixtures/phase2_demo.daw.json"],
        OUT / "perf_render_block_repeat.json", timeout=120)
    rc = run([sys.executable, "scripts/phase2b2_bench.py", "--exe-dir", str(core_dir),
              "--out", str(OUT / "perf_2b2_repeat.json")], LOGS / "phase2b2-bench-repeat.txt", timeout=360)
    if rc != 0:
        failures.append("phase2b2-bench-repeat")
    def run_json_output(cmd, out_file, label, from_stderr=False):
        t0 = time.time()
        try:
            p = subprocess.run([str(c) for c in cmd], cwd=str(ROOT), env=qenv,
                               capture_output=True, timeout=240)
            code = p.returncode
            raw = p.stderr if from_stderr else p.stdout
            text = raw.decode("utf-8", errors="replace")
            start = text.find("{")
            if start >= 0:
                out_file.write_text(text[start:].strip(), encoding="utf-8")
            else:
                out_file.write_text(text, encoding="utf-8")
        except subprocess.TimeoutExpired:
            code = 124
        print(f"[validate-2b3] {label} -> exit={code} ({time.time()-t0:.1f}s) out={out_file.name}", flush=True)
        return code

    # bench_studio_shared escribe su JSON por stderr (con cabecera); bench_live_follow por stdout.
    rc = run_json_output([qt_dir / "bench_studio_shared.exe"], OUT / "perf_studio_2b2_repeat.json",
                         "bench-studio-2b2-repeat", from_stderr=True)
    if rc != 0:
        failures.append("bench-studio-2b2-repeat")
    rc = run_json_output([qt_dir / "bench_live_follow.exe"], OUT / "perf_live_follow.json",
                         "bench-live-follow")
    if rc != 0:
        failures.append("bench-live-follow")
    rc = run([sys.executable, "scripts/phase2b3_bench.py", "--exe-dir", str(qt_dir),
              "--out", str(OUT / "perf_live_follow_process.json")],
             LOGS / "phase2b3-bench.txt", env=qenv, timeout=240)
    if rc != 0:
        failures.append("phase2b3-bench")

    # OpenCode real si está instalado (se documenta honestamente; no falla si no hay proveedor).
    run([sys.executable, "scripts/phase2b3_opencode_check.py", "--exe-dir", str(qt_dir),
         "--out-dir", str(OUT), "--timeout", "105"],
        LOGS / "opencode-e2e-console.txt", env=qenv, timeout=150)

    print(f"[validate-2b3] RELEASE FAILURES: {failures}", flush=True)
    return 0 if not failures else 1


def stage_debug():
    failures = []
    run(["cmake", "--preset", "windows-core-debug"], LOGS / "configure-core-debug.txt")
    if run(["cmake", "--build", "--preset", "core-debug", "--parallel", "8"],
           LOGS / "build-core-debug.txt", timeout=1800) != 0:
        failures.append("build-core-debug")
    run(["cmake", "--preset", "windows-qt-debug"], LOGS / "configure-qt-debug.txt")
    if run(["cmake", "--build", "--preset", "qt-debug", "--parallel", "8"],
           LOGS / "build-qt-debug.txt", timeout=2700) != 0:
        failures.append("build-qt-debug")
    rc = run(["ctest", "--test-dir", "build/core-debug", "-C", "Debug", "--output-on-failure"],
             LOGS / "ctest-core-debug.txt", timeout=1800)
    if rc != 0:
        failures.append("ctest-core-debug")
    rc = run(["ctest", "--test-dir", "build/qt-debug", "-C", "Debug", "--output-on-failure"],
             LOGS / "ctest-debug.txt", timeout=2700)
    if rc != 0:
        failures.append("ctest-debug")
    print(f"[validate-2b3] DEBUG FAILURES: {failures}", flush=True)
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
