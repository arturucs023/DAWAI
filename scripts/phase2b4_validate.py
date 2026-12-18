#!/usr/bin/env python3
"""Validación reproducible Release/Debug de la Fase 2B.4.

Ejecuta compilaciones core-only/Qt Release y Debug, CTest completos, suite del
núcleo FULL (516 checks previstos) y guarda logs en docs/qt6-migration/phase2b4/logs/.
No modifica código ni proyecto; solo compila y ejecuta pruebas.
"""
import argparse
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LOGS = ROOT / "docs" / "qt6-migration" / "phase2b4" / "logs"


def run(name, cmd, cwd=ROOT, timeout=1200):
    LOGS.mkdir(parents=True, exist_ok=True)
    log_path = LOGS / f"{name}.txt"
    print(f">>> {name}: {' '.join(str(c) for c in cmd)}")
    p = subprocess.run([str(c) for c in cmd], cwd=str(cwd), capture_output=True, text=True, timeout=timeout)
    out = (p.stdout or "") + (p.stderr or "")
    log_path.write_text(out, encoding="utf-8")
    print(out[-1200:])
    if p.returncode != 0:
        print(f"FAIL {name} exit={p.returncode}; ver {log_path}", file=sys.stderr)
    return p.returncode == 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", choices=["release", "debug", "all"], default="all")
    ap.add_argument("--demo", action="store_true", help="ejecutar también la demo/evidencia")
    args = ap.parse_args()
    failures = []
    if args.stage in ("release", "all"):
        # Core-only Release
        if not run("build-core-release", ["cmake", "--build", "--preset", "core-release", "--parallel", "8"]):
            failures.append("build-core-release")
        if not run("core-tests-release", [sys.executable, "scripts/run_tests.py", "--exe",
                                          "build/core-release/Release/daw_tests.exe", "--level", "full",
                                          "--jobs", "4", "--report", "build/core-release/test-report.json"]):
            failures.append("core-tests-release")
        if not run("ctest-core-release", ["ctest", "--test-dir", "build/core-release", "-C", "Release",
                                          "--output-on-failure"]):
            failures.append("ctest-core-release")
        # Qt Release
        if not run("build-qt-release", ["cmake", "--build", "--preset", "qt-release", "--parallel", "8"]):
            failures.append("build-qt-release")
        if not run("core-tests-qt-release", [sys.executable, "scripts/run_tests.py", "--exe",
                                             "build/qt-release/Release/daw_tests.exe", "--level", "full",
                                             "--jobs", "4", "--report", "build/qt-release/test-report.json"]):
            failures.append("core-tests-qt-release")
        if not run("ctest-qt-release", ["ctest", "--test-dir", "build/qt-release", "-C", "Release",
                                        "--output-on-failure"], timeout=1500):
            failures.append("ctest-qt-release")
        if args.demo:
            if not run("demo-evidence", [sys.executable, "scripts/phase2b4_demo.py"]):
                failures.append("demo-evidence")
    if args.stage in ("debug", "all"):
        if not run("build-core-debug", ["cmake", "--build", "--preset", "core-debug", "--parallel", "8"]):
            failures.append("build-core-debug")
        if not run("ctest-core-debug", ["ctest", "--test-dir", "build/core-debug", "-C", "Debug",
                                        "--output-on-failure"], timeout=1800):
            failures.append("ctest-core-debug")
        if not run("build-qt-debug", ["cmake", "--build", "--preset", "qt-debug", "--parallel", "8"]):
            failures.append("build-qt-debug")
        if not run("ctest-qt-debug", ["ctest", "--test-dir", "build/qt-debug", "-C", "Debug",
                                      "--output-on-failure"], timeout=2400):
            failures.append("ctest-qt-debug")
    print("PHASE2B4 VALIDATE FAILURES:", failures)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
