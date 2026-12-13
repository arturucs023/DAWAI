#!/usr/bin/env python3
"""Agente externo que produce una canción SOLO mediante MCP (Fase 4).

Roles: Compositor -> Productor -> Diseño de sonido -> Mezcla.
Sin GUI, sin API JSONL, sin permisos delete: todo por tools/call de MCP.
Uso:  python examples/mcp_agent.py [--exe ruta/daw.exe] [--out carpeta]
"""
import argparse
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


class McpClient:
    """Cliente MCP mínimo por stdio (initialize/tools/call + notificaciones)."""

    def __init__(self, exe, allow="read,edit,export,file"):
        self.proc = subprocess.Popen([str(exe), "mcp", "--no-audio", "--allow", allow],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
        self.next_id = 0
        self.notifications = []
        self._send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                  "clientInfo": {"name": "dawai-agent", "version": "1.0"}})
        self._notify("notifications/initialized", {})

    def _write(self, obj):
        self.proc.stdin.write(json.dumps(obj) + "\n")
        self.proc.stdin.flush()

    def _notify(self, method, params):
        self._write({"jsonrpc": "2.0", "method": method, "params": params})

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
                self.notifications.append(msg)  # notification interleaved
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
            text = ""
            for c in result.get("content", []):
                text += c.get("text", "")
            raise RuntimeError(f"tool {tool} fallo: {text}")
        return result.get("structuredContent") or self._text_result(result)

    def _text_result(self, result):
        for c in result.get("content", []):
            if c.get("type") == "text":
                try:
                    return json.loads(c["text"])
                except Exception:
                    return {"text": c["text"]}
        return {}

    def close(self):
        try:
            self.proc.stdin.close()
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()


# ------------------------------------------------------------------ roles
class Composer:
    def __init__(self, mcp): self.mcp = mcp
    def compose(self):
        m = self.mcp
        bass = m.call("track.create", {"kind": "midi", "name": "Bajo"}, actor="compositor")
        chords = m.call("track.create", {"kind": "midi", "name": "Acordes"}, actor="compositor")
        bc = m.call("midi.create_clip", {"trackId": bass["id"], "lengthTicks": 7680}, actor="compositor")
        cc = m.call("midi.create_clip", {"trackId": chords["id"], "lengthTicks": 7680}, actor="compositor")
        for bar, root in enumerate([45, 41, 48, 43]):
            m.call("midi.add_note", {"trackId": bass["id"], "clipId": bc["id"], "pitch": root,
                                     "startTick": bar * 1920, "lengthTicks": 960, "velocity": 115}, actor="compositor")
            for third in (0, 4, 7):
                m.call("midi.add_note", {"trackId": chords["id"], "clipId": cc["id"], "pitch": root + 24 + third,
                                         "startTick": bar * 1920, "lengthTicks": 1800, "velocity": 80}, actor="compositor")
        return bass["id"], chords["id"], bc["id"], cc["id"]


class SoundDesigner:
    def __init__(self, mcp): self.mcp = mcp
    def design(self, bass_id, chords_id):
        m = self.mcp
        m.call("instrument.set_synth", {"trackId": bass_id, "preset": "saw"}, actor="diseno-sonido")
        eq = m.call("effects.add", {"trackId": bass_id, "kind": "eq"}, actor="diseno-sonido")
        m.call("effects.update", {"trackId": bass_id, "effectId": eq["id"],
                                  "params": {"f1": 80, "g1": 3}}, actor="diseno-sonido")
        comp = m.call("effects.add", {"trackId": chords_id, "kind": "compressor"}, actor="diseno-sonido")
        m.call("effects.update", {"trackId": chords_id, "effectId": comp["id"],
                                  "params": {"thresholdDb": -20, "ratio": 3, "makeupDb": 2}}, actor="diseno-sonido")


class Producer:
    def __init__(self, mcp): self.mcp = mcp
    def produce(self, bass_id, chords_id, bass_clip, chord_clip):
        m = self.mcp
        m.call("marker.create", {"name": "Intro", "tick": 0}, actor="productor")
        m.call("region.create", {"name": "Intro", "startTick": 0, "endTick": 7680}, actor="productor")
        m.call("clip.duplicate", {"trackId": bass_id, "clipId": bass_clip, "kind": "midi",
                                  "newStartTick": 7680}, actor="productor")
        m.call("clip.duplicate", {"trackId": chords_id, "clipId": chord_clip, "kind": "midi",
                                  "newStartTick": 7680}, actor="productor")
        lane = m.call("automation.create", {"trackId": chords_id, "target": "gainDb"}, actor="productor")
        m.call("automation.add_point", {"laneId": lane["id"], "tick": 0, "value": -18}, actor="productor")
        m.call("automation.add_point", {"laneId": lane["id"], "tick": 7680, "value": -6}, actor="productor")


class Mixer:
    def __init__(self, mcp): self.mcp = mcp
    def mix(self, bass_id, chords_id):
        m = self.mcp
        m.call("mixer.set_gain_db", {"trackId": bass_id, "gainDb": -4}, actor="mezcla")
        m.call("mixer.set_gain_db", {"trackId": chords_id, "gainDb": -10}, actor="mezcla")
        m.call("mixer.set_pan", {"trackId": chords_id, "pan": 0.2}, actor="mezcla")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build" / "daw.exe"))
    ap.add_argument("--out", default=str(ROOT / "examples" / "out-mcp"))
    args = ap.parse_args()
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    mcp = McpClient(pathlib.Path(args.exe))
    try:
        tools = mcp._send("tools/list", {})["tools"]
        print(f"MCP tools disponibles: {len(tools)}")
        bass_id, chords_id, bc, cc = Composer(mcp).compose()
        SoundDesigner(mcp).design(bass_id, chords_id)
        Producer(mcp).produce(bass_id, chords_id, bc, cc)
        Mixer(mcp).mix(bass_id, chords_id)
        proj = out / "cancion-mcp.daw.json"
        mcp.call("project.save", {"path": str(proj), "pretty": True}, actor="productor")
        wav = out / "cancion-mcp.wav"
        render = mcp.call("render.offline", {"outputPath": str(wav), "bitDepth": "pcm16"}, actor="mezcla")
        summary = mcp.call("analysis.project_summary", {}, actor="analista")
        analysis = mcp.call("analysis.wav", {"path": str(wav)}, actor="analista")
        peak = render["stats"]["peak"]
        report = {"tools": len(tools), "peak": peak, "summary": summary,
                  "integratedLufs": analysis.get("loudnessIntegratedLufs"),
                  "notifications": len(mcp.notifications),
                  "project": str(proj), "wav": str(wav)}
        (out / "informe-mcp.json").write_text(json.dumps(report, indent=2, ensure_ascii=False))
        print(f"OK cancion MCP peak={peak:.3f} notas={summary['noteCount']} LUFS={analysis.get('loudnessIntegratedLufs')}")
        return 0 if peak > 0.05 else 1
    finally:
        mcp.close()


if __name__ == "__main__":
    raise SystemExit(main())
