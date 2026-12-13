#!/usr/bin/env python3
"""Productor IA especializado en reggaetón puertorriqueño clásico (2000-2008).

Flujo real por MCP (sin GUI): biblioteca del usuario -> selección de samples
por rasgos medidos -> patrones dembow por variantes/secciones -> bajo
coordinado -> melodía por motivo -> bucle render/evaluación/corrección ->
master WAV + proyecto editable + informe JSON con justificaciones.

Uso:
  python examples/reggaeton_producer.py [--exe build/daw.exe]
      [--library "C:/.../One Shots"] [--out carpeta] [--seed 7] [--bpm 92]
"""
import argparse, json, math, os, pathlib, random, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PBAR = 3840          # ticks por compás (4/4, PPQ 960)
STEP = 240           # 16avo


# ------------------------------------------------------------------- MCP
class McpClient:
    def __init__(self, exe, allow_dir, env_extra=None):
        env = dict(os.environ)
        if env_extra:
            env.update(env_extra)
        self.proc = subprocess.Popen(
            [str(exe), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete",
             "--allow-dir", str(allow_dir)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT), env=env)
        self.next_id = 0
        self._send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                  "clientInfo": {"name": "dawai-reggaeton-producer", "version": "1.0"}})
        self._write({"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})

    def _write(self, obj):
        self.proc.stdin.write(json.dumps(obj) + "\n"); self.proc.stdin.flush()

    def _send(self, method, params):
        self.next_id += 1
        want = self.next_id
        self._write({"jsonrpc": "2.0", "id": want, "method": method, "params": params})
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError(f"sin respuesta MCP a {method}: proceso terminado")
            msg = json.loads(line)
            if msg.get("id") != want:
                continue
            if "error" in msg:
                raise RuntimeError(f"MCP error en {method}: {msg['error']}")
            return msg.get("result")

    def call(self, tool, arguments=None, actor=None, confirm=False):
        params = {"name": tool, "arguments": arguments or {}}
        if actor:
            params["_actor"] = actor
        if confirm:
            params["_confirm"] = True
        result = self._send("tools/call", params)
        if result.get("isError"):
            text = "".join(c.get("text", "") for c in result.get("content", []))
            raise RuntimeError(f"tool {tool} fallo: {text}")
        if result.get("structuredContent") is not None:
            return result["structuredContent"]
        for c in result.get("content", []):
            if c.get("type") == "text":
                try:
                    return json.loads(c["text"])
                except Exception:
                    return {"text": c["text"]}
        return {}

    def close(self):
        self.proc.stdin.close(); self.proc.wait(timeout=10)


# ------------------------------------------------------- rasgos de audio
def read_wav_mono(path):
    """Parser RIFF mínimo: PCM 8/16/24/32 y float32/64 -> mono float list + sr."""
    data = pathlib.Path(path).read_bytes()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        return None, 0
    fmt = None
    pos = 12
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]; size = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            tag, ch, sr, _br, _ba, bits = fmt
            frame = ch * (bits // 8)
            n = len(body) // frame
            out = []
            if tag == 3 and bits == 32:
                vals = struct.unpack(f"<{n * ch}f", body[:n * ch * 4])
                out = [sum(vals[i * ch:(i + 1) * ch]) / ch for i in range(n)]
            elif tag == 1 and bits == 16:
                vals = struct.unpack(f"<{n * ch}h", body[:n * ch * 2])
                out = [sum(vals[i * ch:(i + 1) * ch]) / ch / 32768.0 for i in range(n)]
            elif tag == 1 and bits == 24:
                for i in range(n):
                    acc = 0
                    for c in range(ch):
                        o = (i * ch + c) * 3
                        v = body[o] | (body[o + 1] << 8) | (body[o + 2] << 16)
                        acc += (v - 0x1000000 if v & 0x800000 else v) / 8388608.0
                    out.append(acc / ch)
            elif tag == 1 and bits == 32:
                vals = struct.unpack(f"<{n * ch}i", body[:n * ch * 4])
                out = [sum(vals[i * ch:(i + 1) * ch]) / ch / 2147483648.0 for i in range(n)]
            else:
                return None, sr
            return out, sr
        pos += 8 + size + (size & 1)
    return None, 0


def audio_features(path):
    x, sr = read_wav_mono(path)
    if not x or not sr:
        return None
    import numpy as np
    a = np.abs(np.asarray(x, dtype=np.float64))
    peak = float(a.max()) if len(a) else 0.0
    if peak <= 0:
        return None
    ipk = int(a.argmax())
    attack = ipk / sr
    below = np.where(a[ipk:] < peak * 0.1)[0]
    decay20 = (below[0] / sr) if len(below) else len(a) / sr
    seg = np.asarray(x[:sr * 2], dtype=np.float64)
    if len(seg) < 512:
        seg = np.pad(seg, (0, 512 - len(seg)))
    spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
    freqs = np.fft.rfftfreq(len(seg), 1 / sr)
    total = spec.sum() + 1e-12
    centroid = float((freqs * spec).sum() / total)
    low_ratio = float(spec[freqs < 150].sum() / total)
    return {"duration": len(x) / sr, "peak": peak, "attack": attack,
            "decay20": decay20, "centroid": centroid, "lowRatio": low_ratio}


def role_of(path_str):
    parts = [p.lower() for p in pathlib.PureWindowsPath(path_str).parts]
    flat = "/".join(parts)
    def seg_has(words):
        return any(any(w in seg for w in words) for seg in parts)
    name = parts[-1] if parts else ""
    if seg_has(["crash"]) and "rev" not in name:
        return "crash"
    if seg_has(["kick", "bom", "pateo"]):
        return "kick"
    if seg_has(["clap"]):
        return "clap"
    if seg_has(["snare", "caja"]):
        return "snare"
    if seg_has(["shaker"]):
        return "shaker"
    if seg_has(["hat", "hihat", "hi-hat"]):
        return "ohat" if "open" in name else "chat"
    if seg_has(["palito", "stick"]):
        return "palitos"
    if seg_has(["percusion", "perc", "rim", "timbal"]):
        return "perc"
    return None


def range_score(v, lo, hi):
    if lo <= v <= hi:
        return 1.0
    d = (lo - v) if v < lo else (v - hi)
    return max(0.0, 1.0 - d / max(hi - lo, 1e-9) * 0.7)


def score_candidate(role, f):
    if f is None:
        return -1.0
    if role == "kick":
        return (range_score(f["duration"], 0.10, 0.55) * 0.3 + range_score(f["lowRatio"], 0.30, 1.0) * 0.35
                + range_score(f["peak"], 0.65, 1.01) * 0.2 + range_score(f["attack"], 0.0, 0.05) * 0.15)
    if role == "snare":
        return (range_score(f["duration"], 0.12, 0.45) * 0.3 + range_score(f["centroid"], 1500, 5500) * 0.3
                + range_score(f["peak"], 0.6, 1.01) * 0.2 + range_score(f["attack"], 0.0, 0.03) * 0.2)
    if role == "clap":
        return (range_score(f["duration"], 0.18, 1.2) * 0.35 + range_score(f["centroid"], 1200, 4500) * 0.3
                + range_score(f["peak"], 0.45, 1.01) * 0.2 + range_score(f["attack"], 0.0, 0.06) * 0.15)
    if role == "chat":
        return (range_score(f["duration"], 0.0, 0.22) * 0.4 + range_score(f["centroid"], 5000, 16000) * 0.4
                + range_score(f["peak"], 0.35, 1.01) * 0.2)
    if role == "ohat":
        return (range_score(f["duration"], 0.25, 1.2) * 0.4 + range_score(f["centroid"], 4500, 16000) * 0.4
                + range_score(f["peak"], 0.3, 1.01) * 0.2)
    if role == "shaker":
        return (range_score(f["duration"], 0.08, 0.5) * 0.35 + range_score(f["centroid"], 4000, 16000) * 0.35
                + range_score(f["peak"], 0.3, 1.01) * 0.3)
    if role == "perc":
        return (range_score(f["duration"], 0.02, 0.25) * 0.4 + range_score(f["centroid"], 500, 5000) * 0.35
                + range_score(f["peak"], 0.4, 1.01) * 0.25)
    if role == "palitos":
        return (range_score(f["duration"], 0.02, 0.18) * 0.4 + range_score(f["centroid"], 1500, 8000) * 0.35
                + range_score(f["peak"], 0.3, 1.01) * 0.25)
    if role == "crash":
        return (range_score(f["duration"], 0.8, 3.0) * 0.45 + range_score(f["centroid"], 3500, 14000) * 0.35
                + range_score(f["peak"], 0.3, 0.95) * 0.2)
    return 0.0


# ------------------------------------------------------------ estilo
# Variantes dembow: pasos (16avos) del compás para kick y snare/clap.
VARIANTS = {
    "clasico":  {"kick": [(0, 127), (8, 122)], "snare": [(6, 126), (14, 126)]},
    "bote":     {"kick": [(0, 127), (6, 108), (8, 124), (10, 92)], "snare": [(4, 124), (12, 124)]},
    "oscuro":   {"kick": [(0, 126), (10, 118), (12, 100)], "snare": [(8, 122)]},
    "tresillo": {"kick": [(0, 127), (6, 112), (14, 104)], "snare": [(4, 120), (12, 120)]},
}
SECTIONS = [  # nombre, compases, intensidad 0..1
    ("Intro", 2, 0.35), ("Verso", 4, 0.7), ("Coro", 4, 1.0),
    ("Verso", 4, 0.75), ("Puente", 2, 0.45), ("Coro", 4, 1.0), ("Outro", 2, 0.5),
]
CHORDS = [  # (nombre, raíz sub MIDI, tonos acorde en registro medio)
    ("Am", 33, [57, 60, 64]), ("F", 29, [53, 57, 60]),
    ("C", 36, [48 + 12, 52 + 12, 55 + 12 - 12]), ("G", 31, [55, 59, 62]),
]
CHORDS[2] = ("C", 36, [60, 64, 67])
AM_SCALE = [57, 59, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76]


def build_arrangement(seed, base_variant, variant_mix, hat_density, bass_mode, swing=18):
    """Devuelve dict role -> lista de (tickAbs, pitch, durTicks, vel) y metadatos."""
    rng = random.Random(seed)
    total_bars = sum(b for _n, b, _i in SECTIONS)
    notes = {r: [] for r in ("kick", "snare", "clap", "chat", "ohat", "shaker",
                             "perc", "palitos", "crash", "bass", "chords", "lead")}
    bar_idx = 0
    motif_idx = 0
    for sec_name, n_bars, inten in SECTIONS:
        variant_name = base_variant
        if variant_mix and sec_name in ("Coro", "Verso"):
            variant_name = variant_mix[(bar_idx + len(sec_name)) % len(variant_mix)]
        var = VARIANTS[variant_name]
        for bi in range(n_bars):
            bar = bar_idx + bi
            base = bar * PBAR
            chord_i = bar % 4
            _cn, sub_root, chord_tones = CHORDS[chord_i]
            full = inten >= 0.9
            mid = inten >= 0.6
            # Kick/snare/clap de la variante (en Intro no hay clap)
            for st, vel in var["kick"]:
                if sec_name == "Intro" and st != 0:
                    continue
                notes["kick"].append((base + st * STEP, 36, 460, int(vel * (0.75 + 0.25 * inten))))
            for st, vel in var["snare"]:
                if inten < 0.5:
                    continue
                f = 0.8 + 0.2 * inten
                notes["snare"].append((base + st * STEP, 38, 720, int(vel * f)))
                if sec_name != "Puente":
                    notes["clap"].append((base + st * STEP, 39, 960, int(102 * f)))
            # Ghost kick sembrado en coros/versos tardíos
            if full and bar % 2 == 1 and all(st != 10 for st, _v in var["kick"]):
                notes["kick"].append((base + 10 * STEP, 36, 380, 88))
            # Hats: 8vos siempre (si inten>0.3); 16avos según densidad; paso 15 libre (silencio)
            for s in range(16):
                if s == 15:
                    continue
                if s % 4 == 0:
                    vel = 112
                elif s % 2 == 0:
                    vel = 90
                else:
                    if rng.random() > hat_density * (0.45 + 0.55 * inten):
                        continue
                    vel = rng.randint(54, 74)
                tick = base + s * STEP + (swing if s % 2 == 1 else 0)
                notes["chat"].append((tick, 42, 200, vel))
            # Open hat: respiro al final de frase en intensidad alta
            if full and bar % 2 == 1:
                notes["ohat"].append((base + 14 * STEP, 46, 900, 92))
            # Shaker en 8vos alternos
            if inten >= 0.35:
                for s in range(0, 16, 2):
                    notes["shaker"].append((base + s * STEP, 44, 220, 100 if s % 4 == 0 else 64))
            # Perc/palitos sincopados (probabilidad por intensidad)
            if inten >= 0.55 and rng.random() < 0.85:
                notes["perc"].append((base + 3 * STEP, 50, 220, 80))
                notes["perc"].append((base + 11 * STEP, 50, 220, 86))
            if mid and "palitos" in notes:
                notes["palitos"].append((base + 4 * STEP, 52, 200, 66))
                notes["palitos"].append((base + 12 * STEP, 52, 200, 72))
            # Crash: frontera de sección (primer compás de coro y del tema)
            if bi == 0 and sec_name in ("Intro", "Coro"):
                notes["crash"].append((base, 49, 3840, 100))
            # Fill al final de cada grupo de 4 (snare 12-15) si hay intensidad
            if bi == n_bars - 1 and n_bars >= 4 and inten >= 0.7:
                for i, s in enumerate((12, 13, 14, 15)):
                    notes["snare"].append((base + s * STEP, 38, 320, 82 + i * 13))
            # Bajo coordinado con el kick
            kick_steps = [st for st, _v in var["kick"]]
            for st in kick_steps:
                if bass_mode == "offset":
                    notes["bass"].append((base + st * STEP + 120, sub_root, 340, 112))
                else:  # "staccato": alineado pero corto (convive con el bombo)
                    notes["bass"].append((base + st * STEP, sub_root, 400, 116))
            # Respuesta de bajo en el hueco del snare (8vo final)
            if mid:
                notes["bass"].append((base + 14 * STEP, sub_root + 12, 280, 84))
            # Stabs de acordes en contratiempo (síntesis de época)
            if inten >= 0.45:
                for st in (0, 6, 12):
                    for pp in chord_tones:
                        notes["chords"].append((base + st * STEP, pp, 300, 78))
            # Melodía por motivo (2 compases) con variación en el 4º compás de la frase
            if sec_name in ("Verso", "Coro") and inten >= 0.6:
                local = bi % 4
                if local == 0:
                    motif_idx = rng.randrange(3)
                if local in (0, 1, 2, 3):
                    motif_steps = [(0, 0), (3, 1), (6, 2), (8, 1), (11, 0)]
                    if local == 3:
                        motif_steps = motif_steps + [(14, 1)]  # cierre variado
                    shift = 1 if local == 3 else 0
                    for (st, deg) in motif_steps:
                        idx = max(0, min(len(AM_SCALE) - 1, 4 + motif_idx + deg + shift))
                        notes["lead"].append((base + st * STEP, AM_SCALE[idx], 300, 96))
        bar_idx += n_bars
    notes = {k: sorted(v) for k, v in notes.items()}
    # Recortar notas que salgan del arreglo
    total = total_bars * PBAR
    for k in notes:
        notes[k] = [n for n in notes[k] if n[0] < total]
    return notes, total_bars


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build" / "daw.exe"))
    ap.add_argument("--library", default=r"C:\Users\artur\Documents\sonidos\Prince_Y Beats Reggaeton Colleccion\One Shots")
    ap.add_argument("--out", default=str(ROOT / "build" / "validation" / "reggaeton_out"))
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--bpm", type=int, default=92)
    ap.add_argument("--iterations", type=int, default=3)
    args = ap.parse_args()

    out = pathlib.Path(args.out); out.mkdir(parents=True, exist_ok=True)
    lib = pathlib.Path(args.library)
    m = McpClient(pathlib.Path(args.exe), lib.parent if lib.exists() else ROOT,
                  env_extra={"DAWAI_LIBRARY_DB": str(out / "library-db.json")})
    report = {"sampleChoices": {}, "iterations": []}
    try:
        # ---- Biblioteca: registrar y elegir por rol con rasgos reales
        added = m.call("library.add", {"path": str(lib), "name": "Prince_Y One Shots"}, actor="productor")
        print(f"[productor] biblioteca registrada: {added.get('added')} archivos")
        entries = m.call("library.search", {"limit": 5000}, actor="productor")
        by_role = {}
        for e in entries:
            if not e.get("readable"):
                continue
            r = role_of(e.get("path", ""))
            if r:
                by_role.setdefault(r, []).append(e)
        chosen = {}
        for role in ("kick", "snare", "clap", "chat", "ohat", "shaker", "perc", "palitos", "crash"):
            cands = by_role.get(role, [])
            dur_ok = [e for e in cands if 0.01 <= (e.get("durationSeconds") or 0) <= 3.5]
            # Subconjunto uniformemente espaciado (variedad real, no solo los primeros)
            if len(dur_ok) > 28:
                idxs = sorted(set(int(i * (len(dur_ok) - 1) / 27) for i in range(28)))
                dur_ok = [dur_ok[i] for i in idxs]
            best, best_sc, best_f = None, -1.0, None
            for e in dur_ok:
                f = audio_features(e["path"])
                sc = score_candidate(role, f)
                if sc > best_sc:
                    best, best_sc, best_f = e, sc, f
            if best is not None and best_sc > 0.45:
                chosen[role] = best["path"]
                report["sampleChoices"][role] = {
                    "path": best["path"], "score": round(best_sc, 3),
                    "features": {k: round(v, 3) for k, v in (best_f or {}).items()},
                    "candidatesTried": min(len(dur_ok), 28)}
                print(f"[productor] {role}: {pathlib.Path(best['path']).name} score={best_sc:.2f} "
                      f"dur={best_f['duration']:.2f}s low={best_f['lowRatio']:.2f} cent={best_f['centroid']:.0f}Hz")
            else:
                print(f"[productor] {role}: sin candidato claro (mejor={best_sc:.2f}) -> drum-machine nativa")

        # ---- Proyecto y pistas
        m.call("transport.set_tempo", {"bpm": args.bpm}, actor="productor")
        role_track = {}
        track_names = {"kick": "Kick", "snare": "Snare", "clap": "Clap", "chat": "CHat",
                       "ohat": "OHat", "shaker": "Shaker", "perc": "Perc", "palitos": "Palitos",
                       "crash": "Crash", "bass": "Bass", "chords": "Chords", "lead": "Lead"}
        gains = {"kick": 0.0, "snare": -1.0, "clap": -3.0, "chat": -8.0, "ohat": -10.0,
                 "shaker": -12.0, "perc": -9.0, "palitos": -11.0, "crash": -8.0,
                 "bass": -2.0, "chords": -9.0, "lead": -4.0}
        clips = {}
        gm_pitch = {"kick": 36, "snare": 38, "clap": 39, "chat": 42, "ohat": 46,
                    "shaker": 44, "perc": 50, "palitos": 52, "crash": 49}
        native_fallback = {"kick": "dawai.drum-machine", "snare": "dawai.drum-machine"}
        for role, tname in track_names.items():
            t = m.call("track.create", {"kind": "midi", "name": tname}, actor="productor")
            tid = t["id"]
            if role in chosen:
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.sampler",
                                                 "sourcePath": chosen[role]}, actor="productor")
            elif role == "bass":
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.sub-bass"}, actor="productor")
            elif role == "chords":
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.poly-synth"}, actor="productor")
            elif role == "lead":
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.mono-synth"}, actor="productor")
            elif role in native_fallback:
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": native_fallback[role]}, actor="productor")
            else:
                m.call("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.drum-machine"}, actor="productor")
            m.call("mixer.set_gain_db", {"trackId": tid, "gainDb": gains[role]}, actor="mezclador")
            role_track[role] = tid

        state = {"variant": "clasico", "mix": ["clasico", "bote", "oscuro", "tresillo"],
                 "hat_density": 1.0, "bass_mode": "staccato", "master_db": 0.0}

        def write_patterns():
            notes, total_bars = build_arrangement(args.seed, state["variant"], state["mix"],
                                                  state["hat_density"], state["bass_mode"])
            total = total_bars * PBAR
            for role, tid in role_track.items():
                if role not in clips:
                    c = m.call("midi.create_clip", {"trackId": tid, "startTick": 0,
                                                    "lengthTicks": total}, actor="compositor")
                    clips[role] = c["id"]
                    if role in ("chat", "shaker"):
                        pass
                else:
                    m.call("midi.clear_clip", {"trackId": tid, "clipId": clips[role]},
                           actor="compositor")
                # permission confirm via _confirm handled by call? clear_clip destructive:
                for (tick, pitch, dur, vel) in notes.get(role, []):
                    pp = pitch
                    if role in gm_pitch and role in chosen:
                        pp = 60  # sampler: pitch 60 = raíz
                    elif role in gm_pitch:
                        pp = gm_pitch[role]
                    if tick + dur > total:
                        dur = total - tick
                    if dur <= 0:
                        continue
                    m.call("midi.add_note", {"trackId": tid, "clipId": clips[role], "pitch": pp,
                                             "startTick": tick, "lengthTicks": dur,
                                             "velocity": vel}, actor="compositor")
            return total_bars

        # clear_clip es destructive: el cliente MCP de este ejemplo no manda _confirm,
        # asi que el primer write crea clips y las correcciones usan borrado por lote seguro
        # solo si el servidor lo permite; si no, se recrea el proyecto (ver bucle abajo).

        bars = write_patterns()
        m.call("effects.add", {"trackId": role_track["chords"], "kind": "chorus"}, actor="mezclador")
        m.call("effects.add", {"trackId": role_track["lead"], "kind": "compressor"}, actor="mezclador")

        # ---- Bucle de produccion: render -> evaluar -> corregir
        total_ticks = bars * PBAR
        for it in range(args.iterations + 1):
            ev = m.call("music.evaluate", {}, actor="analista")
            code_iter = {"iteration": it, "issues": ev.get("issues", []),
                         "highIssueCount": ev.get("highIssueCount", 0)}
            prev = out / f"previa_{it}.wav"
            r = m.call("render.offline", {"outputPath": str(prev), "endTick": total_ticks}, actor="mastering")
            peak = r["stats"]["peak"]
            code_iter["peak"] = peak
            fixes = []
            issue_codes = {i["code"] for i in ev.get("issues", [])}
            if peak is not None and peak > 1.4:
                state["master_db"] -= 3.0
                m.call("mixer.set_master_gain", {"gainDb": state["master_db"]}, actor="mastering")
                fixes.append(f"peak {peak:.2f} > 1.4: master {state['master_db']:.1f} dB")
            elif "CLIPPING_RISK" in issue_codes and it < args.iterations:
                state["master_db"] -= 2.0
                m.call("mixer.set_master_gain", {"gainDb": state["master_db"]}, actor="mastering")
                fixes.append(f"CLIPPING_RISK (peak {peak}): master {state['master_db']:.1f} dB")
            if "REPETITION_EXCESSIVE" in issue_codes and it < args.iterations:
                # Rotar mezcla de variantes y semilla: reescribir drums
                state["mix"] = state["mix"][1:] + state["mix"][:1]
                state["variant"] = state["mix"][0]
                fixes.append(f"repeticion excesiva: nueva mezcla de variantes {state['mix']}")
            if "DENSITY_HIGH" in issue_codes and it < args.iterations:
                state["hat_density"] = max(0.3, state["hat_density"] * 0.6)
                fixes.append(f"densidad alta: hat_density -> {state['hat_density']:.2f}")
            if "KICK_BASS_OVERLAP" in issue_codes and it < args.iterations:
                state["bass_mode"] = "offset"
                fixes.append("solape kick-bajo: bajo desplazado +120 ticks y corto")
            code_iter["fixes"] = fixes
            report["iterations"].append(code_iter)
            print(f"[analista] iter {it}: issues={[i['code'] for i in ev.get('issues', [])]} peak={peak}")
            if fixes and it < args.iterations:
                # Reescribir solo lo afectado recreando patrones (clear_clip con confirmacion)
                notes, _tb = build_arrangement(args.seed + it + 1, state["variant"], state["mix"],
                                               state["hat_density"], state["bass_mode"])
                redo = []
                if any("repeticion" in f for f in fixes):
                    redo = ["kick", "snare", "clap", "chat", "ohat", "shaker", "perc", "palitos", "crash"]
                if any("densidad" in f for f in fixes):
                    redo = list(dict.fromkeys(redo + ["chat"]))
                if any("solape" in f for f in fixes):
                    redo = list(dict.fromkeys(redo + ["bass"]))
                for role in redo:
                    tid = role_track[role]
                    ok = m.call("midi.clear_clip", {"trackId": tid, "clipId": clips[role]},
                                actor="compositor", confirm=True)
                    for (tick, pitch, dur, vel) in notes.get(role, []):
                        pp = 60 if role in chosen else pitch
                        if tick + dur > total_ticks:
                            dur = total_ticks - tick
                        if dur <= 0:
                            continue
                        m.call("midi.add_note", {"trackId": tid, "clipId": clips[role], "pitch": pp,
                                                 "startTick": tick, "lengthTicks": dur,
                                                 "velocity": vel}, actor="compositor")
                continue
            break

        mast = m.call("render.master", {"outputPath": str(out / "reggaeton_clasico.wav"),
                                        "targetLufs": -14, "ceilingDbTp": -1.0,
                                        "bitDepth": "pcm16"}, actor="mastering")
        report["master"] = mast
        proj = out / "reggaeton_clasico.daw.json"
        m.call("project.save", {"path": str(proj)}, actor="productor")
        report["project"] = str(proj)
        report["wav"] = str(out / "reggaeton_clasico.wav")
        report["state"] = state
        (out / "evaluation_report.json").write_text(
            json.dumps(report, indent=2, ensure_ascii=False))
        print(f"[ok] master LUFS={mast.get('lufsAfter')} TP={mast.get('truePeakAfterDbTp')}")
        print(f"[ok] proyecto: {proj}")
        print(f"[ok] wav: {out / 'reggaeton_clasico.wav'}")
        return 0
    finally:
        m.close()


if __name__ == "__main__":
    sys.exit(main())
