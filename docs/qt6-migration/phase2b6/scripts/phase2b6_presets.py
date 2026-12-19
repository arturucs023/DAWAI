#!/usr/bin/env python3
"""Fase 2B.6: genera los 8 presets FX Grid reales usando comandos fxgrid.*.

Cada preset se construye en un dispositivo real (validado por el nucleo),
con nodos/parametros/macros reales y se guarda con fxgrid.save_preset en
docs/qt6-migration/phase2b6/presets/<nombre>.fxgrid.json.
"""
import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import DawClient, DawError  # noqa: E402


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    for rel in ("build/core-release/Release", "build/qt-release/Release"):
        p = ROOT / rel
        if (p / "daw.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


class FxBuilder:
    def __init__(self, client, instance_id):
        self.c = client
        self.id = instance_id
        self.nodes = []

    def disconnect_direct(self):
        self.c.call("fxgrid.disconnect", {"instanceId": self.id, "edgeId": "route.in.out"})

    def node(self, node_id, type_id, params=None, x=0, y=0, name=None):
        req = {"instanceId": self.id, "typeId": type_id, "nodeId": node_id, "x": x, "y": y}
        if params:
            req["params"] = params
        if name:
            req["name"] = name
        self.c.call("fxgrid.add_node", req)
        self.nodes.append(node_id)
        return node_id

    def link(self, src, sp, dst, dp, feedback=False, gain=1.0):
        self.c.call("fxgrid.connect", {"instanceId": self.id, "fromNode": src, "fromPort": sp,
                                        "toNode": dst, "toPort": dp, "feedback": feedback,
                                        "feedbackGain": gain})

    def param(self, node_id, param_id, value):
        self.c.call("fxgrid.set_parameter", {"instanceId": self.id, "nodeId": node_id,
                                             "paramId": param_id, "value": value})

    def macro(self, macro_id, name, mappings, value=0.5, min_v=0.0, max_v=1.0):
        self.c.call("fxgrid.create_macro", {"instanceId": self.id, "macroId": macro_id, "name": name,
                                            "minValue": min_v, "maxValue": max_v,
                                            "defaultValue": min_v})
        for m in mappings:
            req = {"instanceId": self.id, "macroId": macro_id, "nodeId": m["node"],
                   "paramId": m["param"], "minValue": m["min"], "maxValue": m["max"],
                   "invert": m.get("invert", False), "curve": m.get("curve", 1.0)}
            self.c.call("fxgrid.map_macro", req)
        self.c.call("fxgrid.set_macro", {"instanceId": self.id, "macroId": macro_id, "value": value})
        return macro_id


def build_presets(client, preset_dir):
    preset_dir.mkdir(parents=True, exist_ok=True)
    specs = {}

    def new_fx(track_id, name, fx_id):
        client.call("fxgrid.create", {"trackId": track_id, "name": name, "instanceId": fx_id})
        b = FxBuilder(client, fx_id)
        b.disconnect_direct()
        return b

    # 1) Parallel Compressor
    b = new_fx(0, "Preset Parallel Compressor", "fxgrid.parallel_compressor")
    b.node("split", "fx.splitter", x=260, y=180, name="Splitter")
    b.node("dry", "fx.gain", {"gainDb": 0.0}, x=500, y=90, name="Dry")
    b.node("comp", "fx.compressor", {"thresholdDb": -25, "ratio": 6, "attackMs": 5, "releaseMs": 120,
                                     "kneeDb": 6, "makeupDb": 6, "lookaheadMs": 0}, x=500, y=270, name="Compressor")
    b.node("mix", "fx.mixer", {"gain1Db": 0.0, "gain2Db": 0.0}, x=760, y=180, name="Parallel Mix")
    b.link("in", "out", "split", "in"); b.link("split", "a", "dry", "in"); b.link("split", "b", "comp", "in")
    b.link("dry", "out", "mix", "in1"); b.link("comp", "out", "mix", "in2"); b.link("mix", "out", "out", "in")
    b.macro("macro.compression", "Compression", [
        {"node": "comp", "param": "thresholdDb", "min": -40.0, "max": -10.0},
        {"node": "comp", "param": "makeupDb", "min": 0.0, "max": 12.0}], value=0.5)
    specs["parallel_compressor"] = ("Parallel Compressor", "Compresor en paralelo con rama seca y rama comprimida (macro Compression).", "Dynamics")

    # 2) Stereo Delay
    b = new_fx(0, "Preset Stereo Delay", "fxgrid.stereo_delay")
    b.node("delay", "fx.stereo_delay", {"delayLeftMs": 300, "delayRightMs": 450, "feedback": 0.35,
                                         "crossFeedback": 0.2, "mix": 0.35}, x=430, y=180, name="Stereo Delay")
    b.link("in", "out", "delay", "in"); b.link("delay", "out", "out", "in")
    b.macro("macro.echo", "Echo", [
        {"node": "delay", "param": "mix", "min": 0.0, "max": 0.7},
        {"node": "delay", "param": "feedback", "min": 0.0, "max": 0.6}], value=0.5)
    specs["stereo_delay"] = ("Stereo Delay", "Delay estereo con tiempos independientes, feedback cruzado y macro Echo.", "Time")

    # 3) Warm Saturation
    b = new_fx(0, "Preset Warm Saturation", "fxgrid.warm_saturation")
    b.node("hp", "fx.highpass", {"cutoffHz": 80, "q": 0.7071}, x=250, y=180, name="High-pass")
    b.node("sat", "fx.saturation", {"driveDb": 12, "mode": 0, "mix": 0.85, "outputDb": -3}, x=480, y=180, name="Saturation")
    b.node("lp", "fx.lowpass", {"cutoffHz": 9000, "q": 0.7071}, x=710, y=180, name="Tone")
    b.link("in", "out", "hp", "in"); b.link("hp", "out", "sat", "in"); b.link("sat", "out", "lp", "in")
    b.link("lp", "out", "out", "in")
    b.macro("macro.warmth", "Warmth", [
        {"node": "sat", "param": "driveDb", "min": 0.0, "max": 24.0},
        {"node": "sat", "param": "outputDb", "min": 0.0, "max": -6.0}], value=0.5)
    specs["warm_saturation"] = ("Warm Saturation", "Saturacion suave con paso alto/bajo y macro Warmth.", "Distortion")

    # 4) Vocal Processing Chain
    b = new_fx(0, "Preset Vocal Processing Chain", "fxgrid.vocal_processing_chain")
    b.node("hp", "fx.highpass", {"cutoffHz": 90, "q": 0.7071}, x=180, y=180, name="High-pass")
    b.node("comp", "fx.compressor", {"thresholdDb": -20, "ratio": 3, "attackMs": 8, "releaseMs": 90,
                                     "kneeDb": 6, "makeupDb": 4, "lookaheadMs": 0}, x=360, y=180, name="Compressor")
    b.node("eq", "fx.eq", {"hpFreq": 0, "lpFreq": 0, "f1": 250, "g1": -2, "q1": 1.0,
                           "f2": 3000, "g2": 3, "q2": 1.0, "f3": 8000, "g3": 2, "q3": 1.5,
                           "f4": 12000, "g4": 0, "q4": 1.0}, x=560, y=180, name="Tone EQ")
    b.node("ds", "fx.de_esser", {"freqHz": 6500, "thresholdDb": -26, "ratio": 6,
                                 "attackMs": 1, "releaseMs": 80}, x=780, y=180, name="De-Esser")
    b.node("lim", "fx.limiter", {"thresholdDb": -3, "ceilingDb": -0.5, "releaseMs": 80, "makeupDb": 0},
           x=980, y=180, name="Limiter")
    for a, bnode in (("in", "hp"), ("hp", "comp"), ("comp", "eq"), ("eq", "ds"), ("ds", "lim"), ("lim", "out")):
        b.link(a, "out", bnode, "in")
    b.macro("macro.deess", "De-Ess", [
        {"node": "ds", "param": "thresholdDb", "min": -40.0, "max": -10.0}], value=0.53)
    specs["vocal_processing_chain"] = ("Vocal Processing Chain", "Cadena completa de voz: HPF, compresor, EQ, de-esser y limitador.", "Vocal")

    # 5) Modulated Filter
    b = new_fx(0, "Preset Modulated Filter", "fxgrid.modulated_filter")
    b.node("lfo", "fx.lfo", {"rateHz": 1.5, "depth": 1.0, "shape": "triangle", "phase": 0.0}, x=260, y=310, name="LFO")
    b.node("lp", "fx.lowpass", {"cutoffHz": 2600, "q": 2.5}, x=520, y=180, name="Low-pass")
    b.link("in", "out", "lp", "in"); b.link("lfo", "out", "lp", "mod"); b.link("lp", "out", "out", "in")
    b.macro("macro.sweep", "Sweep", [
        {"node": "lfo", "param": "rateHz", "min": 0.05, "max": 8.0},
        {"node": "lp", "param": "cutoffHz", "min": 200.0, "max": 5000.0}], value=0.5)
    specs["modulated_filter"] = ("Modulated Filter", "Filtro paso bajo resonante modulado por LFO real conectado al puerto mod.", "Modulation")

    # 6) Mid/Side Processing
    b = new_fx(0, "Preset Mid Side Processing", "fxgrid.mid_side_processing")
    b.node("hp", "fx.highpass", {"cutoffHz": 30, "q": 0.7071}, x=240, y=180, name="Mono Low Cut")
    b.node("ms", "fx.mid_side", {"width": 1.4, "balance": 0.0}, x=460, y=180, name="Mid/Side")
    b.link("in", "out", "hp", "in"); b.link("hp", "out", "ms", "in"); b.link("ms", "out", "out", "in")
    b.macro("macro.width", "Width", [
        {"node": "ms", "param": "width", "min": 0.0, "max": 2.0}], value=0.7)
    specs["mid_side_processing"] = ("Mid/Side Processing", "Control de imagen estereo Mid/Side con realce de graves mono y macro Width.", "Routing")

    # 7) Dry/Wet Reverb
    b = new_fx(0, "Preset Dry Wet Reverb", "fxgrid.dry_wet_reverb")
    b.node("split", "fx.splitter", x=240, y=180, name="Splitter")
    b.node("rev", "fx.reverb", {"size": 0.7, "damping": 0.5, "predelayMs": 20, "wet": 0.6, "width": 1.0},
           x=480, y=290, name="Reverb")
    b.node("dw", "fx.dry_wet", {"mix": 0.35}, x=740, y=180, name="Dry/Wet")
    b.link("in", "out", "split", "in"); b.link("split", "a", "dw", "dry"); b.link("split", "b", "rev", "in")
    b.link("rev", "out", "dw", "wet"); b.link("dw", "out", "out", "in")
    b.macro("macro.space", "Space", [
        {"node": "dw", "param": "mix", "min": 0.0, "max": 1.0},
        {"node": "rev", "param": "damping", "min": 0.1, "max": 0.9, "invert": True}], value=0.35)
    specs["dry_wet_reverb"] = ("Dry/Wet Reverb", "Reverb con predelay (PDC 960 muestras) y mezcla Dry/Wet con macro Space.", "Time")

    # 8) Sidechain Dynamics
    b = new_fx(0, "Preset Sidechain Dynamics", "fxgrid.sidechain_dynamics")
    b.node("sci", "fx.sidechain_input", x=260, y=320, name="Sidechain Input")
    b.node("comp", "fx.compressor", {"thresholdDb": -20, "ratio": 8, "attackMs": 3, "releaseMs": 120,
                                     "kneeDb": 6, "makeupDb": 3, "lookaheadMs": 0}, x=500, y=180, name="Ducking Comp")
    b.node("lim", "fx.limiter", {"thresholdDb": -1, "ceilingDb": -0.3, "releaseMs": 60, "makeupDb": 0},
           x=740, y=180, name="Safety Limiter")
    b.link("sci", "out", "comp", "sidechain")
    b.link("in", "out", "comp", "in"); b.link("comp", "out", "lim", "in"); b.link("lim", "out", "out", "in")
    b.macro("macro.duck", "Duck", [
        {"node": "comp", "param": "thresholdDb", "min": -40.0, "max": 0.0},
        {"node": "comp", "param": "ratio", "min": 2.0, "max": 20.0}], value=0.5)
    specs["sidechain_dynamics"] = ("Sidechain Dynamics", "Compresor con entrada sidechain interna y limitador de seguridad.", "Dynamics")

    results = {}
    for key, (title, desc, category) in specs.items():
        fx_id = f"fxgrid.{key}"
        path = preset_dir / f"{key}.fxgrid.json"
        r = client.call("fxgrid.save_preset", {
            "instanceId": fx_id, "path": str(path), "presetId": f"preset.{key}",
            "name": title, "description": desc, "category": category,
            "tags": ["fxgrid", "2b6", key], "overwrite": True})
        v = client.call("fxgrid.validate", {"instanceId": fx_id})
        desc_r = client.call("fxgrid.describe", {"instanceId": fx_id})
        lat = client.call("fxgrid.get_latency", {"instanceId": fx_id})
        try:
            rel_path = path.resolve().relative_to(ROOT.resolve()).as_posix()
        except ValueError:
            rel_path = path.name
        results[key] = {
            "presetId": f"preset.{key}", "name": title, "path": rel_path,
            "bytes": r["bytes"], "valid": v["valid"],
            "nodeCount": desc_r["graph"]["nodeCount"],
            "connectionCount": desc_r["graph"]["connectionCount"],
            "macroCount": len(desc_r["macros"]),
            "latencySamples": lat["outputLatencySamples"],
        }
        print(f"preset {key}: valid={v['valid']} nodes={desc_r['graph']['nodeCount']} "
              f"conns={desc_r['graph']['connectionCount']} macros={len(desc_r['macros'])} "
              f"latency={lat['outputLatencySamples']} bytes={r['bytes']}")
    return results


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    ap.add_argument("--out-dir", default=str(ROOT / "docs" / "qt6-migration" / "phase2b6" / "presets"))
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    out_dir = pathlib.Path(args.out_dir)
    client = DawClient(exe=str(exe_dir / "daw.exe"), allow_dirs=[str(out_dir), str(out_dir.parent)])
    try:
        results = build_presets(client, out_dir)
        (out_dir / "presets_manifest.json").write_text(json.dumps(results, indent=2, ensure_ascii=False),
                                                       encoding="utf-8")
        print(f"OK presets={len(results)} dir={out_dir}")
    finally:
        client.close()


if __name__ == "__main__":
    main()
