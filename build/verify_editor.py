import ctypes, json, subprocess, sys, time, pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
DAW = ROOT / "build" / "daw.exe"
FIXTURE = (ROOT / "build" / "daw-test-vst.vst3").as_posix()
user32 = ctypes.windll.user32

def window_titles():
    titles = []
    cb = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def enum_cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n > 0:
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if buf.value:
                titles.append(buf.value)
        return True
    user32.EnumWindows(cb(enum_cb), 0)
    return titles

proc = subprocess.Popen([str(DAW), "serve", "--allow-dir", str(ROOT / "build")],
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=str(ROOT))
def call(cmd, params=None):
    env = {"command": cmd, "params": params or {}, "permissions": ["read","edit","delete","export","file"], "confirm": True}
    proc.stdin.write(json.dumps(env) + "\n"); proc.stdin.flush()
    line = proc.stdout.readline()
    print(cmd, "->", line.strip()[:160])
    return json.loads(line)

try:
    r = call("track.create", {"kind":"midi","name":"Lead"})
    tid = r["result"]["id"]
    r = call("instrument.set_vst3", {"trackId": tid, "path": FIXTURE})
    assert r.get("ok"), r
    before = window_titles()
    r = call("plugin.open_editor", {"trackId": tid, "parentHwnd": 0})
    assert r.get("ok"), r
    time.sleep(1.0)
    after = window_titles()
    new = [t for t in after if t not in before]
    print("ventanas nuevas:", new)
    ok = any("DAW Test Sine" in t for t in after)
    print("EDITOR_VISIBLE:", ok)
    r = call("plugin.close_editor", {"trackId": tid})
    time.sleep(0.5)
    after2 = window_titles()
    gone = not any("DAW Test Sine" in t for t in after2)
    print("EDITOR_CLOSED:", gone)
    sys.exit(0 if (ok and gone) else 1)
finally:
    try:
        proc.stdin.close()
    except Exception:
        pass
    proc.terminate()
