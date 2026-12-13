#!/usr/bin/env python3
"""Validacion funcional de la Playlist: mismos cambios por API JSONL (serve)
y por MCP, con persistencia (save -> proceso nuevo -> load -> assert).
Uso: python build/validate_playlist.py"""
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
        if confirm:
            env["confirm"] = True
        self.p.stdin.write(json.dumps(env) + "\n")
        self.p.stdin.flush()
        r = json.loads(self.p.stdout.readline())
        if not r.get("ok"):
            raise RuntimeError(f"{cmd}: {r.get('error')}")
        return r["result"]
    def close(self):
        self.p.stdin.close()
        self.p.wait(timeout=10)

def find_track(serve, name):
    for t in serve.call("track.list")["tracks"] if isinstance(serve.call("track.list"), dict) else []:
        pass
    return None

def tracks(serve):
    r = serve.call("track.list")
    return r["tracks"] if isinstance(r, dict) and "tracks" in r else r

def clips_of(serve, tid):
    return serve.call("clip.list", {"trackId": tid})

def summary(serve):
    out = {}
    for t in tracks(serve):
        out[t["name"]] = [(c["id"], c["kind"], c["startTick"], c["lengthTicks"]) for c in clips_of(serve, t["id"])]
    return out

# ---------- 1) API JSONL: ediciones + save + reload en proceso nuevo ----------
api_file = VAL / "api_test.daw.json"
shutil.copy(VAL / "proyecto.daw.json", api_file)
s = Serve()
s.call("project.load", {"path": str(api_file)}, confirm=True)
by_name = {t["name"]: t["id"] for t in tracks(s)}
lead_clips = clips_of(s, by_name["Lead"])
loop_clips = clips_of(s, by_name["Loop"])
bajo_clips = clips_of(s, by_name["Bajo"])
arp_clips = clips_of(s, by_name["Arpegio"])
print("API inicial:", {k: len(v) for k, v in summary(s).items()})

s.call("clip.resize", {"trackId": by_name["Lead"], "clipId": lead_clips[0]["id"],
                       "kind": "midi", "newLengthTicks": 9600})
s.call("clip.move", {"trackId": by_name["Loop"], "clipId": loop_clips[0]["id"],
                     "kind": "audio", "newStartTick": 7680})
s.call("clip.duplicate", {"trackId": by_name["Bajo"], "clipId": bajo_clips[0]["id"],
                          "kind": "midi", "newStartTick": 15360})
s.call("clip.delete", {"trackId": by_name["Arpegio"], "clipId": arp_clips[0]["id"], "kind": "midi"}, confirm=True)
s.call("transport.set_tempo", {"bpm": 128})
s.call("project.save", {"path": str(api_file)})
s.close()

s2 = Serve()  # proceso nuevo: persistencia real desde disco
s2.call("project.load", {"path": str(api_file)}, confirm=True)
sum2 = summary(s2)
print("API tras reload:", sum2)
lead_after = [c for c in sum2["Lead"]]
check(any(c[3] == 9600 for c in lead_after), "API: clip.resize MIDI persistido (9600)")
check(any(c[1] == "audio" and c[2] == 7680 for c in sum2["Loop"]), "API: clip.move audio persistido (7680)")
check(len(sum2["Bajo"]) == 2, "API: clip.duplicate persistido (Bajo x2)")
check(len(sum2["Arpegio"]) == 0, "API: clip.delete persistido (Arpegio vacio)")
check(s2.call("transport.get")["tempoBpm"] == 128, "API: tempo 128 persistido")
s2.close()

# ---------- 2) MCP: las mismas clases de cambio sin GUI ----------
class Mcp:
    def __init__(self):
        self.p = subprocess.Popen([str(EXE), "mcp", "--no-audio", "--allow", "read,edit,export,file,delete"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
        self.nid = 0
        self.send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                 "clientInfo": {"name": "playlist-validation", "version": "1.0"}})
        self.notify("notifications/initialized", {})
    def _w(self, o):
        self.p.stdin.write(json.dumps(o) + "\n"); self.p.stdin.flush()
    def notify(self, m, params):
        self._w({"jsonrpc": "2.0", "method": m, "params": params})
    def send(self, method, params):
        self.nid += 1
        want = self.nid
        self._w({"jsonrpc": "2.0", "id": want, "method": method, "params": params})
        while True:
            msg = json.loads(self.p.stdout.readline())
            if msg.get("id") == want:
                if "error" in msg:
                    raise RuntimeError(f"MCP {method}: {msg['error']}")
                return msg.get("result")
    def call(self, tool, arguments=None, confirm=False):
        params = {"name": tool, "arguments": arguments or {}}
        if confirm:
            params["_confirm"] = True
        r = self.send("tools/call", params)
        if r.get("isError"):
            txt = "".join(c.get("text", "") for c in r.get("content", []))
            raise RuntimeError(f"MCP tool {tool}: {txt}")
        if r.get("structuredContent") is not None:
            return r["structuredContent"]
        for c in r.get("content", []):
            if c.get("type") == "text":
                try:
                    return json.loads(c["text"])
                except Exception:
                    return {"text": c["text"]}
        return {}
    def close(self):
        self.p.stdin.close(); self.p.wait(timeout=10)

mcp_file = VAL / "mcp_test.daw.json"
shutil.copy(VAL / "proyecto.daw.json", mcp_file)
m = Mcp()
m.call("project.load", {"path": str(mcp_file)}, confirm=True)
def mcp_tracks():
    r = m.call("track.list")
    return r["tracks"] if isinstance(r, dict) and "tracks" in r else r
def mcp_clips(tid):
    return m.call("clip.list", {"trackId": tid})
bn = {t["name"]: t["id"] for t in mcp_tracks()}
loop_c = mcp_clips(bn["Loop"])[0]
lead_c = mcp_clips(bn["Lead"])
pad_c = mcp_clips(bn["Pad"])[0]
drum_c = mcp_clips(bn["Bateria"])[0]
m.call("clip.resize", {"trackId": bn["Loop"], "clipId": loop_c["id"], "kind": "audio", "newLengthTicks": 3840})
m.call("clip.duplicate", {"trackId": bn["Lead"], "clipId": lead_c[1]["id"], "kind": "midi", "newStartTick": 15360})
m.call("clip.move", {"trackId": bn["Pad"], "clipId": pad_c["id"], "kind": "midi", "newStartTick": 3840})
m.call("clip.delete", {"trackId": bn["Bateria"], "clipId": drum_c["id"], "kind": "midi"}, confirm=True)
m.call("project.save", {"path": str(mcp_file)})
m.close()

s3 = Serve()
s3.call("project.load", {"path": str(mcp_file)}, confirm=True)
sum3 = summary(s3)
print("MCP tras reload:", sum3)
check(any(c[1] == "audio" and c[3] == 3840 for c in sum3["Loop"]), "MCP: clip.resize audio persistido (3840)")
check(len(sum3["Lead"]) == 3, "MCP: clip.duplicate persistido (Lead x3)")
check(any(c[2] == 3840 for c in sum3["Pad"]), "MCP: clip.move persistido (Pad@3840)")
check(len(sum3["Bateria"]) == 0, "MCP: clip.delete persistido (Bateria vacio)")
s3.close()

print()
print("FALLOS:", failures if failures else "ninguno")
sys.exit(1 if failures else 0)
