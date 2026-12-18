#!/usr/bin/env python3
"""Genera y verifica la evidencia reproducible de la Fase 2B.4 (Modular Graph Engine).

Uso:
  python scripts/phase2b4_demo.py [--exe build/core-release/Release/dawgraph-demo.exe]
                                  [--out docs/qt6-migration/phase2b4]

El script ejecuta el binario real `dawgraph-demo`, comprueba el informe y los
artefactos obligatorios (grafos, WAV, análisis, benchmarks, RT) y copia los
scripts reproducibles dentro de la carpeta de evidencia.
"""
import argparse
import json
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
REQUIRED_CHECKS = [
    "01_crear_grafo", "02_validar_grafo", "03_compilar_grafo", "04_procesar_audio",
    "05_modificar_parametros", "06_ramas_paralelas", "07_compensacion_latencia_pdc",
    "08_eventos", "09_serializacion", "10_recarga", "11_reproduccion_equivalente",
    "12_rechazo_grafo_invalido", "13_conservacion_grafo_activo",
    "14_cambio_topologia_en_reproduccion", "15_reclamacion_diferida",
    "16_exportacion_wav", "17_informe_json",
]
REQUIRED_ARTIFACTS = [
    "graphs/demo_main.graph.json", "graphs/pdc_impulse.graph.json", "graphs/feedback.graph.json",
    "graphs/subgraph_demo.graph.json", "graphs/invalid_cycle.graph.json",
    "presets/demo_bright_preset.json", "wav/demo_main.wav", "wav/pdc_impulse.wav",
    "analysis/report.json", "benchmarks/perf_graph.json", "benchmarks/rt_instrumentation.json",
    "demo_report.json", "demo.log",
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build" / "core-release" / "Release" / "dawgraph-demo.exe"))
    ap.add_argument("--out", default=str(ROOT / "docs" / "qt6-migration" / "phase2b4"))
    args = ap.parse_args()
    exe = pathlib.Path(args.exe)
    out = pathlib.Path(args.out)
    if not exe.exists():
        print(f"ERROR: no existe {exe}; compila dawgraph-demo primero", file=sys.stderr)
        return 2
    out.mkdir(parents=True, exist_ok=True)
    logs = out / "logs"
    logs.mkdir(exist_ok=True)
    proc = subprocess.run([str(exe), "--out", str(out)], capture_output=True, text=True, timeout=600)
    console = (proc.stdout or "") + (proc.stderr or "")
    (logs / "demo_console.txt").write_text(console, encoding="utf-8")
    print(console, end="")
    failures = []
    if proc.returncode != 0:
        failures.append(f"dawgraph-demo exit={proc.returncode}")
    report_path = out / "demo_report.json"
    if report_path.exists():
        report = json.loads(report_path.read_text(encoding="utf-8"))
        if not report.get("ok"):
            failures.append("demo_report.ok != true")
        if report.get("checksFailed", 1) != 0:
            failures.append(f"checksFailed={report.get('checksFailed')}")
        checks = {c["name"]: c["ok"] for c in report.get("checks", [])}
        for name in REQUIRED_CHECKS:
            if name not in checks:
                failures.append(f"check ausente: {name}")
            elif not checks[name]:
                failures.append(f"check fallido: {name}")
    else:
        failures.append("falta demo_report.json")
    for rel in REQUIRED_ARTIFACTS:
        p = out / rel
        if not p.exists() or p.stat().st_size == 0:
            failures.append(f"artefacto ausente/vacio: {rel}")
    # Copiar scripts reproducibles a la evidencia.
    scripts_dir = out / "scripts"
    scripts_dir.mkdir(exist_ok=True)
    for name in ("phase2b4_demo.py", "phase2b4_validate.py"):
        src = ROOT / "scripts" / name
        if src.exists():
            shutil.copy2(src, scripts_dir / name)
    if failures:
        print("PHASE2B4 DEMO VERIFY FAIL:", failures, file=sys.stderr)
        return 1
    print(f"PHASE2B4 DEMO VERIFY OK: {len(REQUIRED_CHECKS)} checks obligatorios, artefactos={len(REQUIRED_ARTIFACTS)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
