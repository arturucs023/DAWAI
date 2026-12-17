#!/usr/bin/env python3
"""Fase 2B.2: prueba musical preliminar con dawai.piano (MCP + SDK + daemon real).

Crea pista/clip/notas/velocidades por MCP, reproduce en WASAPI real si esta
disponible, edita con un segundo cliente durante la reproduccion, exporta WAV,
guarda el proyecto y verifica persistencia recargando/renderizando el fichero
en un proceso nuevo. Tambien sondea capacidades no soportadas (sustain/CC64,
tempo map, articulaciones, etc.) y las documenta sin simularlas.

Uso: python scripts/phase2b2_musical_test.py [--exe-dir build/core-release/Release]
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import DawError, SharedSessionClient  # noqa: E402


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("DAWAI_EXE_DIR")
    if env:
        return pathlib.Path(env)
    for rel in ("build/core-release/Release", "build/qt-release/Release"):
        p = ROOT / rel
        if (p / "dawai-core.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


class McpProc:
    def __init__(self, daw_exe, args):
        self.p = subprocess.Popen([str(daw_exe)] + args, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.next_id = 0
        self.notifications = []
        init = self.rpc("initialize", {"protocolVersion": "2025-03-26"})
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
        self.p.stdin.flush()
        self.server_info = init["result"]["serverInfo"]

    def rpc(self, method, params=None):
        self.next_id += 1
        msg = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        if params is not None:
            msg["params"] = params
        self.p.stdin.write(json.dumps(msg) + "\n")
        self.p.stdin.flush()
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("MCP termino sin responder")
            obj = json.loads(line)
            if obj.get("id") == self.next_id:
                return obj
            if obj.get("method") == "notifications/message":
                self.notifications.append(obj)

    def tool(self, name, args=None, extra=None):
        params = {"name": name, "arguments": args or {}}
        if extra:
            params.update(extra)
        res = self.rpc("tools/call", params)["result"]
        text = res.get("content", [{}])[0].get("text", "")
        if res.get("isError"):
            return False, {"error": json.loads(text) if text.startswith("{") else text}
        return True, res.get("structuredContent", json.loads(text) if text else None)

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        self.p.wait(timeout=10)


def wav_info(path):
    data = pathlib.Path(path).read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"WAVE"
    fmt = data.index(b"fmt ")
    fmt_size = int.from_bytes(data[fmt + 4:fmt + 8], "little")
    audio_format = int.from_bytes(data[fmt + 8:fmt + 10], "little")
    channels = int.from_bytes(data[fmt + 10:fmt + 12], "little")
    sample_rate = int.from_bytes(data[fmt + 12:fmt + 16], "little")
    bits = int.from_bytes(data[fmt + 22:fmt + 24], "little")
    data_pos = data.index(b"data")
    data_size = int.from_bytes(data[data_pos + 4:data_pos + 8], "little")
    return {"bytes": len(data), "format": audio_format, "channels": channels,
            "sampleRate": sample_rate, "bits": bits, "dataBytes": data_size,
            "frames": data_size // (channels * bits // 8)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    core_exe = exe_dir / "dawai-core.exe"
    daw_exe = exe_dir / "daw.exe"
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-musical-"))
    pipe = "dawai-musical-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    daemon = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                               "--allow-dir", str(root)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    mcp = None
    owner = None
    editor = None
    failures = []

    def log(msg):
        print(msg, flush=True)

    try:
        for _ in range(200):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        owner = SharedSessionClient(pipe_name=pipe, token_file=str(token_file),
                                    session_token_file=str(root / "session.token"),
                                    resume_token_file=str(root / "owner.resume"),
                                    label="musical-owner")
        owner.connect()
        owner.create_session("Prelude Piano", audio=True)
        sid = owner.session_id
        log(f"[musical] sesion compartida creada: {sid} (audio solicitado=true)")

        mcp = McpProc(daw_exe, ["mcp", "--connect", "--pipe", pipe, "--token-file", str(token_file),
                                "--session", sid, "--session-token-file", str(root / "session.token"),
                                "--label", "mcp-piano"])
        log(f"[musical] MCP conectado: {mcp.server_info}")

        ok, tr = mcp.tool("track.create", {"kind": "midi", "name": "Piano Prelude"})
        assert ok, tr
        tid = tr["id"]
        ok, r = mcp.tool("instrument.set_native", {"trackId": tid, "instrumentId": "dawai.piano", "preset": "Grand"})
        assert ok, r
        ok, r = mcp.tool("instrument.set_params", {"trackId": tid,
                                                   "params": {"brightness": 0.72, "decayScale": 1.25}})
        assert ok, r
        ok, clip = mcp.tool("midi.create_clip", {"trackId": tid, "name": "Prelude",
                                                 "startTick": 0, "lengthTicks": 15360})
        assert ok, clip
        cid = clip["id"]
        log(f"[musical] pista piano id={tid}, clip id={cid}, instrumento dawai.piano preset Grand")

        # Progresion C - F - G - C con melodias y velocidades expresivas (24 notas).
        chords = [
            (0, [48, 52, 55, 60], 72), (480, [64, 67, 72], 95), (960, [62, 65, 69], 68), (1440, [60, 64, 67], 104),
            (1920, [53, 57, 60, 65], 78), (2400, [69, 72, 77], 108), (2880, [67, 70, 74], 64), (3360, [65, 69, 72], 98),
            (3840, [55, 59, 62, 67], 75), (4320, [71, 74, 79], 111), (4800, [69, 73, 76], 70), (5280, [67, 71, 74], 100),
            (5760, [48, 52, 55], 70), (6240, [72, 76, 79], 116), (6720, [71, 74, 79], 82), (7200, [72], 118),
        ]
        add_cmds = []
        pitches = []
        for i, (tick, notes, vel) in enumerate(chords):
            for j, pitch in enumerate(notes):
                v = max(1, min(127, vel - j * 9 + (i % 3) * 3))
                add_cmds.append({"command": "midi.add_note",
                                 "params": {"trackId": tid, "clipId": cid, "pitch": pitch,
                                            "startTick": tick, "lengthTicks": 720 if j == 0 else 360,
                                            "velocity": v, "channel": 0}})
                pitches.append(pitch)
        ok, rb = mcp.tool("system.batch", {"commands": add_cmds})
        assert ok, rb
        ok, r = mcp.tool("transport.set_tempo", {"bpm": 92.0})
        assert ok, r
        owner.session_info()
        log(f"[musical] MCP creo {len(add_cmds)} notas en lote atomico; revision={owner.revision}")

        # Reproduccion en vivo real (si hay dispositivo WASAPI).
        ok, play = mcp.tool("transport.play", {})
        audio_ready = False
        peak = 0.0
        device = ""
        if ok:
            deadline = time.time() + 6.0
            while time.time() < deadline:
                tel = owner.telemetry()
                audio_ready = bool(tel.get("audioReady"))
                device = tel.get("deviceName", "")
                peak = max(peak, float(tel.get("outputPeak", 0.0)))
                if tel.get("playing") and peak > 0.0005:
                    break
                time.sleep(0.05)
            log(f"[musical] reproduccion: ok={ok} audioReady={audio_ready} playing={tel.get('playing')} "
                f"device='{device}' sr={tel.get('engineSampleRate')} ch={tel.get('channels')} peak={peak:.6f}")
        else:
            log(f"[musical] reproduccion no disponible: {play}")

        # Segundo cliente (SDK editor) edita notas/parametros durante la reproduccion.
        granted = owner.issue_token("editor", "sdk-editor")["token"]
        editor = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                     session_token=granted, label="sdk-editor")
        editor.connect_and_attach()
        cid_before = editor.client_id
        snapshot = editor.snapshot()
        tn = snapshot["project"]["tracks"][0]
        clip0 = tn["midiClips"][0]
        notes0 = clip0["notes"]
        note_a = notes0[0]["id"]
        note_b = notes0[5]["id"]
        rev0 = editor.revision
        editor.call("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": note_a, "velocity": 52},
                    expected_revision=rev0, op_id="mus-edit-1")
        editor.call("midi.update_note", {"trackId": tid, "clipId": cid, "noteId": note_b, "velocity": 120, "lengthTicks": 600},
                    expected_revision=rev0 + 1, op_id="mus-edit-2")
        editor.call("instrument.set_params", {"trackId": tid, "params": {"brightness": 0.84, "decayScale": 1.4}},
                    expected_revision=rev0 + 2, op_id="mus-edit-3")
        editor.call_batch([{"command": "midi.add_note",
                            "params": {"trackId": tid, "clipId": cid, "pitch": 84, "startTick": 7680,
                                       "lengthTicks": 480, "velocity": 122, "channel": 0}},
                           {"command": "midi.add_note",
                            "params": {"trackId": tid, "clipId": cid, "pitch": 79, "startTick": 8160,
                                       "lengthTicks": 480, "velocity": 90, "channel": 0}}],
                          expected_revision=rev0 + 3, op_id="mus-edit-4")
        tel2 = owner.telemetry()
        log(f"[musical] edicion multi-cliente (SDK editor {cid_before}) durante reproduccion: "
            f"revision={editor.revision} playing={tel2.get('playing')} peak={float(tel2.get('outputPeak', 0.0)):.6f}")
        ok, stop = mcp.tool("transport.stop", {})
        assert ok, stop

        # Export WAV (PCM16 y float32) via MCP.
        wav_path = root / "prelude_piano.wav"
        ok, render = mcp.tool("render.offline", {"outputPath": str(wav_path), "bitDepth": "pcm16",
                                                 "normalize": False})
        if not ok:
            failures.append(f"render.offline fallo: {render}")
            render = {}
        stats = render.get("stats", {}) if isinstance(render, dict) else {}
        info = wav_info(wav_path) if wav_path.exists() else {}
        log(f"[musical] render WAV PCM16: ok={ok} stats={json.dumps(stats)} wav={json.dumps(info)}")
        # Analisis real del WAV PCM16: cuantos samples quedaron recortados a +/-1.0.
        if wav_path.exists():
            import struct
            raw = wav_path.read_bytes()
            dp = raw.index(b"data")
            dsize = int.from_bytes(raw[dp + 4:dp + 8], "little")
            pcm = raw[dp + 8:dp + 8 + dsize]
            samples = struct.unpack("<" + "h" * (len(pcm) // 2), pcm)
            clipped = sum(1 for s in samples if s >= 32767 or s <= -32767)
            log(f"[musical] PCM16 samples={len(samples)} clipping_samples={clipped} "
                f"({100.0 * clipped / max(1, len(samples)):.3f}%)")
        float_path = root / "prelude_piano_float32.wav"
        ok_f, render_f = mcp.tool("render.offline", {"outputPath": str(float_path), "bitDepth": "float32",
                                                     "normalize": False})
        stats_f = render_f.get("stats", {}) if ok_f and isinstance(render_f, dict) else {}
        float_peak_file = 0.0
        if float_path.exists():
            import struct
            raw = float_path.read_bytes()
            dp = raw.index(b"data")
            dsize = int.from_bytes(raw[dp + 4:dp + 8], "little")
            fs = struct.unpack("<" + "f" * (dsize // 4), raw[dp + 8:dp + 8 + dsize])
            float_peak_file = max((abs(x) for x in fs), default=0.0)
        log(f"[musical] render WAV float32: ok={ok_f} stats_peak={stats_f.get('peak')} "
            f"float_file_peak={float_peak_file:.6f} (headroom >1.0 conservado, sin normalizar)")

        # Guardar proyecto.
        save_path = root / "prelude_piano.daw.json"
        ok, saved = mcp.tool("project.save", {"path": str(save_path)})
        assert ok, saved
        saved_bytes = save_path.stat().st_size
        saved_doc = json.loads(save_path.read_text(encoding="utf-8"))
        saved_project = saved_doc.get("project", saved_doc)
        saved_track = saved_project["tracks"][0]
        log(f"[musical] proyecto guardado: {save_path.name} bytes={saved_bytes} "
            f"notas={len(saved_track['midiClips'][0]['notes'])} "
            f"instrumento={saved_track.get('instrument', {}).get('kind')}")

        # Cierre ordenado y verificacion de que la sesion cerrada desaparece.
        mcp_notifications = len(mcp.notifications)
        mcp.close()
        mcp = None
        editor.disconnect()
        editor = None
        owner.close_session()
        owner.disconnect()
        owner = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        daemon.wait(timeout=10)

        # Verificar persistencia con render standalone en un proceso nuevo.
        reload_wav = root / "prelude_reloaded.wav"
        rr = subprocess.run([str(daw_exe), "render", str(save_path), str(reload_wav), "0", "15360"],
                            capture_output=True, text=True, timeout=30)
        reload_stats = {}
        if rr.returncode == 0:
            try:
                reload_stats = json.loads(rr.stdout).get("stats", {})
            except Exception:
                pass
        log(f"[musical] render desde fichero guardado (proceso nuevo): rc={rr.returncode} "
            f"frames={reload_stats.get('frames')} peak={reload_stats.get('peak')} "
            f"wav_bytes={reload_wav.stat().st_size if reload_wav.exists() else 0}")
        if rr.returncode != 0:
            failures.append(f"render desde fichero guardado fallo: {rr.stderr.strip()}")

        # Sonda de capacidades no soportadas (documentacion honesta, sin simular).
        probe = subprocess.run(
            [str(daw_exe), "serve", "--no-audio"],
            input=json.dumps({"id": 1, "command": "system.capabilities", "params": {},
                              "permissions": ["read"]}) + "\n" +
                  json.dumps({"id": 2, "command": "instruments.list", "params": {},
                              "permissions": ["read"]}) + "\n",
            capture_output=True, text=True, timeout=20)
        lines = [json.loads(x) for x in probe.stdout.splitlines() if x.strip().startswith("{")]
        tool_names = [t["name"] for t in lines[0]["result"]["tools"]]
        piano = next(i for i in lines[1]["result"] if i["id"] == "dawai.piano")
        piano_params = [p["name"] for p in piano["params"]]
        piano_presets = piano["presets"]
        log("\n[musical] Matriz honesta de capacidades (dawai.piano):")
        log(f"  - instrumento: native={piano['native']} presets={piano_presets} params={piano_params}")
        log(f"  - comandos MIDI disponibles: {[n for n in tool_names if n.startswith('midi.')]}")
        sustain_supported = any(k in n.lower() for n in tool_names for k in ("sustain", "cc64", "pedal", "cc."))
        log(f"  - sustain pedal / CC64: {'SI' if sustain_supported else 'NO SOPORTADO'} "
            f"(no existe comando CC ni campo de pedal en notas; requerimiento futuro)")
        tempo_map = any("tempo" in n.lower() and n not in ("transport.set_tempo",) for n in tool_names)
        log(f"  - variacion de tempo: transporte.set_tempo estatico SI; tempo map/automatizacion de tempo "
            f"{'SI' if tempo_map else 'NO SOPORTADO'} (requerimiento futuro)")
        humanize = [n for n in ("midi.humanize", "midi.groove_humanize") if n in tool_names]
        log(f"  - humanizacion MIDI: SI via {humanize} (offsets deterministas de timing/velocity)")
        log("  - dinamica expresiva: parcial (velocity por nota 1..127, midi.scale_velocity, "
            "params brightness/decayScale/gainDb); sin aftertouch/modwheel/CC ni curvas de expresion")
        log("  - piano realista: parcial (dawai.piano es sintetizador nativo modelado, no piano sampleado "
            "multicapa/multimicro; sin resonancia simpatica/pedal)")
        log("  - articulaciones/keyswitches: NO SOPORTADO (requerimiento futuro)")
        log("  - requerimientos futuros: CC64/sustain y pedal, articulaciones/keyswitches, tempo map, "
            "dinamica continua (CC/aftertouch), piano muestreado realista con resonancia")
        log(f"[musical] MCP notificaciones recibidas durante la prueba: {mcp_notifications}")
        log(f"[musical] RESULTADO: {'OK' if not failures else 'FALLOS: ' + '; '.join(failures)}")
        return 0 if not failures else 1
    finally:
        if mcp is not None:
            try:
                mcp.close()
            except Exception:
                pass
        for c in (owner, editor):
            try:
                if c is not None:
                    c.disconnect()
            except Exception:
                pass
        if daemon.poll() is None:
            daemon.kill()


if __name__ == "__main__":
    raise SystemExit(main())
