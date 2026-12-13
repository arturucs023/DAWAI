#!/usr/bin/env python3
"""AI Producer externo (Fase 6): produce una cancion completa SOLO por MCP.

Roles por fases con _actor: compositor -> mezclador -> mastering.
- Compositor: instrumentos.list + biblioteca (library.add/search/load_sample),
  acordes/melodia/bajo/bateria generativos y sampler con el loop encontrado.
- Mezclador: presets/params nativos, efectos nativos (reverb, chorus, compresor)
  y ganancias por pista.
- Mastering: render -> analisis -> ajuste (bucle) -> render.master (LUFS/techo)
  y exportacion WAV + MP3. Sin GUI en ningun momento.

Uso: python examples/ai_producer.py [--exe ruta/daw.exe] [--out carpeta]
"""
import argparse, json, os, pathlib, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


class McpClient:
    def __init__(self, exe, env_extra=None):
        env = dict(os.environ)
        if env_extra:
            env.update(env_extra)
        self.proc = subprocess.Popen(
            [str(exe), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT), env=env)
        self.next_id = 0
        self._send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                  "clientInfo": {"name": "dawai-ai-producer", "version": "1.0"}})
        self._write({"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})

    def _write(self, obj):
        self.proc.stdin.write(json.dumps(obj) + "\n")
        self.proc.stdin.flush()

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

    def call(self, tool, arguments=None, actor=None):
        params = {"name": tool, "arguments": arguments or {}}
        if actor:
            params["_actor"] = actor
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
        self.proc.stdin.close()
        self.proc.wait(timeout=10)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build" / "daw.exe"))
    ap.add_argument("--out", default=str(ROOT / "build" / "validation" / "ai_producer_out"))
    args = ap.parse_args()
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    val = ROOT / "build" / "validation"

    m = McpClient(pathlib.Path(args.exe),
                  env_extra={"DAWAI_LIBRARY_DB": str(out / "library-db.json")})
    try:
        # --- Fase compositor: catalogo + biblioteca ---
        catalog = m.call("instruments.list", actor="compositor")
        inst_list = catalog if isinstance(catalog, list) else catalog.get("instruments", [])
        ids = [i["id"] for i in inst_list]
        print(f"[compositor] instrumentos nativos: {ids}")
        m.call("library.add", {"path": str(val), "name": "AI Producer"}, actor="compositor")
        hits = m.call("library.search", {"query": "loop_tono"}, actor="compositor")
        loop_path = hits[0]["path"] if hits else None
        print(f"[compositor] loop encontrado: {loop_path}")

        m.call("transport.set_tempo", {"bpm": 122}, actor="compositor")

        def track(name, inst_id, gain, pan, preset=None, source=None):
            t = m.call("track.create", {"kind": "midi", "name": name}, actor="compositor")
            tid = t["id"]
            p = {"trackId": tid, "instrumentId": inst_id}
            if preset: p["preset"] = preset
            if source: p["sourcePath"] = source
            m.call("instrument.set_native", p, actor="compositor")
            m.call("mixer.set_gain_db", {"trackId": tid, "gainDb": gain}, actor="mezclador")
            m.call("mixer.set_pan", {"trackId": tid, "pan": pan}, actor="mezclador")
            return tid

        def clip(tid, length):
            return m.call("midi.create_clip", {"trackId": tid, "startTick": 0,
                                               "lengthTicks": length}, actor="compositor")["id"]

        # Pad de acordes (Am - F - C - G)
        pad = track("Pad", "dawai.poly-synth", -7.0, 0.3)
        cpad = clip(pad, 15360)
        m.call("midi.generate_chords", {"trackId": pad, "clipId": cpad,
                                        "progression": ["Am", "F", "C", "G"],
                                        "ticksPerChord": 3840, "rootPitch": 45}, actor="compositor")

        # Lead melodico
        lead = track("Lead", "dawai.mono-synth", -3.0, -0.15)
        clead = clip(lead, 7680)
        m.call("midi.generate_melody", {"trackId": lead, "clipId": clead, "key": "A",
                                        "scale": "minor", "seed": 42, "bars": 2}, actor="compositor")

        # Bajo y bateria
        bass = track("Bass", "dawai.bass-synth", -2.0, 0.0)
        cbass = clip(bass, 15360)
        m.call("midi.generate_bass", {"trackId": bass, "clipId": cbass, "rootPitch": 45,
                                      "pattern": "octave", "bars": 4}, actor="compositor")
        drums = track("Drums", "dawai.drum-machine", -1.0, 0.0)
        cdrums = clip(drums, 15360)
        m.call("midi.generate_drums", {"trackId": drums, "clipId": cdrums,
                                       "pattern": "basic", "bars": 4}, actor="compositor")

        # Sampler con el loop de la biblioteca (si es decodificable)
        if loop_path:
            samp = track("SamplerLoop", "dawai.sampler", -9.0, 0.4, source=loop_path)
            csamp = clip(samp, 7680)
            for st in (0, 3840):
                m.call("midi.add_note", {"trackId": samp, "clipId": csamp, "pitch": 60,
                                         "startTick": st, "lengthTicks": 3600,
                                         "velocity": 80}, actor="compositor")

        # --- Fase mezclador: efectos nativos y parametros ---
        for tid, kind in ((pad, "reverb"), (pad, "chorus"), (lead, "compressor"),
                          (drums, "tape")):
            m.call("effects.add", {"trackId": tid, "kind": kind}, actor="mezclador")

        # --- Fase mastering: render -> analizar -> ajustar -> master -> MP3 ---
        wav_tmp = out / "mezcla_previa.wav"
        r = m.call("render.offline", {"outputPath": str(wav_tmp)}, actor="mastering")
        peak = r["stats"]["peak"]
        print(f"[mastering] mezcla previa peak={peak:.3f}")
        if peak is not None and peak > 0.98:
            m.call("mixer.set_master_gain", {"gainDb": -3.0}, actor="mastering")
            r = m.call("render.offline", {"outputPath": str(wav_tmp)}, actor="mastering")
            print(f"[mastering] tras -3 dB de master peak={r['stats']['peak']:.3f}")
        ana = m.call("analysis.wav", {"path": str(wav_tmp)}, actor="mastering")
        if isinstance(ana, dict):
            print(f"[mastering] analisis: { {k: ana.get(k) for k in ('lufs', 'truePeakDbTp', 'durationSeconds') if k in ana} }")
        mast = m.call("render.master", {"outputPath": str(out / "cancion_master.wav"),
                                        "targetLufs": -14, "ceilingDbTp": -1}, actor="mastering")
        print(f"[mastering] LUFS {mast.get('lufsAfter')} (objetivo -14), "
              f"TP {mast.get('truePeakAfterDbTp')} dBTP")
        m.call("render.mp3", {"outputPath": str(out / "cancion_master.mp3"),
                              "bitrateKbps": 192}, actor="mastering")
        proj = out / "cancion.daw.json"
        m.call("project.save", {"path": str(proj)}, actor="mastering")
        print(f"[ok] proyecto: {proj}")
        print(f"[ok] WAV: {out / 'cancion_master.wav'}")
        print(f"[ok] MP3: {out / 'cancion_master.mp3'}")
        return 0
    finally:
        m.close()


if __name__ == "__main__":
    sys.exit(main())
