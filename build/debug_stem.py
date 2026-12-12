import json, subprocess, pathlib
ROOT = pathlib.Path(__file__).resolve().parent.parent
DAW = ROOT/"build"/"daw.exe"
lines = [
 '{"id":1,"command":"track.create","params":{"kind":"midi","name":"Bajo"},"permissions":["read","edit","file"]}',
 '{"id":2,"command":"midi.create_clip","params":{"trackId":2,"lengthTicks":1920},"permissions":["read","edit"]}',
 '{"id":3,"command":"midi.add_note","params":{"trackId":2,"clipId":3,"pitch":45,"startTick":0,"lengthTicks":960,"velocity":120},"permissions":["read","edit"]}',
 '{"id":4,"command":"render.stems","params":{"directory":"' + str(ROOT/"build"/"stemdbg").replace("\\","/") + '"},"permissions":["read","edit","export","file"]}',
 '{"id":5,"command":"analysis.wav","params":{"path":"' + str(ROOT/"build"/"stemdbg"/"Bajo.wav").replace("\\","/") + '"},"permissions":["read","file"]}',
]
p = subprocess.run([str(DAW),"serve","--no-audio"], input="\n".join(lines)+"\n", capture_output=True, text=True, cwd=str(ROOT))
for l in p.stdout.splitlines():
    o = json.loads(l)
    r = o.get("result")
    if isinstance(r, dict) and "dominantFrequencyHz" in r:
        print("DOMINANT:", r["dominantFrequencyHz"], "peak:", r["peak"])
    else:
        print(l[:200])
print(p.stderr[-300:])
