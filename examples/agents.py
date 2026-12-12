#!/usr/bin/env python3
"""Agentes especializados (Fase 8) usando SOLO la API pública del DAW.

No acceden a estructuras internas: hablan JSONL con `daw.exe serve`, igual
que cualquier agente externo. Salidas en examples/out/:
  - agente.daw.json   proyecto producido
  - mezcla.wav        render completo
  - stems/*.wav       stems por pista
  - informe.json      informe del agente de análisis/mezcla

Uso:  python examples/agents.py [--exe ruta/daw.exe]
"""
import argparse
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "examples" / "out"
PERMS = ["read", "edit", "delete", "export", "file"]


class DawClient:
    """Cliente JSONL para `daw serve --no-audio` (sin GUI ni coordenadas)."""

    def __init__(self, exe: pathlib.Path):
        self.proc = subprocess.Popen(
            [str(exe), "serve", "--no-audio"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, cwd=str(ROOT),
        )
        self.next_id = 0

    def call(self, command, params=None, confirm=False):
        self.next_id += 1
        env = {"id": self.next_id, "command": command, "params": params or {},
               "permissions": PERMS, "confirm": confirm}
        self.proc.stdin.write(json.dumps(env) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"sin respuesta de {command}: proceso terminado")
        resp = json.loads(line)
        if not resp.get("ok"):
            raise RuntimeError(f"{command} falló: {resp.get('error')}")
        return resp["result"]

    def close(self):
        try:
            self.proc.stdin.close()
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()


# ---------------------------------------------------------------- agentes
class ComposerAgent:
    """Crea la base musical: bajo + acordes en Am–F–C–G."""

    PROGRESSION = [(45, "Am"), (41, "F"), (48, "C"), (43, "G")]  # raíz MIDI

    def compose(self, daw: DawClient):
        bass = daw.call("track.create", {"kind": "midi", "name": "Bajo"})
        chords = daw.call("track.create", {"kind": "midi", "name": "Acordes"})
        bass_clip = daw.call("midi.create_clip", {
            "trackId": bass["id"], "name": "Bajo 4 compases", "lengthTicks": 7680})
        chord_clip = daw.call("midi.create_clip", {
            "trackId": chords["id"], "name": "Acordes 4 compases", "lengthTicks": 7680})
        for bar, (root, _name) in enumerate(self.PROGRESSION):
            daw.call("midi.add_note", {
                "trackId": bass["id"], "clipId": bass_clip["id"], "pitch": root,
                "startTick": bar * 1920, "lengthTicks": 960, "velocity": 115})
            daw.call("midi.add_note", {
                "trackId": bass["id"], "clipId": bass_clip["id"], "pitch": root,
                "startTick": bar * 1920 + 960, "lengthTicks": 960, "velocity": 100})
            for third in (0, 4, 7):
                daw.call("midi.add_note", {
                    "trackId": chords["id"], "clipId": chord_clip["id"],
                    "pitch": root + 24 + third,
                    "startTick": bar * 1920, "lengthTicks": 1800, "velocity": 80})
        daw.call("instrument.set_synth", {"trackId": bass["id"], "preset": "saw"})
        daw.call("mixer.set_gain_db", {"trackId": bass["id"], "gainDb": -4})
        daw.call("mixer.set_gain_db", {"trackId": chords["id"], "gainDb": -9})
        return {"bassTrackId": bass["id"], "chordsTrackId": chords["id"],
                "bassClipId": bass_clip["id"], "chordClipId": chord_clip["id"]}


class ProducerAgent:
    """Organiza la canción: estructura, duplicados, automatización de intro."""

    def produce(self, daw: DawClient, ids):
        daw.call("marker.create", {"name": "Intro", "tick": 0})
        daw.call("marker.create", {"name": "Estrofa", "tick": 7680})
        daw.call("region.create", {"name": "Intro (4 compases)", "startTick": 0, "endTick": 7680})
        daw.call("region.create", {"name": "Estrofa (4 compases)", "startTick": 7680, "endTick": 15360})
        # La estrofa repite los clips de la intro (mismo material, otra posición).
        daw.call("clip.duplicate", {
            "trackId": ids["bassTrackId"], "clipId": ids["bassClipId"],
            "kind": "midi", "newStartTick": 7680})
        daw.call("clip.duplicate", {
            "trackId": ids["chordsTrackId"], "clipId": ids["chordClipId"],
            "kind": "midi", "newStartTick": 7680})
        # Fade-in de acordes en la intro: -18 dB en tick 0 -> -6 dB en 7680.
        lane = daw.call("automation.create", {"trackId": ids["chordsTrackId"], "target": "gainDb"})
        daw.call("automation.add_point", {"laneId": lane["id"], "tick": 0, "value": -18})
        daw.call("automation.add_point", {"laneId": lane["id"], "tick": 7680, "value": -6})
        return {"structure": ["Intro", "Estrofa"]}


class MixerAgent:
    """Escucha stems, corrige desequilibrios de nivel y devuelve medidas."""

    TARGET_PEAK = 0.5

    def mix(self, daw: DawClient, stems_dir: pathlib.Path):
        result = daw.call("render.stems", {"directory": str(stems_dir)})
        report = []
        for entry in result["files"]:
            analysis = daw.call("analysis.wav", {"path": entry["path"]})
            peak = analysis["peak"]
            adjustment = 0.0
            if peak > 0:
                adjustment = round(max(-12.0, min(12.0, 20.0 * __import__("math").log10(self.TARGET_PEAK / peak))), 2)
                if abs(adjustment) >= 0.5:
                    ch = daw.call("mixer.get_channel", {"trackId": entry["trackId"]})
                    daw.call("mixer.set_gain_db", {
                        "trackId": entry["trackId"],
                        "gainDb": round(ch["gainDb"] + adjustment, 2)})
            report.append({"trackId": entry["trackId"], "path": entry["path"],
                           "peak": peak, "dominantFrequencyHz": analysis["dominantFrequencyHz"],
                           "adjustmentDb": adjustment})
        return report


class AnalystAgent:
    """Informe objetivo del proyecto y del render final."""

    def analyze(self, daw: DawClient, mix_path: pathlib.Path):
        summary = daw.call("analysis.project_summary", {})
        stats = daw.call("analysis.render_stats", {}) if False else None
        wav = daw.call("analysis.wav", {"path": str(mix_path)})
        return {"summary": summary, "mix": wav}


def main():
    parser = argparse.ArgumentParser(description="Agentes especializados del AI-Native DAW")
    parser.add_argument("--exe", default=str(ROOT / "build" / "daw.exe"))
    args = parser.parse_args()
    exe = pathlib.Path(args.exe)
    if not exe.exists():
        print(f"No existe {exe}. Compila primero: .\\scripts\\build.ps1", file=sys.stderr)
        return 2
    OUT.mkdir(parents=True, exist_ok=True)
    daw = DawClient(exe)
    try:
        ids = ComposerAgent().compose(daw)
        ProducerAgent().produce(daw, ids)
        mix_report = MixerAgent().mix(daw, OUT / "stems")
        project_path = OUT / "agente.daw.json"
        daw.call("project.save", {"path": str(project_path)})
        daw.call("transport.set_tempo", {"bpm": 120})
        mix_path = OUT / "mezcla.wav"
        render = daw.call("render.offline", {"outputPath": str(mix_path)})
        analysis = AnalystAgent().analyze(daw, mix_path)
        informe = {
            "ids": ids,
            "mixReport": mix_report,
            "renderStats": render["stats"],
            "projectSummary": analysis["summary"],
            "mixAnalysis": analysis["mix"],
            "projectPath": str(project_path),
            "mixPath": str(mix_path),
        }
        (OUT / "informe.json").write_text(json.dumps(informe, indent=2, ensure_ascii=False))
        peak = render["stats"]["peak"]
        print(f"OK proyecto={project_path.name} mezcla={mix_path.name} peak={peak:.3f} "
              f"notas={analysis['summary']['noteCount']} pistas={analysis['summary']['trackCount']}")
        if peak <= 0.05:
            print("FALLO: la mezcla no contiene señal real", file=sys.stderr)
            return 1
        return 0
    finally:
        daw.close()


if __name__ == "__main__":
    sys.exit(main())
