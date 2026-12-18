#!/usr/bin/env python3
"""Runner de pruebas selectivo/paralelo de DAWAI (optimizacion de tests).

Modos:
  (sin args)              FULL: todas las suites, en paralelo por shards.
  --level smoke|integration|full
  --only nombre[,nombre]  suites exactas (validado contra --list del binario)
  --changed [BASE]        seleccion por impacto: mapea los ficheros cambiados
                          (git diff contra BASE, por defecto HEAD) a modulos
                          y de ahi a suites segun sus dependencias declaradas.
                          Cambio no reconocible o transversal -> FULL.
  --jobs N                paralelismo (defecto: min(4, cpu))
  --use-cache             reutiliza resultados SOLO si el hash de
                          (binario + fixtures + seleccion) coincide y fue ok.
  --report RUTA           informe JSON (defecto: build/test-report.json)
  --exe RUTA              ruta a daw_tests.exe (defecto: build/daw_tests.exe
                          o build/Release/daw_tests.exe, el mas nuevo)

Reglas de seguridad: nunca se omiten suites fuera de la seleccion explicita;
ante la duda se amplia a FULL; los fallos nunca se cachean ni se ocultan.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent

# Mapa fichero -> modulos (orden: gana la primera regla que casa).
MODULE_RULES = [
    ("src/json/", {"json"}),
    ("src/core/Project.", {"core", "storage"}),
    ("src/core/Commands.", {"commands", "core"}),
    ("src/core/session/", {"commands", "core"}),
    ("src/ipc/", {"commands", "core"}),
    ("src/daemon/", {"commands", "core"}),
    ("src/client/", {"commands", "core"}),
    ("src/graph/", set()),                 # suite CTest propia: tst_graph
    ("src/dsp/", set()),                   # cubierto por tst_graph (CTest)
    ("src/audio/Effects.", {"audio-effects"}),
    ("src/audio/Pdc.", {"audio-pdc"}),
    ("src/audio/Loudness.", {"audio-loudness", "analysis"}),
    ("src/audio/Analysis.", {"analysis"}),
    ("src/audio/Mp3.", {"audio-mp3"}),
    ("src/audio/Recording.", {"audio-recording", "wasapi"}),
    ("src/audio/Render.", {"render", "audio"}),
    ("src/audio/Wav.", {"audio", "render"}),
    ("src/audio/Wasapi.", {"wasapi", "audio"}),
    ("src/plugins/Vst3Host.", {"plugins-vst3"}),
    ("src/plugins/ClapHost.", {"plugins-clap"}),
    ("src/plugins/WorkerProcess.", {"plugins-vst3", "plugins-clap"}),
    ("src/ai/", {"ai-mcp"}),
    ("src/main.cpp", {"commands", "ai-mcp"}),
    ("src/gui_main.cpp", set()),          # la GUI no tiene suite propia: suelo smoke
    ("src/ui/", {"qt-studio"}),            # UI Qt: la cubren los tests Qt (ctest); nucleo -> suelo smoke
    ("tests/qt/", {"qt-studio"}),
    ("tests/qml/", {"qt-studio"}),
    ("licenses/", set()),
    ("scripts/install_qt.py", set()),
    ("tests/clap_test_plugin.cpp", {"plugins-clap"}),
    ("tests/vst3_test_plugin.cpp", {"plugins-vst3"}),
    ("tests/", None),                      # monolith: cualquier cambio en tests -> FULL
    ("third_party/vst3sdk/", {"plugins-vst3"}),
    ("third_party/clap/", {"plugins-clap"}),
    ("sdk/", {"extensions", "scripting"}),
    ("examples/extensions/", {"extensions"}),
    ("examples/", {"extensions", "scripting"}),
    ("CMakeLists.txt", None),
    ("CMakePresets.json", None),
    ("scripts/build.ps1", None),
    (".github/", None),
    ("docs/", set()),
]
DOC_SUFFIXES = {".md"}

# Peso estimado (relativo) para equilibrar shards.
COST = {"recording": 4, "jobs": 4, "backup-stress": 3, "loudness": 2, "vst3-integration": 3,
        "extensions": 3, "mcp-acceptance": 2}
SERIAL_ONLY = {"recording"}  # dispositivo de audio: nunca en paralelo con otros


def find_exe(explicit):
    if explicit:
        return pathlib.Path(explicit)
    cands = [ROOT / "build" / "daw_tests.exe", ROOT / "build" / "Release" / "daw_tests.exe",
             ROOT / "build" / "Debug" / "daw_tests.exe"]
    existing = [c for c in cands if c.exists()]
    if not existing:
        return cands[0]
    return max(existing, key=lambda p: p.stat().st_mtime)


def list_suites(exe):
    out = subprocess.run([str(exe), "--list"], capture_output=True, text=True, timeout=60)
    suites = []
    for line in out.stdout.splitlines():
        parts = line.strip().split("\t")
        if len(parts) == 3:
            suites.append({"name": parts[0], "level": parts[1],
                           "deps": set(parts[2].split(",")) if parts[2] else set()})
    return suites


def changed_files(base):
    files = set()
    for cmd in (["git", "diff", "--name-only", base],
                ["git", "diff", "--name-only", "--cached"],
                ["git", "ls-files", "--others", "--exclude-standard"]):
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=60, cwd=str(ROOT))
            for line in r.stdout.splitlines():
                if line.strip():
                    files.add(line.strip().replace("\\", "/"))
        except Exception:
            pass
    files.discard("build/test-report.json")
    return sorted(files)


def modules_for_files(files):
    modules = set()
    force_full = False
    for f in files:
        if pathlib.PurePosixPath(f).suffix in DOC_SUFFIXES:
            continue
        matched = False
        for prefix, mods in MODULE_RULES:
            if f.startswith(prefix):
                matched = True
                if mods is None:
                    force_full = True
                else:
                    modules |= mods
                break
        if not matched:
            force_full = True  # desconocido: ampliar (regla de seguridad)
    return modules, force_full


def select_suites(suites, level, only, changed_base):
    by_name = {s["name"]: s for s in suites}
    if only:
        unknown = [n for n in only if n not in by_name]
        if unknown:
            raise SystemExit(f"suites desconocidas: {unknown} (usa --list)")
        return [by_name[n] for n in only], "only", []
    if changed_base is not None:
        files = changed_files(changed_base)
        modules, force_full = modules_for_files(files)
        if force_full:
            return suites, "changed->FULL (transversal/desconocido)", files
        selected = [s for s in suites if s["level"] == "smoke" or (s["deps"] & modules)]
        if not selected:
            selected = [s for s in suites if s["level"] == "smoke"]
        return selected, f"changed->{sorted(modules) or 'suelo smoke'}", files
    rank = {"smoke": 0, "integration": 1, "full": 2}[level]
    selected = [s for s in suites if {"smoke": 0, "integration": 1, "full": 2}[s["level"]] <= rank]
    return selected, f"level={level}", []


def shard(selected, jobs):
    names = [s["name"] for s in selected]
    if jobs <= 1 or len(names) <= 1:
        return [names]
    serial = [n for n in names if n in SERIAL_ONLY]
    rest = [n for n in names if n not in SERIAL_ONLY]
    bins = [[] for _ in range(jobs)]
    loads = [0] * jobs
    for n in sorted(rest, key=lambda x: -COST.get(x, 1)):
        i = min(range(jobs), key=lambda k: loads[k])
        bins[i].append(n)
        loads[i] += COST.get(n, 1)
    shards = [b for b in bins if b]
    for n in serial:
        shards.append([n])
    return shards


def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def cache_key(exe, shard_names):
    h = hashlib.sha256()
    h.update(sha256_file(exe).encode())
    exe_dir = exe.parent
    for fixture in ("daw-test.clap", "daw-test-vst.vst3", "daw.exe"):
        fp = exe_dir / fixture
        if fp.exists():
            h.update(sha256_file(fp).encode())
    h.update(("|".join(sorted(shard_names))).encode())
    h.update(sys.version.encode())
    return h.hexdigest()[:24]


def run_shard(exe, names, use_cache, cache_dir):
    key = cache_key(exe, names) if use_cache else None
    cache_file = (cache_dir / f"{key}.json") if key else None
    if use_cache and cache_file and cache_file.exists():
        try:
            data = json.loads(cache_file.read_text(encoding="utf-8"))
            if data.get("exitCode") == 0:
                return {"suites": names, "exitCode": 0, "durationMs": 0, "cached": True,
                        "checksPassed": data.get("checksPassed", 0), "checksFailed": data.get("checksFailed", 0),
                        "stdoutTail": data.get("stdoutTail", "")}
        except Exception:
            pass
    t0 = time.time()
    try:
        r = subprocess.run([str(exe), "--only", ",".join(names)],
                           capture_output=True, text=True, timeout=900, cwd=str(ROOT))
        out, code = (r.stdout or "") + (r.stderr or ""), r.returncode
    except subprocess.TimeoutExpired as e:
        out, code = (e.stdout or b"").decode("utf-8", "replace") if isinstance(e.stdout, bytes) else "", 124
    dur = int((time.time() - t0) * 1000)
    passed = failed = 0
    for line in out.splitlines():
        if "RESULTADO:" in line:
            try:
                parts = line.replace("RESULTADO:", "").split(",")
                passed = int(parts[0].strip().split()[0])
                failed = int(parts[1].strip().split()[0])
            except Exception:
                pass
    result = {"suites": names, "exitCode": code, "durationMs": dur, "cached": False,
              "checksPassed": passed, "checksFailed": failed, "stdoutTail": out[-400:]}
    if use_cache and code == 0 and cache_file:
        cache_dir.mkdir(parents=True, exist_ok=True)
        cache_file.write_text(json.dumps(result), encoding="utf-8")
    return result


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument("--exe", default=None)
    ap.add_argument("--level", default="full", choices=["smoke", "integration", "full"])
    ap.add_argument("--only", default=None)
    ap.add_argument("--changed", nargs="?", const="HEAD", default=None)
    ap.add_argument("--jobs", type=int, default=min(4, (os.cpu_count() or 2)))
    ap.add_argument("--use-cache", action="store_true")
    ap.add_argument("--report", default=str(ROOT / "build" / "test-report.json"))
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()

    exe = find_exe(args.exe)
    if not exe.exists():
        print(f"no existe el binario de tests: {exe} (compila primero)", file=sys.stderr)
        return 2
    suites = list_suites(exe)
    if args.list:
        for s in suites:
            print(f"{s['name']}\t{s['level']}\t{','.join(sorted(s['deps']))}")
        return 0
    only = [x.strip() for x in args.only.split(",") if x.strip()] if args.only else None
    selected, mode, files = select_suites(suites, args.level, only, args.changed)
    selected_names = [s["name"] for s in selected]
    skipped = [s["name"] for s in suites if s["name"] not in selected_names]
    shards = shard(selected, max(1, args.jobs))
    cache_dir = ROOT / "build" / "test-cache"
    t0 = time.time()
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futs = {pool.submit(run_shard, exe, names, args.use_cache, cache_dir): names for names in shards}
        for fut in concurrent.futures.as_completed(futs):
            results.append(fut.result())
    wall = time.time() - t0
    results.sort(key=lambda r: r["suites"][0] if r["suites"] else "")
    total_pass = sum(r["checksPassed"] for r in results)
    total_fail = sum(r["checksFailed"] for r in results)
    exec_time = sum(r["durationMs"] for r in results) / 1000.0
    for r in results:
        tag = "CACHED" if r["cached"] else "RUN"
        print(f"[{tag}] {','.join(r['suites'])} -> exit={r['exitCode']} "
              f"{r['checksPassed']} ok / {r['checksFailed']} fallos ({r['durationMs']} ms)")
        if r["exitCode"] != 0:
            print(r["stdoutTail"], file=sys.stderr)
    report = {
        "mode": mode, "level": args.level, "changedFiles": files,
        "selectedSuites": selected_names, "skippedSuites": skipped,
        "shards": results, "checksPassed": total_pass, "checksFailed": total_fail,
        "wallSeconds": round(wall, 2), "cpuSecondsApprox": round(exec_time, 2),
        "parallelJobs": max(1, args.jobs), "exe": str(exe),
        "exeSha256": sha256_file(exe)[:16],
    }
    report_path = pathlib.Path(args.report)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"RESULTADO: {total_pass} ok, {total_fail} fallos | wall={wall:.1f}s "
          f"suites={len(selected_names)}/{len(suites)} informe={report_path}")
    return 0 if total_fail == 0 and all(r["exitCode"] == 0 for r in results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
