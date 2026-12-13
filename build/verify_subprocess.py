import json, subprocess, sys, pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
DAW = ROOT / "build" / "daw.exe"
failures = []

def check(name, cond, extra=""):
    print(("OK  " if cond else "FAIL"), name, extra)
    if not cond:
        failures.append(name)

def run_lines(args, lines):
    inp = "\n".join(lines) + "\n"
    p = subprocess.run([str(DAW)] + args, input=inp, capture_output=True, text=True, timeout=60, cwd=str(ROOT))
    out = []
    for l in p.stdout.splitlines():
        if not l.strip():
            continue
        o = json.loads(l)
        if isinstance(o, dict) and "id" in o:  # descartar notificaciones MCP sin id
            out.append(o)
    return p, out

# --- MCP subprocess ---
p, out = run_lines(["mcp", "--no-audio"], [
    '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"checker","version":"0"}}}',
    '{"jsonrpc":"2.0","method":"notifications/initialized"}',
    '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track.create","arguments":{"kind":"midi","name":"DesdeMCP"}}}',
    '{"jsonrpc":"2.0","id":3,"method":"tools/list","params":{}}',
])
check("mcp initialize", len(out) >= 3 and out[0].get("result", {}).get("protocolVersion") == "2025-03-26", str(p.stderr[-200:]))
tools = out[2].get("result", {}).get("tools", []) if len(out) > 2 else []
check("mcp tools/list count>=30", len(tools) >= 30, f"count={len(tools)}")
check("mcp tools/call sin isError", out[1].get("result", {}).get("isError") is False)

# --- serve JSONL + render CLI ---
smoke_wav = ROOT / "build" / "smoke.wav"
lines = [
    '{"id":1,"command":"track.create","params":{"kind":"midi","name":"Lead"},"permissions":["read","edit","delete","export","file"]}',
    '{"id":2,"command":"midi.create_clip","params":{"trackId":2,"lengthTicks":3840},"permissions":["read","edit"]}',
    '{"id":3,"command":"midi.add_note","params":{"trackId":2,"clipId":3,"pitch":69,"startTick":0,"lengthTicks":960,"velocity":120},"permissions":["read","edit"]}',
    '{"id":4,"command":"project.save","params":{"path":"' + str((ROOT/"build"/"smoke.daw.json")).replace("\\", "/") + '"},"permissions":["read","file"]}',
    '{"id":5,"command":"render.offline","params":{"outputPath":"' + str(smoke_wav).replace("\\", "/") + '"},"permissions":["read","edit","export","file"]}',
]
p, out = run_lines(["serve", "--no-audio"], lines)
check("serve 5 respuestas ok", len(out) == 5 and all(o.get("ok") for o in out), str(p.stderr[-300:]))
check("serve wav existe", smoke_wav.exists() and smoke_wav.stat().st_size > 44)
peak = None
if out:
    try: peak = out[-1]["result"]["stats"]["peak"]
    except Exception: pass
check("serve peak>0", peak is not None and peak > 0.05, f"peak={peak}")

# daw render CLI sobre el proyecto guardado
out2 = ROOT / "build" / "smoke-cli.wav"
p = subprocess.run([str(DAW), "render", str(ROOT/"build"/"smoke.daw.json"), str(out2)], capture_output=True, text=True, timeout=60, cwd=str(ROOT))
check("cli render exit 0", p.returncode == 0, p.stderr[-200:])
check("cli wav existe", out2.exists())

# --- WASAPI real (con audio) ---
p = subprocess.run([str(DAW), "info"], capture_output=True, text=True, timeout=60, cwd=str(ROOT))
try:
    info = json.loads(p.stdout)
    devs = info.get("outputDevices", [])
    print(f"INFO outputDevices={devs}")
except Exception as e:
    check("info JSON", False, str(e) + p.stdout[:200] + p.stderr[:200])
else:
    check("info JSON", p.returncode == 0)

# serve con WASAPI: play si hay dispositivo (no fatal si no hay salida: debe responder honesto)
p, out = run_lines(["serve"], [
    '{"id":1,"command":"transport.play","params":{},"permissions":["read","edit"]}',
    '{"id":2,"command":"transport.get","params":{},"permissions":["read"]}',
])
stderr = p.stderr
print("WASAPI stderr:", stderr.strip().splitlines()[-1] if stderr.strip() else "")
used_audio = "WASAPI listo" in stderr
if used_audio:
    check("wasapi play ok", out[0].get("ok") is True, json.dumps(out[0])[:200])
    check("wasapi get playing", out[1].get("result", {}).get("playing") is True)
else:
    print("SKIP play real: sin dispositivo WASAPI en esta sesión (respuesta honesta exigida)")
    check("wasapi sin dispositivo -> error honesto", out[0].get("ok") is False and out[0].get("error", {}).get("code") == "TRANSPORT_ERROR")

print("\nFALLOS:", failures if failures else "ninguno")
sys.exit(1 if failures else 0)
