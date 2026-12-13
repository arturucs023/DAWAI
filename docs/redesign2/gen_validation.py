import json, math, pathlib, struct, subprocess, sys, wave

root = pathlib.Path.cwd()
outdir = root / "build" / "validation"
outdir.mkdir(parents=True, exist_ok=True)

# --- WAV fuente: arpegio plucked (seno+armonico, decay) 4 s estereo ---
sr = 48000
dur = 4.0
notes_seq = [220.0, 261.63, 329.63, 440.0, 329.63, 261.63, 196.0, 246.94, 293.66, 392.0,
             293.66, 246.94, 174.61, 220.0, 261.63, 349.23]
step = 0.25
frames = []
for i in range(int(sr * dur)):
    t = i / sr
    idx = int(t / step) % len(notes_seq)
    lt = t - int(t / step) * step
    f = notes_seq[idx]
    env = math.exp(-lt * 6.0)
    s = (0.55 * math.sin(2 * math.pi * f * lt) + 0.25 * math.sin(4 * math.pi * f * lt)) * env
    s2 = (0.5 * math.sin(2 * math.pi * f * lt) + 0.2 * math.sin(4 * math.pi * f * lt)) * env
    frames.append(struct.pack("<hh", int(max(-1, min(1, s)) * 30000), int(max(-1, min(1, s2)) * 30000)))
wavpath = outdir / "loop_tono.wav"
with wave.open(str(wavpath), "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(sr)
    w.writeframes(b"".join(frames))
print("wav:", wavpath, wavpath.stat().st_size, "bytes")

p = subprocess.Popen([str(root / "build" / "daw.exe"), "serve", "--no-audio"],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(root))
def call(cmd, params=None):
    p.stdin.write(json.dumps({"command": cmd, "params": params or {},
                              "permissions": ["read", "edit", "file", "delete", "export"]}) + "\n")
    p.stdin.flush()
    r = json.loads(p.stdout.readline())
    if not r.get("ok"):
        print("FALLO", cmd, r.get("error"))
        raise SystemExit(1)
    return r["result"]

def track(kind, name, gain=None, pan=None):
    t = call("track.create", {"kind": kind, "name": name})
    if gain is not None:
        call("mixer.set_gain_db", {"trackId": t["id"], "gainDb": gain})
    if pan is not None:
        call("mixer.set_pan", {"trackId": t["id"], "pan": pan})
    return t["id"]

def clip(tid, start, length):
    return call("midi.create_clip", {"trackId": tid, "startTick": start, "lengthTicks": length})["id"]

def note(tid, cid, pitch, start, length, vel=100):
    call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": pitch,
                           "startTick": start, "lengthTicks": length, "velocity": vel})

# Lead: melodia 2 compases + variacion
lead = track("midi", "Lead", -3.0, -0.2)
c1 = clip(lead, 0, 7680)
for i, (pitch, vel) in enumerate([(69, 110), (72, 100), (76, 115), (79, 105), (81, 120), (79, 100), (76, 95), (72, 90)]):
    note(lead, c1, pitch, i * 960, 700, vel)
c2 = clip(lead, 7680, 7680)
for i, (pitch, vel) in enumerate([(74, 105), (76, 100), (79, 115), (81, 90), (84, 120), (81, 100), (79, 95), (76, 90)]):
    note(lead, c2, pitch, i * 960, 700, vel)

# Bajo: octavos
bajo = track("midi", "Bajo", -2.0, 0.0)
cb = clip(bajo, 0, 15360)
bass_seq = [45, 45, 57, 45, 43, 43, 55, 43]
for bar in range(4):
    for i in range(8):
        note(bajo, cb, bass_seq[i], bar * 3840 + i * 480, 380, 105 if i % 2 == 0 else 85)

# Pad: acordes largos
pad = track("midi", "Pad", -6.0, 0.3)
cp = clip(pad, 0, 15360)
for base, chord in [(0, (57, 60, 64, 67)), (7680, (55, 59, 62, 65))]:
    for pitch in chord:
        note(pad, cp, pitch, base, 3400, 70)

# Arpegio: semicorcheas
arp = track("midi", "Arpegio", -9.0, 0.2)
ca = clip(arp, 0, 7680)
arp_seq = [69, 72, 76, 79, 76, 72]
for i in range(32):
    note(arp, ca, arp_seq[i % len(arp_seq)], i * 240, 180, 100 if i % 4 == 0 else 65)

# Bateria midi: bombo/caja
drums = track("midi", "Bateria", -1.0, 0.0)
cd = clip(drums, 0, 7680)
for bar in range(2):
    b0 = bar * 3840
    for beat in range(4):
        note(drums, cd, 36, b0 + beat * 960, 120, 115)
    note(drums, cd, 38, b0 + 1920, 120, 100)
    note(drums, cd, 38, b0 + 3840 - 960, 120, 100)
    note(drums, cd, 42, b0 + 960, 60, 60)
    note(drums, cd, 42, b0 + 2880, 60, 60)

# Audio: loop desde el compas 2
audio = track("audio", "Loop", -4.0, 0.1)
ac = call("audio.create_clip", {"trackId": audio, "sourcePath": str(wavpath),
                                "startTick": 3840, "lengthTicks": 7680})
print("audio clip:", ac["id"], "lenTicks:", ac["lengthTicks"])

# Marcadores y automatizacion del Lead
call("marker.create", {"name": "Intro", "tick": 0})
call("marker.create", {"name": "Estribillo", "tick": 7680})
lane = call("automation.create", {"trackId": lead, "target": "gainDb"})
for tick, val in [(0, 0.0), (7680, -4.0), (15360, 0.0)]:
    call("automation.add_point", {"laneId": lane["id"], "tick": tick, "value": val})

proj = str(outdir / "proyecto.daw.json")
call("project.save", {"path": proj})
print("proyecto:", proj)
r = call("render.offline", {"outputPath": str(outdir / "mezcla.wav")})
print("render peak:", r["stats"]["peak"], "dur:", r["stats"]["durationSeconds"])
p.stdin.close()
p.wait(timeout=10)
print("OK")
