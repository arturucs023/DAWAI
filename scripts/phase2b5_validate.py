#!/usr/bin/env python3
"""Validacion reproducible Release/Debug de la Fase 2B.5 (Routing Grid).

Compila core-only y Qt en Release y Debug, ejecuta suites C++/Qt/Python/CTest
completas, comprueba catalogo de comandos/v8, y opcionalmente demo y benchmark.
Guarda logs en docs/qt6-migration/phase2b5/logs/.
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "qt6-migration" / "phase2b5"
LOGS = OUT / "logs"


def run(name, cmd, cwd=ROOT, env=None, timeout=1500):
    LOGS.mkdir(parents=True, exist_ok=True)
    log_path = LOGS / f"{name}.txt"
    t0 = time.time()
    print(f">>> {name}: {' '.join(str(c) for c in cmd)}", flush=True)
    p = subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=env,
                       capture_output=True, text=True, timeout=timeout)
    out = (p.stdout or "") + (p.stderr or "")
    log_path.write_text(f"$ {' '.join(str(c) for c in cmd)}\n{out}\n[exit={p.returncode} wall={time.time()-t0:.1f}s]\n",
                        encoding="utf-8")
    tail = out[-600:].strip()
    if tail:
        print(tail, flush=True)
    print(f"[2b5-validate] {name} exit={p.returncode} ({time.time()-t0:.1f}s)", flush=True)
    return p.returncode == 0, out


def qt_env(exe_dir):
    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"
    qt_root = pathlib.Path(os.environ.get("QT_ROOT", r"C:\Qt\6.12.1\msvc2022_64"))
    if (qt_root / "plugins").exists():
        env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
    parts = [str(exe_dir)]
    if (qt_root / "bin").exists():
        parts.append(str(qt_root / "bin"))
    if env.get("PATH"):
        parts.append(env["PATH"])
    env["PATH"] = ";".join(parts)
    return env


def core_env(exe_dir):
    env = dict(os.environ)
    env["PATH"] = str(exe_dir) + ";" + env.get("PATH", "")
    return env


def stage_release(args):
    failures = []
    core_dir = ROOT / "build" / "core-release" / "Release"
    qt_dir = ROOT / "build" / "qt-release" / "Release"

    if not args.no_build:
        ok, _ = run("build-core-release", ["cmake", "--build", "--preset", "core-release", "--parallel", "8"],
                    timeout=1800)
        if not ok:
            failures.append("build-core-release")
        ok, _ = run("build-qt-release", ["cmake", "--build", "--preset", "qt-release", "--parallel", "8"],
                    timeout=1800)
        if not ok:
            failures.append("build-qt-release")

    # Nucleo historico: 516 checks / 37 suites en core-release y qt-release.
    for label, exe_dir in (("core-release", core_dir), ("qt-release", qt_dir)):
        exe = exe_dir / "daw_tests.exe"
        report = LOGS / f"core-tests-{label}.json"
        ok, _ = run(f"core-tests-{label}",
                    [sys.executable, "scripts/run_tests.py", "--exe", str(exe), "--level", "full",
                     "--jobs", "4", "--report", str(report)], timeout=1500)
        if not ok:
            failures.append(f"core-tests-{label}")

    # Suites C++ especificas (incluidas las nuevas 2B.5) en core-release y qt-release.
    for label, exe_dir in (("core-release", core_dir), ("qt-release", qt_dir)):
        env = qt_env(exe_dir) if label == "qt-release" else core_env(exe_dir)
        for t in ("tst_daemon", "tst_sync", "tst_graph", "tst_routing", "tst_routing_live"):
            exe = exe_dir / f"{t}.exe"
            if exe.exists():
                ok, _ = run(f"{t}-{label}", [exe], env=env, timeout=900)
                if not ok:
                    failures.append(f"{t}-{label}")
            else:
                failures.append(f"{t}-{label}-missing")
        for script, tag in (("tests/python/test_shared_session.py", "tst-python-sdk"),
                            ("tests/python/test_live_follow_core.py", "tst-python-live-follow-core"),
                            ("tests/python/test_routing_sdk.py", "tst-python-routing")):
            ok, _ = run(f"{tag}-{label}", [sys.executable, script, "--exe-dir", str(exe_dir)],
                        env=env, timeout=600)
            if not ok:
                failures.append(f"{tag}-{label}")
        if label == "qt-release":
            ok, _ = run("tst-python-live-follow-studio",
                        [sys.executable, "tests/python/test_live_follow_studio.py", "--exe-dir", str(exe_dir)],
                        env=env, timeout=300)
            if not ok:
                failures.append("tst-python-live-follow-studio")

    # Tests Qt nuevos con salida QTest capturada (-o fichero,txt).
    qenv = qt_env(qt_dir)
    for t in ("tst_live_follow", "tst_live_follow_ui", "tst_routing_ui"):
        exe = qt_dir / f"{t}.exe"
        out_file = LOGS / f"{t}-qtest.txt"
        ok, _ = run(f"{t}-qt-release", [exe, "-o", str(out_file) + ",txt"], env=qenv, timeout=600)
        if not ok:
            failures.append(t)

    # CTest completos.
    ok, _ = run("ctest-core-release", ["ctest", "--test-dir", "build/core-release", "-C", "Release",
                                       "--output-on-failure"], timeout=1800)
    if not ok:
        failures.append("ctest-core-release")
    ok, _ = run("ctest-qt-release", ["ctest", "--test-dir", "build/qt-release", "-C", "Release",
                                     "--output-on-failure"], timeout=2700)
    if not ok:
        failures.append("ctest-qt-release")

    # Catalogo de comandos / formato v8 / standalone/headless.
    ok, out = run("daw-info", [qt_dir / "daw.exe", "info"], timeout=60)
    try:
        info = json.loads(out[out.find("{"):])
        (LOGS / "daw-info.json").write_text(json.dumps(info, indent=2, ensure_ascii=False), encoding="utf-8")
        tools = info.get("capabilities", {}).get("tools", [])
        rcount = sum(1 for t in tools if str(t.get("name", "")).startswith("routing."))
        if info.get("info", {}).get("formatVersion") != 8:
            failures.append("daw-info-formatVersion")
        if len(tools) != 180 or rcount != 16:
            failures.append(f"daw-info-catalog-{len(tools)}-{rcount}")
    except Exception as exc:
        failures.append(f"daw-info-parse: {exc}")

    run("dawai-core-version", [core_dir / "dawai-core.exe", "--version"], timeout=30)
    run("dawai-studio-version", [qt_dir / "dawai-studio.exe", "--version"], env=qenv, timeout=30)
    ok, _ = run("dawai-studio-smoke", [qt_dir / "dawai-studio.exe", "--smoke-test"], env=qenv, timeout=60)
    if not ok:
        failures.append("dawai-studio-smoke")
    tmp_wav = pathlib.Path(os.environ.get("TEMP", str(ROOT))) / "dawai_2b5_standalone_render.wav"
    ok, _ = run("daw-render-standalone",
                [core_dir / "daw.exe", "render", "tests/fixtures/phase2_demo.daw.json", str(tmp_wav)], timeout=120)
    if not ok:
        failures.append("daw-render-standalone")
    if tmp_wav.exists():
        try:
            tmp_wav.unlink()
        except Exception:
            pass

    if args.demo:
        ok, _ = run("demo-evidence", [sys.executable, "scripts/phase2b5_demo.py",
                                      "--exe-dir", str(qt_dir), "--out-dir", str(OUT)], timeout=420)
        if not ok:
            failures.append("demo-evidence")
    if args.bench:
        ok, _ = run("bench-routing", [sys.executable, "scripts/phase2b5_bench.py",
                                      "--exe-dir", str(qt_dir),
                                      "--out", str(OUT / "benchmarks" / "bench_routing.json")], timeout=600)
        if not ok:
            failures.append("bench-routing")

    print(f"PHASE2B5 VALIDATE RELEASE FAILURES: {failures}", flush=True)
    return not failures


def stage_debug(args):
    failures = []
    if not args.no_build:
        ok, _ = run("build-core-debug", ["cmake", "--build", "--preset", "core-debug", "--parallel", "8"],
                    timeout=1800)
        if not ok:
            failures.append("build-core-debug")
        ok, _ = run("build-qt-debug", ["cmake", "--build", "--preset", "qt-debug", "--parallel", "8"],
                    timeout=2700)
        if not ok:
            failures.append("build-qt-debug")
    ok, _ = run("ctest-core-debug", ["ctest", "--test-dir", "build/core-debug", "-C", "Debug",
                                     "--output-on-failure"], timeout=1800)
    if not ok:
        failures.append("ctest-core-debug")
    ok, _ = run("ctest-qt-debug", ["ctest", "--test-dir", "build/qt-debug", "-C", "Debug",
                                   "--output-on-failure"], timeout=2700)
    if not ok:
        failures.append("ctest-qt-debug")
    print(f"PHASE2B5 VALIDATE DEBUG FAILURES: {failures}", flush=True)
    return not failures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", choices=["release", "debug", "all"], default="all")
    ap.add_argument("--demo", action="store_true", help="ejecutar demo/evidencia real (Release)")
    ap.add_argument("--bench", action="store_true", help="ejecutar benchmark completo (Release)")
    ap.add_argument("--no-build", action="store_true", help="no compilar; solo ejecutar pruebas")
    args = ap.parse_args()
    ok_rel = stage_release(args) if args.stage in ("release", "all") else True
    ok_dbg = stage_debug(args) if args.stage in ("debug", "all") else True
    return 0 if ok_rel and ok_dbg else 1


if __name__ == "__main__":
    raise SystemExit(main())
