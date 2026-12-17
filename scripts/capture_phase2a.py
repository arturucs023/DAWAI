#!/usr/bin/env python3
"""Genera las capturas reales de Fase 2A (prototipos visuales DAWAI Design Preview).

Uso (desde la raiz del repo, tras compilar el target dawai-design-preview):
  python scripts/capture_phase2a.py
  python scripts/capture_phase2a.py --exe build/qt-release/Release/dawai-design-preview.exe
  python scripts/capture_phase2a.py --only views --variants A1 --views arrangement --resolutions 1280x720

Estructura de salida (docs/qt6-migration/phase2a/):
  captures/<A1|A2|A3>/<vista>/<1280x720|1920x1080|2560x1440>.png
  dpi/<vista>-<variante>/scale-<100|125|150|200>.png
  states/<nombre>.png
  captures/manifest.json

El ejecutable se lanza con QT_QPA_PLATFORM=offscreen (render real de Qt Quick,
DPR=1, sin ventanas robando foco). No usa datos reales de usuario: el prototipo
lee el fixture versionado y datos DEMO; no toca QSettings porque cada captura
pasa argumentos CLI (modo reproducible).
"""
import argparse
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_EXE = ROOT / "build" / "qt-release" / "Release" / "dawai-design-preview.exe"
OUT_ROOT = ROOT / "docs" / "qt6-migration" / "phase2a"

VARIANTS = ["A1", "A2", "A3"]
VIEWS = ["arrangement", "pianoRoll", "rack", "mixer", "devices", "ai"]
RESOLUTIONS = ["1280x720", "1920x1080", "2560x1440"]

# workspace por defecto por vista (debe coincidir con main.cpp/defaultWorkspaceForView)
VIEW_WORKSPACE = {
    "arrangement": "production",
    "pianoRoll": "composition",
    "rack": "composition",
    "mixer": "mixing",
    "devices": "sound",
    "ai": "ai",
}

DPI_CASES = [
    ("arrangement", "A1", 1280, 720, [100, 125, 150, 200]),
    ("devices", "A1", 1280, 720, [150]),
    ("ai", "A1", 1280, 720, [200]),
]

STATE_CASES = [
    ("mastering-workspace-A1-1280x720", "A1", ["--workspace", "mastering"], "workspace mastering (Device Rack master + automatizacion + panel Mastering)", "1280x720"),
    ("right-jobs-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--right", "jobs"], "panel derecho Trabajos", "1280x720"),
    ("right-history-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--right", "history"], "panel derecho Historial", "1280x720"),
    ("right-activity-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--right", "activity"], "panel derecho Actividad de agentes", "1280x720"),
    ("right-mastering-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--right", "mastering"], "panel derecho Masterizacion", "1280x720"),
    ("right-ai-summary-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--right", "aiProducer"], "panel derecho AI Producer resumen", "1280x720"),
    ("bottom-effects-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--bottom", "effects"], "panel inferior Efectos", "1280x720"),
    ("bottom-mixer-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--bottom", "mixer"], "panel inferior Mixer compacto", "1280x720"),
    ("bottom-devices-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--bottom", "devices"], "panel inferior cadena de dispositivos", "1280x720"),
    ("bottom-automation-A1-1280x720", "A1", ["--workspace", "production", "--view", "arrangement", "--bottom", "automation"], "panel inferior Automatizacion", "1280x720"),
    ("ai-with-activity-right-A1-1280x720", "A1", ["--workspace", "ai", "--right", "activity"], "AI Producer con panel derecho de actividad visible", "1280x720"),
    ("mastering-workspace-A2-1280x720", "A2", ["--workspace", "mastering"], "workspace mastering en variante A2", "1280x720"),
    ("mastering-workspace-A3-1280x720", "A3", ["--workspace", "mastering"], "workspace mastering en variante A3", "1280x720"),
]


def find_qt_bin(exe_path):
    env_bin = os.environ.get("QT_BIN")
    if env_bin and pathlib.Path(env_bin).is_dir():
        return env_bin
    candidates = [
        r"C:\Qt\6.12.1\msvc2022_64\bin",
        pathlib.Path(exe_path).resolve().parent,
    ]
    for c in candidates:
        if pathlib.Path(c, "Qt6Core.dll").exists() or pathlib.Path(c, "Qt6Core.dll").exists():
            return c
    return r"C:\Qt\6.12.1\msvc2022_64\bin"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


class Capturer:
    def __init__(self, exe, out_root, delay, dry=False):
        self.exe = str(pathlib.Path(exe).resolve())
        self.out_root = pathlib.Path(out_root).resolve()
        self.delay = delay
        self.dry = dry
        self.qt_bin = find_qt_bin(self.exe)
        self.env = os.environ.copy()
        self.env["PATH"] = self.qt_bin + os.pathsep + self.env.get("PATH", "")
        self.env["QT_QPA_PLATFORM"] = "offscreen"
        self.records = []
        self.failures = []

    def capture(self, rel_png, args, meta):
        out_path = self.out_root / rel_png
        cmd = [self.exe] + list(args) + ["--delay", str(self.delay), "--screenshot", str(out_path)]
        meta = dict(meta)
        meta["file"] = str(pathlib.Path("docs/qt6-migration/phase2a") / rel_png).replace("\\", "/")
        if self.dry:
            print("[dry]", meta["file"])
            return True
        out_path.parent.mkdir(parents=True, exist_ok=True)
        if out_path.exists():
            out_path.unlink()
        t0 = time.time()
        proc = subprocess.run(cmd, env=self.env, capture_output=True, text=True, encoding="utf-8", errors="replace")
        elapsed = round(time.time() - t0, 2)
        stderr = (proc.stderr or "").strip()
        ok = proc.returncode == 0 and "SCREENSHOT OK" in (proc.stdout or "") and out_path.exists()
        if not ok:
            self.failures.append({"file": meta["file"], "rc": proc.returncode, "stderr": stderr, "stdout": (proc.stdout or "").strip()})
            print("FAIL", meta["file"], "rc", proc.returncode, stderr[:300])
            return False
        meta.update({
            "bytes": out_path.stat().st_size,
            "sha256": sha256_file(out_path),
            "elapsed_s": elapsed,
            "stderr_empty": stderr == "",
            "stdout": (proc.stdout or "").strip(),
        })
        self.records.append(meta)
        print("OK  ", meta["file"], meta.get("width"), "x", meta.get("height"), "scale", meta.get("scale", "1"))
        return True

    def run_views(self, variants, views, resolutions):
        for variant in variants:
            for view in views:
                ws = VIEW_WORKSPACE[view]
                for res in resolutions:
                    w, h = [int(x) for x in res.split("x")]
                    rel = f"captures/{variant}/{view}/{res}.png"
                    self.capture(rel, [
                        "--variant", variant, "--view", view, "--workspace", ws,
                        "--size", res,
                    ], {
                        "kind": "view", "variant": variant, "view": view, "workspace": ws,
                        "width": w, "height": h, "scale": "1",
                    })

    def run_dpi(self):
        for view, variant, w, h, scales in DPI_CASES:
            ws = VIEW_WORKSPACE[view]
            for pct in scales:
                scale = pct / 100.0
                scale_txt = ("%g" % scale)
                rel = f"dpi/{view}-{variant}/scale-{pct}.png"
                self.capture(rel, [
                    "--variant", variant, "--view", view, "--workspace", ws,
                    "--size", f"{w}x{h}", "--scale", scale_txt,
                ], {
                    "kind": "dpi", "variant": variant, "view": view, "workspace": ws,
                    "logical_width": w, "logical_height": h, "scale_percent": pct,
                    "width": int(round(w * scale)), "height": int(round(h * scale)), "scale": scale_txt,
                })

    def run_states(self):
        for name, variant, extra_args, desc, res in STATE_CASES:
            w, h = [int(x) for x in res.split("x")]
            rel = f"states/{name}.png"
            self.capture(rel, ["--variant", variant, "--size", res] + list(extra_args), {
                "kind": "state", "variant": variant, "description": desc,
                "width": w, "height": h, "scale": "1",
            })


def main():
    ap = argparse.ArgumentParser(description="Capturas reales Fase 2A (DAWAI Design Preview)")
    ap.add_argument("--exe", default=str(DEFAULT_EXE))
    ap.add_argument("--out", default=str(OUT_ROOT))
    ap.add_argument("--delay", type=int, default=700)
    ap.add_argument("--only", choices=["all", "views", "dpi", "states"], default="all")
    ap.add_argument("--variants", default=",".join(VARIANTS))
    ap.add_argument("--views", default=",".join(VIEWS))
    ap.add_argument("--resolutions", default=",".join(RESOLUTIONS))
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    exe = pathlib.Path(args.exe)
    if not exe.exists() and not args.dry_run:
        print(f"No existe el ejecutable: {exe}", file=sys.stderr)
        return 2

    cap = Capturer(exe, args.out, args.delay, args.dry_run)
    if args.only in ("all", "views"):
        cap.run_views(args.variants.split(","), args.views.split(","), args.resolutions.split(","))
    if args.only in ("all", "dpi"):
        cap.run_dpi()
    if args.only in ("all", "states"):
        cap.run_states()

    manifest_path = cap.out_root / "captures" / "manifest.json"
    if not args.dry_run:
        manifest_path.parent.mkdir(parents=True, exist_ok=True)
        manifest = {
            "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "executable": cap.exe,
            "platform": "offscreen",
            "delay_ms": args.delay,
            "fixture": "tests/fixtures/phase2_demo.daw.json",
            "total_captures": len(cap.records),
            "failures": cap.failures,
            "captures": cap.records,
        }
        # Si se ejecuta por subconjuntos, fusiona con el manifiesto existente.
        if manifest_path.exists() and args.only != "all":
            try:
                old = json.loads(manifest_path.read_text(encoding="utf-8"))
                merged = {r["file"]: r for r in old.get("captures", [])}
                for r in cap.records:
                    merged[r["file"]] = r
                manifest["captures"] = [merged[k] for k in sorted(merged)]
                manifest["total_captures"] = len(manifest["captures"])
            except Exception:
                pass
        manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"Manifiesto: {manifest_path} ({manifest['total_captures']} capturas, {len(cap.failures)} fallos)")
    if cap.failures:
        for f in cap.failures:
            print("FALLO:", f, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
