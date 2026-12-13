#!/usr/bin/env python3
"""Validacion de Piano Roll/Mixer/Rack por API JSONL y MCP, con persistencia.
Uso: python build/validate_modules.py"""
import json, pathlib, shutil, subprocess, sys

ROOT = pathlib.Path.cwd()
VAL = ROOT / "build" / "validation"
EXE = ROOT / "build" / "daw.exe"
failures = []

def check(cond, label):
    print(("OK   " if cond else "FAIL ") + label)
    if not cond:
        failures.append(label)

class Serve:
    def __init__(self):
        self.p = subprocess.Popen([str(EXE), "serve", "--no-audio"], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
    def call(self, cmd, params=None, confirm=False):
        env = {"command": cmd, "params": params or {},
               "permissions": ["read", "edit", "file", "delete", "export"]}
        if confirm: env["confirm"] = True
        self.p.stdin.write(json.dumps(env) + "\n"); self.p.stdin.flush()
        r = json.loads(self.p.stdout.readline())
        if not r.get("ok"):
            raise RuntimeError(f"{cmd}: {r.get('error')}")
        return r["result"]
    def close(self):
        self.p.stdin.close(); self.p.wait(timeout=10)

def tracks(s):
    r = s.call("track.list")
    return r["tracks"] if isinstance(r, dict) and "tracks" in r else r

def byname(s):
    return {t["name"]: t["id"] for t in tracks(s)}

def clips(s, tid):
    return s.call("clip.list", {"trackId": tid})

def notes(s, tid, cid):
    return s.call("midi.get_clip", {"trackId": tid, "clipId": cid})["notes"]

# ---------------- API ----------------
api_file = VAL / "modulos_api.daw.json"
shutil.copy(VAL / "modulos.daw.json", api_file)
s = Serve()
s.call("project.load", {"path": str(api_file)}, confirm=True)
bn = byname(s)
tg = s.call("transport.get")
check(tg["masterGainDb"] == -4, "API: masterGainDb=-4 persistido en el proyecto")
check(tg["tempoBpm"] == 122, "API: tempo 122")

fx = s.call("effects.list", {"trackId": bn["Lead"]})
kinds = [e["kind"] for e in fx]
check(kinds == ["eq", "compressor"], f"API: efectos Lead = {kinds}")
sends = s.call("mixer.list_sends", {"trackId": bn["Lead"]})
check(len(sends) == 1 and sends[0]["gainDb"] == -12, "API: envio Lead->Reverb -12dB")
tg_lead = s.call("track.get", {"trackId": bn["Lead"]})
check(tg_lead["instrument"]["preset"] == "saw", "API: preset Lead = saw")

# master gain audible: pico con -4 vs 0
r1 = s.call("render.offline", {"outputPath": str(VAL / "v_master_m4.wav")})["stats"]["peak"]
s.call("mixer.set_master_gain", {"gainDb": 0})
r2 = s.call("render.offline", {"outputPath": str(VAL / "v_master_0.wav")})["stats"]["peak"]
ratio = r1 / r2 if r2 > 0 else 0
check(0.55 < ratio < 0.72, f"API: master -4dB ratio pico {ratio:.3f} (~0.631)")
s.call("mixer.set_master_gain", {"gainDb": -4})

# cuantizar Lead (notas fuera de rejilla en 100 y 500)
lead_clip = clips(s, bn["Lead"])[0]
s.call("midi.quantize", {"trackId": bn["Lead"], "clipId": lead_clip["id"], "gridTicks": 480})
starts = sorted(n["startTick"] for n in notes(s, bn["Lead"], lead_clip["id"]))
check(all(x % 480 == 0 for x in starts), "API: midi.quantize deja todo en rejilla 480")

# swing en Arpegio (rejilla 240, 50%): notas de paso impar +120
arp_clip = clips(s, bn["Arpegio"])[0]
s.call("midi.swing_notes", {"trackId": bn["Arpegio"], "clipId": arp_clip["id"], "gridTicks": 240, "swingPercent": 50})
astarts = sorted(n["startTick"] for n in notes(s, bn["Arpegio"], arp_clip["id"]))
check(360 in astarts and 840 in astarts and 0 in astarts and 480 in astarts and 600 not in astarts,
      f"API: swing aplicado (inicios muestrales {astarts[:4]})")

# duplicate_notes en Pad y undo/redo de un resize
pad_clip = clips(s, bn["Pad"])[0]
before = len(notes(s, bn["Pad"], pad_clip["id"]))
s.call("midi.duplicate_notes", {"trackId": bn["Pad"], "clipId": pad_clip["id"], "deltaTicks": 3840})
after = len(notes(s, bn["Pad"], pad_clip["id"]))
check(after == before * 2, f"API: duplicate_notes Pad {before}->{after}")

s.call("clip.resize", {"trackId": bn["Lead"], "clipId": lead_clip["id"], "kind": "midi", "newLengthTicks": 11520})
s.call("history.undo")
len_after_undo = clips(s, bn["Lead"])[0]["lengthTicks"]
check(len_after_undo == 7680, f"API: history.undo revierte resize ({len_after_undo})")
s.call("history.redo")
len_after_redo = clips(s, bn["Lead"])[0]["lengthTicks"]
check(len_after_redo == 11520, f"API: history.redo reaplica resize ({len_after_redo})")

# desactivar compresor del Lead
comp = [e for e in s.call("effects.list", {"trackId": bn["Lead"]}) if e["kind"] == "compressor"][0]
s.call("effects.update", {"trackId": bn["Lead"], "effectId": comp["id"], "enabled": False})
s.call("project.save", {"path": str(api_file)})
s.close()

s2 = Serve()
s2.call("project.load", {"path": str(api_file)}, confirm=True)
bn2 = byname(s2)
check(s2.call("transport.get")["masterGainDb"] == -4, "API reload: master -4 persiste")
fx2 = {e["kind"]: e["enabled"] for e in s2.call("effects.list", {"trackId": bn2["Lead"]})}
check(fx2.get("compressor") is False and fx2.get("eq") is True, "API reload: compressor off, eq on")
check(clips(s2, bn2["Lead"])[0]["lengthTicks"] == 11520, "API reload: resize persistido")
s2.close()

# ---------------- MCP ----------------
class Mcp:
    def __init__(self):
        self.p = subprocess.Popen([str(EXE), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
        self.nid = 0
        self.send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                 "clientInfo": {"name": "modules-validation", "version": "1.0"}})
        self._w({"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})
    def _w(self, o):
        self.p.stdin.write(json.dumps(o) + "\n"); self.p.stdin.flush()
    def send(self, method, params):
        self.nid += 1
        want = self.nid
        self._w({"jsonrpc": "2.0", "id": want, "method": method, "params": params})
        while True:
            msg = json.loads(self.p.stdout.readline())
            if msg.get("id") == want:
                if "error" in msg: raise RuntimeError(f"MCP {method}: {msg['error']}")
                return msg.get("result")
    def call(self, tool, arguments=None, confirm=False):
        params = {"name": tool, "arguments": arguments or {}}
        if confirm: params["_confirm"] = True
        r = self.send("tools/call", params)
        if r.get("isError"):
            raise RuntimeError(f"MCP {tool}: {''.join(c.get('text','') for c in r.get('content', []))}")
        if r.get("structuredContent") is not None:
            return r["structuredContent"]
        for c in r.get("content", []):
            if c.get("type") == "text":
                try: return json.loads(c["text"])
                except Exception: return {"text": c["text"]}
        return {}
    def close(self):
        self.p.stdin.close(); self.p.wait(timeout=10)

mcp_file = VAL / "modulos_mcp.daw.json"
shutil.copy(VAL / "modulos.daw.json", mcp_file)
m = Mcp()
m.call("project.load", {"path": str(mcp_file)}, confirm=True)
def m_byname():
    r = m.call("track.list")
    lst = r["tracks"] if isinstance(r, dict) and "tracks" in r else r
    return {t["name"]: t["id"] for t in lst}
mb = m_byname()
m.call("mixer.set_master_gain", {"gainDb": -9})
lead_midi = m.call("clip.list", {"trackId": mb["Lead"]})[0]
m.call("clip.resize", {"trackId": mb["Lead"], "clipId": lead_midi["id"], "kind": "midi", "newLengthTicks": 15360})
dup = m.call("midi.duplicate_notes", {"trackId": mb["Lead"], "clipId": lead_midi["id"], "deltaTicks": 7680, "deltaPitch": 12})
n_after = len(m.call("midi.get_clip", {"trackId": mb["Lead"], "clipId": lead_midi["id"]})["notes"])
check(n_after == 16, f"MCP: duplicate_notes Lead x2 ({n_after} notas)")
eq = [e for e in m.call("effects.list", {"trackId": mb["Lead"]}) if e["kind"] == "eq"][0]
m.call("effects.update", {"trackId": mb["Lead"], "effectId": eq["id"], "enabled": False})
m.call("project.save", {"path": str(mcp_file)})
m.close()

s3 = Serve()
s3.call("project.load", {"path": str(mcp_file)}, confirm=True)
check(s3.call("transport.get")["masterGainDb"] == -9, "MCP reload: master -9 persiste")
fx3 = {e["kind"]: e["enabled"] for e in s3.call("effects.list", {"trackId": byname(s3)["Lead"]})}
check(fx3.get("eq") is False, "MCP reload: eq desactivado persiste")
s3.close()

print()
print("FALLOS:", failures if failures else "ninguno")
sys.exit(1 if failures else 0)
