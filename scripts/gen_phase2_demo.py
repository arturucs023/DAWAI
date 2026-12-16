#!/usr/bin/env python3
"""Genera el proyecto de demostracion de la Fase 2 (datos reales via dispatcher).

Uso: python scripts/gen_phase2_demo.py [salida] [--exe build/qt-release/Release/daw.exe]
El JSON resultante es un proyecto .daw.json valido creado exclusivamente con
comandos del Dispatcher (daw serve --no-audio). Se usa como fixture para las
capturas del shell de validacion y pruebas manuales; no contiene estado falso.
"""
from __future__ import annotations

import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


class Serve:
    def __init__(self, exe: pathlib.Path):
        self.p = subprocess.Popen(
            [str(exe), "serve", "--no-audio"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT),
        )

    def call(self, command: str, params: dict | None = None):
        env = {
            "command": command,
            "params": params or {},
            "permissions": ["read", "edit", "file", "export", "delete"],
            "confirm": True,
        }
        assert self.p.stdin and self.p.stdout
        self.p.stdin.write(json.dumps(env) + "\n")
        self.p.stdin.flush()
        reply = json.loads(self.p.stdout.readline())
        if not reply.get("ok"):
            raise RuntimeError(f"{command} fallo: {reply.get('error')}")
        return reply["result"]

    def close(self):
        if self.p.stdin:
            self.p.stdin.close()
        self.p.wait(timeout=10)


def main() -> int:
    args = [a for a in sys.argv[1:]]
    exe = None
    if "--exe" in args:
        i = args.index("--exe")
        exe = pathlib.Path(args[i + 1])
        del args[i:i + 2]
    out = pathlib.Path(args[0]) if args else ROOT / "tests" / "fixtures" / "phase2_demo.daw.json"
    out = out if out.is_absolute() else ROOT / out
    out.parent.mkdir(parents=True, exist_ok=True)
    if exe is None:
        for cand in (ROOT / "build" / "qt-release" / "Release" / "daw.exe",
                     ROOT / "build" / "core-release" / "Release" / "daw.exe"):
            if cand.exists():
                exe = cand
                break
    if exe is None or not exe.exists():
        print("daw.exe no encontrado; compila primero o pasa --exe", file=sys.stderr)
        return 2
    if out.exists():
        out.unlink()

    s = Serve(exe)
    try:
        s.call("project.create", {"name": "Demo Fase 2", "tempoBpm": 128})

        def track(name: str, kind: str = "midi") -> int:
            return int(s.call("track.create", {"kind": kind, "name": name})["id"])

        def clip(tid: int, name: str, start: int, length: int) -> int:
            return int(s.call("midi.create_clip", {"trackId": tid, "name": name,
                                                    "startTick": start, "lengthTicks": length})["id"])

        def note(tid: int, cid: int, pitch: int, start: int, length: int, vel: int):
            s.call("midi.add_note", {"trackId": tid, "clipId": cid, "pitch": pitch,
                                     "startTick": start, "lengthTicks": length, "velocity": vel})

        # 1) Bateria: kick/snare/hats en 2 compases (8 pasos por compas de 480 ticks)
        tid = track("Bateria")
        cid = clip(tid, "Beat principal", 0, 7680)
        for bar in range(2):
            base = bar * 3840
            for i in range(4):
                note(tid, cid, 36, base + i * 960, 240, 112 if i == 0 else 104)  # kick
                note(tid, cid, 38, base + i * 960 + 480, 240, 100)               # snare
            for i in range(16):
                note(tid, cid, 42, base + i * 240, 120, 72 if i % 2 == 0 else 64)  # hats

        # 2) Percusion: clave / congas
        tid = track("Percusion")
        cid = clip(tid, "Clave", 0, 3840)
        for i, (pitch, vel) in enumerate([(75, 98), (76, 86), (75, 92), (76, 88), (75, 100), (76, 84)]):
            note(tid, cid, pitch, 240 + i * 600, 180, vel)

        # 3) Bajo: fundamentales y quintas
        tid = track("Bajo")
        cid = clip(tid, "Bajo 01", 0, 7680)
        bass_line = [(33, 0), (33, 960), (36, 1440), (33, 1920), (33, 2880), (31, 3360),
                     (33, 3840), (33, 4800), (36, 5280), (38, 5760), (36, 6240), (33, 6720)]
        for pitch, start in bass_line:
            note(tid, cid, pitch, start, 720, 108 if start % 1920 == 0 else 96)

        # 4) Armonia: acordes en corcheas largas
        tid = track("Armonia")
        cid = clip(tid, "Acordes", 0, 7680)
        chords = [(57, 60, 64), (60, 64, 67), (64, 67, 71), (55, 59, 62)] * 2
        for i, chord in enumerate(chords):
            for pitch in chord:
                note(tid, cid, pitch, i * 960, 840, 86)

        # 5) Melodia: motivo de 1 compas repetido con variacion
        tid = track("Melodia")
        cid = clip(tid, "Lead", 0, 7680)
        motif = [(76, 0, 360, 96), (79, 480, 240, 90), (81, 720, 360, 102), (79, 1200, 240, 88),
                 (76, 1440, 360, 92), (74, 1920, 480, 98), (76, 2400, 360, 90), (72, 2880, 720, 94)]
        for bar in range(2):
            for pitch, start, length, vel in motif:
                note(tid, cid, pitch, bar * 3840 + start, length, vel - (bar * 2))

        # 6) Voz guia: notas largas
        tid = track("Voz guia")
        cid = clip(tid, "Voz", 0, 3840)
        for pitch, start, length in [(69, 480, 1200), (71, 1920, 720), (72, 2880, 840)]:
            note(tid, cid, pitch, start, length, 84)

        s.call("transport.set_position", {"tick": 1920})
        result = s.call("project.save", {"path": str(out), "pretty": True})
        print("fixture:", out, "bytes:", out.stat().st_size, "saved:", result.get("bytes"))
    finally:
        s.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
