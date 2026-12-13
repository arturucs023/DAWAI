#!/usr/bin/env python3
"""Validacion Browser/Automation/Learn/Tutor por API + agente MCP externo.
Uso: python build/validate_remaining.py (requiere build/validation/modulos.daw.json)"""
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
        return r
    def ok(self, cmd, params=None, confirm=False):
        r = self.call(cmd, params, confirm)
        if not r.get("ok"):
            raise RuntimeError(f"{cmd}: {r.get('error')}")
        return r["result"]
    def close(self):
        self.p.stdin.close(); self.p.wait(timeout=10)

def tracks(s):
    r = s.ok("track.list")
    return r["tracks"] if isinstance(r, dict) and "tracks" in r else r

# ---------- API: Browser (library) + Automation master/send/step + Learn/Tutor ----------
api_file = VAL / "rest_api.daw.json"
shutil.copy(VAL / "modulos.daw.json", api_file)
s = Serve()
s.ok("project.load", {"path": str(api_file)}, confirm=True)
bn = {t["name"]: t["id"] for t in tracks(s)}

idx = s.ok("library.index", {"directories": [str(VAL)]})
entries = idx["entries"]
names = [e["name"] for e in entries]
check("loop_tono.wav" in names, f"API: library.index encuentra loop_tono.wav ({idx['count']} archivos)")
loop_entry = [e for e in entries if e["name"] == "loop_tono.wav"][0]
check(loop_entry.get("readable") and abs(loop_entry.get("durationSeconds", 0) - 4.0) < 0.05,
      "API: metadata del sample (readable, 4s)")
hits = s.ok("library.search", {"query": "loop"})
check(any(h["name"] == "loop_tono.wav" for h in hits), "API: library.search 'loop' encuentra el sample")
scan = s.ok("plugin.scan", {})
check(isinstance(scan.get("plugins"), list), f"API: plugin.scan responde (clases={len(scan.get('plugins', []))})")

# preview sin motor en serve --no-audio -> TRANSPORT_ERROR honesto
pv = s.call("audio.preview", {"path": loop_entry["path"]})
check(not pv.get("ok") and pv["error"]["code"] == "TRANSPORT_ERROR",
      "API: audio.preview sin motor -> TRANSPORT_ERROR honesto")
pst = s.ok("audio.preview_status")
check(pst["available"] is False and pst["playing"] is False, "API: preview_status disponible=false sin motor")

# Automatizacion master: lane + puntos -> audible en render
ml = s.ok("automation.create", {"trackId": 0, "target": "masterGainDb"})
s.ok("automation.add_point", {"laneId": ml["id"], "tick": 0, "value": -12})
s.ok("automation.add_point", {"laneId": ml["id"], "tick": 3840, "value": -12})
r1 = s.ok("render.offline", {"outputPath": str(VAL / "rest_master_auto.wav"), "endTick": 3840})["stats"]["peak"]
s.ok("automation.delete_lane", {"laneId": ml["id"]}, confirm=True)
r2 = s.ok("render.offline", {"outputPath": str(VAL / "rest_master_none.wav"), "endTick": 3840})["stats"]["peak"]
check(r1 < r2 * 0.45, f"API: lane master -12dB audible (pico {r1:.3f} vs {r2:.3f})")

# Automatizacion de envio: Lead->Reverb a -60 constante apaga la aportacion del bus
sl = s.ok("automation.create", {"trackId": bn["Lead"], "target": "sendDb", "effectId": bn["Reverb"]})
s.ok("automation.add_point", {"laneId": sl["id"], "tick": 0, "value": -60})
s.ok("automation.add_point", {"laneId": sl["id"], "tick": 3840, "value": -60})
r3 = s.ok("render.offline", {"outputPath": str(VAL / "rest_send_auto.wav")})["stats"]["peak"]
s.ok("automation.delete_lane", {"laneId": sl["id"]}, confirm=True)
r4 = s.ok("render.offline", {"outputPath": str(VAL / "rest_send_none.wav")})["stats"]["peak"]
check(r3 < r4, f"API: lane sendDb -60 audible (pico {r3:.3f} < {r4:.3f})")

# Curva step: primer punto escalonado mantiene 0 dB hasta el segundo punto
gl = s.ok("automation.create", {"trackId": bn["Lead"], "target": "gainDb"})
s.ok("automation.add_point", {"laneId": gl["id"], "tick": 0, "value": 0, "curve": "step"})
s.ok("automation.add_point", {"laneId": gl["id"], "tick": 1920, "value": -60})
r5 = s.ok("render.offline", {"outputPath": str(VAL / "rest_step.wav"), "endTick": 960})["stats"]["peak"]
check(r5 > 0.05, f"API: curva step mantiene valor (pico {r5:.3f} en primera mitad)")
s.ok("automation.delete_lane", {"laneId": gl["id"]}, confirm=True)

# Learn: catalogo por niveles + progreso + tutor con problemas
lst = s.ok("learn.list")
check(isinstance(lst, list) and len(lst) == 6, "API: learn.list 6 lecciones")
check(any(l.get("level") == "Intermedio" for l in lst), "API: niveles en learn.list")
ask = s.ok("tutor.ask", {"question": "¿cómo creo un bajo?", "module": "piano"})
check(ask["context"]["module"] == "piano" and ask["context"]["trackCount"] >= 7,
      "API: tutor.ask con module + contexto real del proyecto")
check(isinstance(ask.get("problems"), list), "API: tutor.ask incluye deteccion de problemas (lista)")
bad = s.call("tutor.apply", {"command": "no.existe"})
check(not bad.get("ok"), "API: tutor.apply valida comando (sin ruta paralela)")
s.ok("project.save", {"path": str(api_file)})
s.close()

s2 = Serve()
s2.ok("project.load", {"path": str(api_file)}, confirm=True)
lanes = s2.ok("automation.list")
check(all(l["target"] != "masterGainDb" for l in lanes), "API reload: lanes temporales eliminadas persisten")
s2.close()

# ---------- MCP: agente externo sin GUI ----------
class Mcp:
    def __init__(self):
        self.p = subprocess.Popen([str(EXE), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
        self.nid = 0
        self.send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                 "clientInfo": {"name": "remaining-validation", "version": "1.0"}})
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

mcp_file = VAL / "rest_mcp.daw.json"
shutil.copy(VAL / "modulos.daw.json", mcp_file)
m = Mcp()
tools = m.send("tools/list", {})
tool_names = [t["name"] for t in tools.get("tools", [])]
check("audio.preview" in tool_names and "mixer.set_master_gain" in tool_names and "midi.swing_notes" in tool_names,
      f"MCP: tools de esta fase expuestas ({len(tool_names)} tools)")
m.call("project.load", {"path": str(mcp_file)}, confirm=True)
idx2 = m.call("library.index", {"directories": [str(VAL)]})
check(idx2["count"] >= 1, "MCP: library.index descubre el sample")
mbn = {t["name"]: t["id"] for t in (m.call("track.list")["tracks"] if isinstance(m.call("track.list"), dict) else [])} \
    if False else None
tr = m.call("track.list")
tl = tr["tracks"] if isinstance(tr, dict) and "tracks" in tr else tr
mb = {t["name"]: t["id"] for t in tl}
ml2 = m.call("automation.create", {"trackId": 0, "target": "masterGainDb"})
m.call("automation.add_point", {"laneId": ml2["id"], "tick": 0, "value": -6})
m.call("automation.add_point", {"laneId": ml2["id"], "tick": 3840, "value": 0})
m.call("project.save", {"path": str(mcp_file)})
m.close()

s3 = Serve()
s3.ok("project.load", {"path": str(mcp_file)}, confirm=True)
lanes3 = s3.ok("automation.list")
mlanes = [l for l in lanes3 if l["target"] == "masterGainDb"]
check(len(mlanes) == 1 and len(mlanes[0]["points"]) == 2, "MCP reload (serve): lane master creada por MCP persiste")
s3.close()

print()
print("FALLOS:", failures if failures else "ninguno")
sys.exit(1 if failures else 0)
