#!/usr/bin/env python3
"""Genera build/validation/fase6.daw.json ejercitando la Fase 6 via daw serve:
instrumentos nativos, composicion generativa, efectos nativos y sampler.
Requiere build/validation/loop_tono.wav (build/gen_validation.py)."""
import json, pathlib, subprocess, sys

ROOT = pathlib.Path.cwd()
VAL = ROOT / "build" / "validation"
VAL.mkdir(parents=True, exist_ok=True)
loop = VAL / "loop_tono.wav"
if not loop.exists():
    sys.exit("falta loop_tono.wav: ejecuta antes build/gen_validation.py")

p = subprocess.Popen([str(ROOT / "build" / "daw.exe"), "serve", "--no-audio"],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))

def call(cmd, params=None, confirm=False):
    env = {"command": cmd, "params": params or {},
           "permissions": ["read", "edit", "file", "delete", "export"]}
    if confirm:
        env["confirm"] = True
    p.stdin.write(json.dumps(env) + "\n"); p.stdin.flush()
    r = json.loads(p.stdout.readline())
    if not r.get("ok"):
        raise SystemExit(f"FALLO {cmd}: {r.get('error')}")
    return r["result"]

def track(kind, name, gain=None, pan=None):
    t = call("track.create", {"kind": kind, "name": name})
    if gain is not None: call("mixer.set_gain_db", {"trackId": t["id"], "gainDb": gain})
    if pan is not None: call("mixer.set_pan", {"trackId": t["id"], "pan": pan})
    return t["id"]

def clip(tid, start, length):
    return call("midi.create_clip", {"trackId": tid, "startTick": start, "lengthTicks": length})["id"]

call("transport.set_tempo", {"bpm": 120})

# Pad: poly-synth nativo + acordes generados + reverb/chorus nativos
pad = track("midi", "Pad", -6.0, 0.25)
call("instrument.set_native", {"trackId": pad, "instrumentId": "dawai.poly-synth"})
cpad = clip(pad, 0, 15360)
call("midi.generate_chords", {"trackId": pad, "clipId": cpad,
                              "progression": ["C", "Am", "F", "G"],
                              "ticksPerChord": 3840, "rootPitch": 48})
call("effects.add", {"trackId": pad, "kind": "reverb"})
call("effects.add", {"trackId": pad, "kind": "chorus"})

# Lead: melodia generativa en Do mayor
lead = track("midi", "Lead", -3.0, -0.15)
call("instrument.set_native", {"trackId": lead, "instrumentId": "dawai.poly-synth"})
clead = clip(lead, 0, 7680)
call("midi.generate_melody", {"trackId": lead, "clipId": clead, "key": "C",
                              "scale": "major", "seed": 7, "bars": 2})
det = call("midi.detect_key", {"trackId": lead, "clipId": clead})
print("detect_key lead:", det.get("key"), det.get("scale"))
call("effects.add", {"trackId": lead, "kind": "compressor"})

# Bajo: bass-synth + patron generado
bass = track("midi", "Bass", -2.0, 0.0)
call("instrument.set_native", {"trackId": bass, "instrumentId": "dawai.bass-synth"})
cbass = clip(bass, 0, 15360)
call("midi.generate_bass", {"trackId": bass, "clipId": cbass, "rootPitch": 41,
                            "pattern": "octave", "bars": 4})

# Bateria: drum-machine nativa + patron four-floor
drums = track("midi", "Drums", -1.0, 0.0)
call("instrument.set_native", {"trackId": drums, "instrumentId": "dawai.drum-machine"})
cdrums = clip(drums, 0, 15360)
call("midi.generate_drums", {"trackId": drums, "clipId": cdrums, "pattern": "four-floor", "bars": 4})

# Sampler: loop de audiovalidacion como instrumento
samp = track("midi", "SamplerLoop", -8.0, 0.4)
call("instrument.set_native", {"trackId": samp, "instrumentId": "dawai.sampler",
                               "sourcePath": str(loop)})
csamp = clip(samp, 0, 7680)
for start in (0, 3840):
    call("midi.add_note", {"trackId": samp, "clipId": csamp, "pitch": 60,
                           "startTick": start, "lengthTicks": 3600, "velocity": 80})

out = VAL / "fase6.daw.json"
call("project.save", {"path": str(out)}, confirm=True)
p.stdin.close(); p.wait(timeout=10)
print("OK proyecto generado:", out)
