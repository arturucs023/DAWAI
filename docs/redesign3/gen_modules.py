#!/usr/bin/env python3
"""Proyecto de validacion de modulos (Piano Roll/Mixer/Rack) via daw serve.
Reutiliza build/validation/loop_tono.wav si existe."""
import json, pathlib, subprocess, sys

ROOT = pathlib.Path.cwd()
VAL = ROOT / "build" / "validation"
VAL.mkdir(parents=True, exist_ok=True)
wavpath = VAL / "loop_tono.wav"
if not wavpath.exists():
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

def tracks():
    r = call("track.list")
    return r["tracks"] if isinstance(r, dict) and "tracks" in r else r

def track(kind, name, gain=None, pan=None):
    t = call("track.create", {"kind": kind, "name": name})
    if gain is not None: call("mixer.set_gain_db", {"trackId": t["id"], "gainDb": gain})
    if pan is not None: call("mixer.set_pan", {"trackId": t["id"], "pan": pan})
    return t["id"]

def clip(tid, start, length):
    return call("midi.create_clip", {"trackId": tid, "startTick": start, "lengthTicks": length})["id"]

def note(tid, cid, pitch, start, length, vel=100):
    call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": pitch,
                           "startTick": start, "lengthTicks": length, "velocity": vel})

call("transport.set_tempo", {"bpm": 122})

lead = track("midi", "Lead", -3.0, -0.2)
call("instrument.set_synth", {"trackId": lead, "preset": "saw"})
c1 = clip(lead, 0, 7680)
for pitch, start, vel in [(69, 100, 110), (72, 500, 95), (76, 960, 115), (79, 1920, 105),
                          (81, 2880, 120), (79, 3840, 100), (76, 4800, 95), (72, 5760, 90)]:
    note(lead, c1, pitch, start, 700, vel)
call("effects.add", {"trackId": lead, "kind": "eq"})
call("effects.add", {"trackId": lead, "kind": "compressor"})

pad = track("midi", "Pad", -6.0, 0.3)
call("instrument.set_synth", {"trackId": pad, "preset": "sine"})
cp = clip(pad, 0, 15360)
for base, chord in [(0, (57, 60, 64, 67)), (7680, (55, 59, 62, 65))]:
    for pitch in chord:
        note(pad, cp, pitch, base, 3400, 70)
call("effects.add", {"trackId": pad, "kind": "delay"})

bajo = track("midi", "Bajo", -2.0, 0.0)
cb = clip(bajo, 0, 15360)
for bar in range(4):
    for i, pitch in enumerate([45, 45, 57, 45, 43, 43, 55, 43]):
        note(bajo, cb, pitch, bar * 3840 + i * 480, 380, 105 if i % 2 == 0 else 85)

arp = track("midi", "Arpegio", -9.0, 0.2)
call("instrument.set_synth", {"trackId": arp, "preset": "square"})
ca = clip(arp, 0, 7680)
for i in range(32):
    note(arp, ca, [69, 72, 76, 79, 76, 72][i % 6], i * 240, 180, 100 if i % 4 == 0 else 65)

drums = track("midi", "Bateria", -1.0, 0.0)
cd = clip(drums, 0, 15360)
for bar in range(4):
    b0 = bar * 3840
    for beat in range(4):
        note(drums, cd, 36, b0 + beat * 960, 120, 115)
    note(drums, cd, 38, b0 + 1920, 120, 100)
    note(drums, cd, 38, b0 + 2880, 120, 100)
    note(drums, cd, 42, b0 + 480, 60, 60)
    note(drums, cd, 42, b0 + 3360, 60, 60)

audio = track("audio", "Loop", -4.0, 0.1)
ac = call("audio.create_clip", {"trackId": audio, "sourcePath": str(wavpath),
                                "startTick": 3840, "lengthTicks": 7680})
print("audio clip:", ac["id"], ac["lengthTicks"])

bus = track("bus", "Reverb", -2.0, 0.0)
call("effects.add", {"trackId": bus, "kind": "eq"})
call("mixer.create_send", {"trackId": lead, "busTrackId": bus, "gainDb": -12})
call("mixer.create_send", {"trackId": pad, "busTrackId": bus, "gainDb": -18})
call("mixer.set_master_gain", {"gainDb": -4})
call("marker.create", {"name": "Estribillo", "tick": 7680})

proj = str(VAL / "modulos.daw.json")
call("project.save", {"path": proj})
r = call("render.offline", {"outputPath": str(VAL / "modulos_mezcla.wav")})
print("proyecto:", proj, "| render peak:", r["stats"]["peak"])
p.stdin.close(); p.wait(timeout=10)
print("OK")
