#!/usr/bin/env python3
"""Validacion Fase 6 + bibliotecas: API (serve) y agente MCP externo sin GUI.
Uso: python build/validate_phase6.py (requiere build/gen_phase6.py previo)"""
import json, os, pathlib, shutil, subprocess, sys

ROOT = pathlib.Path.cwd()
VAL = ROOT / "build" / "validation"
EXE = ROOT / "build" / "daw.exe"
failures = []

def check(cond, label):
    print(("OK   " if cond else "FAIL ") + label)
    if not cond:
        failures.append(label)

class Serve:
    def __init__(self, env_extra=None):
        env = dict(os.environ)
        if env_extra: env.update(env_extra)
        self.p = subprocess.Popen([str(EXE), "serve", "--no-audio"], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, cwd=str(ROOT), env=env)
    def call(self, cmd, params=None, confirm=False):
        env = {"command": cmd, "params": params or {},
               "permissions": ["read", "edit", "file", "delete", "export"]}
        if confirm: env["confirm"] = True
        self.p.stdin.write(json.dumps(env) + "\n"); self.p.stdin.flush()
        return json.loads(self.p.stdout.readline())
    def ok(self, cmd, params=None, confirm=False):
        r = self.call(cmd, params, confirm)
        if not r.get("ok"):
            raise RuntimeError(f"{cmd}: {r.get('error')}")
        return r["result"]
    def close(self):
        self.p.stdin.close(); self.p.wait(timeout=10)

def tracks_of(res):
    return res["tracks"] if isinstance(res, dict) and "tracks" in res else res

# ---------- API: proyecto Fase 6 ----------
api_file = VAL / "fase6_api.daw.json"
shutil.copy(VAL / "fase6.daw.json", api_file)
s = Serve()
s.ok("project.load", {"path": str(api_file)}, confirm=True)
bn = {t["name"]: t["id"] for t in tracks_of(s.ok("track.list"))}
check(all(n in bn for n in ("Pad", "Lead", "Bass", "Drums", "SamplerLoop")),
      "API: pistas del proyecto Fase 6 presentes")

inst = s.ok("instruments.list")
inst_list = inst if isinstance(inst, list) else inst.get("instruments", [])
ids = [i["id"] for i in inst_list]
check("dawai.poly-synth" in ids and "dawai.bass-synth" in ids and "dawai.drum-machine" in ids
      and "dawai.sampler" in ids, f"API: instruments.list incluye nativos ({len(ids)} instrumentos)")

# Render base: suena (hay señal) y no recorta
r0 = s.ok("render.offline", {"outputPath": str(VAL / "fase6_base.wav")})
pk0 = r0["stats"]["peak"]
check(0.05 < pk0 < 2.0, f"API: render.offline con señal finita (peak={pk0:.3f})")

# Mastering: LUFS objetivo y techo true-peak
mast = s.ok("render.master", {"outputPath": str(VAL / "fase6_master.wav"),
                              "targetLufs": -16, "ceilingDbTp": -1})
check(abs(mast["lufsAfter"] - (-16.0)) <= 2.0,
      f"API: render.master LUFS {mast['lufsAfter']:.1f} ~ -16")
check(mast["truePeakAfterDbTp"] <= -0.5,
      f"API: render.master true-peak {mast['truePeakAfterDbTp']:.2f} dBTP <= -1")
check((VAL / "fase6_master.wav").exists(), "API: WAV masterizado escrito")

# MP3
s.ok("render.mp3", {"outputPath": str(VAL / "fase6_master.mp3"), "bitrateKbps": 192})
mp3 = VAL / "fase6_master.mp3"
check(mp3.exists() and mp3.stat().st_size > 10000, f"API: MP3 exportado ({mp3.stat().st_size if mp3.exists() else 0} bytes)")

# Stretch + analisis sobre el render
st = s.ok("audio.process_stretch", {"sourcePath": str(VAL / "fase6_base.wav"),
                                    "outputPath": str(VAL / "fase6_stretch.wav"),
                                    "tempoFactor": 1.5})
check((VAL / "fase6_stretch.wav").exists() and st["durationSeconds"] > 0,
      f"API: process_stretch x1.5 ({st['durationSeconds']:.1f} s)")
sa = s.call("analysis.stereo", {"path": str(VAL / "fase6_master.wav")})
check(sa.get("ok") and "correlation" in sa["result"], "API: analysis.stereo responde")
tr = s.ok("analysis.transients", {"path": str(VAL / "fase6_master.wav")})
check(tr["count"] >= 1, f"API: analysis.transients detecta onsets ({tr['count']})")
s.close()

# ---------- API: bibliotecas persistentes ----------
libdb = VAL / "libdb_phase6.json"
for f in (libdb, pathlib.Path(str(libdb) + ".bak")):
    if f.exists(): f.unlink()
s = Serve(env_extra={"DAWAI_LIBRARY_DB": str(libdb)})
s.ok("project.load", {"path": str(api_file)}, confirm=True)
add = s.ok("library.add", {"path": str(VAL), "name": "Validacion"})
check(add["added"] >= 1, f"LIB: library.add escanea ({add['added']} archivos)")
lst = s.ok("library.list")
check(any(l["name"] == "Validacion" for l in lst["libraries"]), "LIB: library.list muestra la biblioteca")
hits = s.ok("library.search", {"query": "loop_tono"})
check(bool(hits) and hits[0].get("readable") is True, "LIB: search encuentra loop_tono.wav legible")
loop_path = hits[0]["path"]
meta = s.ok("library.get_metadata", {"path": loop_path})
check(meta.get("format") == "wav" and meta.get("sampleRate", 0) > 0 and "bpmEstimated" in meta and "keyEstimated" in meta,
      "LIB: get_metadata con formato/BPM/tonalidad estimados")
s.ok("library.set_tags", {"path": loop_path, "tags": ["loop", "validacion"]})
s.ok("library.set_favorite", {"path": loop_path, "favorite": True})
by_tag = s.ok("library.search", {"tag": "validacion"})
check(any(h["path"] == loop_path for h in by_tag), "LIB: search por etiqueta")
by_fav = s.ok("library.search", {"favorite": True})
check(any(h["path"] == loop_path for h in by_fav), "LIB: search solo favoritos")
col = s.ok("library.create_collection", {"name": "Loops de validacion"})
s.ok("library.add_to_collection", {"collectionId": col["id"], "path": loop_path})
by_col = s.ok("library.search", {"collectionId": col["id"]})
check(any(h["path"] == loop_path for h in by_col), "LIB: search por coleccion")
# Incremental: nuevo -> added, borrado -> removed (sin tocar archivos del usuario)
shutil.copy(loop_path, VAL / "loop_tono_copia.wav")
sc1 = s.ok("library.scan", {"libraryId": add["id"]})
row = [r for r in sc1["libraries"] if r["libraryId"] == add["id"]][0]
check(row["added"] >= 1, f"LIB: scan incremental detecta nuevo (added={row['added']})")
check(bool(sc1.get("duplicateGroups")), "LIB: scan detecta duplicados por contenido")
(VAL / "loop_tono_copia.wav").unlink()
sc2 = s.ok("library.scan", {"libraryId": add["id"]})
row2 = [r for r in sc2["libraries"] if r["libraryId"] == add["id"]][0]
check(row2["removed"] >= 1, f"LIB: scan incremental detecta eliminado (removed={row2['removed']})")
# Carga en sampler y playlist
bn2 = {t["name"]: t["id"] for t in tracks_of(s.ok("track.list"))}
ls = s.ok("library.load_sample", {"path": loop_path, "trackId": bn2["Lead"], "target": "sampler"})
check(ls.get("instrumentId") == "dawai.sampler", "LIB: load_sample a sampler en pista MIDI")
lp = s.ok("library.load_sample", {"path": loop_path})
check("clipId" in lp, "LIB: load_sample a playlist crea clip de audio")
s.close()
# Persistencia entre procesos
s = Serve(env_extra={"DAWAI_LIBRARY_DB": str(libdb)})
lst2 = s.ok("library.list")
check(any(l["name"] == "Validacion" for l in lst2["libraries"]), "LIB: biblioteca persiste entre procesos (DB en disco)")
rm = s.ok("library.remove", {"libraryId": add["id"]}, confirm=True)
check(pathlib.Path(loop_path).exists(), "LIB: remove no borra archivos del usuario")
s.close()

# ---------- MCP: agente externo sin GUI ----------
class Mcp:
    def __init__(self):
        env = dict(os.environ)
        env["DAWAI_LIBRARY_DB"] = str(libdb)
        self.p = subprocess.Popen([str(EXE), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                  cwd=str(ROOT), env=env)
        self.nid = 0
        self.send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                 "clientInfo": {"name": "phase6-validation", "version": "1.0"}})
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
    def call(self, tool, arguments=None, confirm=False, actor=None):
        params = {"name": tool, "arguments": arguments or {}}
        if confirm: params["_confirm"] = True
        if actor: params["_actor"] = actor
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

mcp_file = VAL / "fase6_mcp.daw.json"
shutil.copy(VAL / "fase6.daw.json", mcp_file)
m = Mcp()
tools = m.send("tools/list", {})
tool_names = [t["name"] for t in tools.get("tools", [])]
check(all(n in tool_names for n in ("library.search", "library.load_sample", "render.master",
                                    "instruments.list", "audio.process_stretch")),
      f"MCP: tools Fase 6/biblioteca expuestas ({len(tool_names)} tools)")
m.call("project.load", {"path": str(mcp_file)}, confirm=True, actor="mastering")
m.call("render.offline", {"outputPath": str(VAL / "fase6_mcp.wav")}, actor="mastering")
check((VAL / "fase6_mcp.wav").exists(), "MCP: agente externo renderiza sin GUI")
m.call("library.add", {"path": str(VAL), "name": "MCP"}, actor="compositor")
hits_m = m.call("library.search", {"query": "loop_tono"}, actor="compositor")
check(isinstance(hits_m, list) and bool(hits_m), "MCP: library.search desde agente externo")
m.close()

print()
print("FALLOS:", failures if failures else "ninguno")
sys.exit(1 if failures else 0)
