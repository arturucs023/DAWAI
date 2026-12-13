"""Extension de ejemplo: agente compositor minimo (bajo + acordes)."""


def handle(action, params, daw):
    if action != "create_progression":
        return {"ok": False, "error": f"accion no soportada: {action}"}
    roots = [45, 41, 48, 43]  # Am F C G
    bass = daw.call("track.create", {"kind": "midi", "name": "Bajo (ext)"})
    chords = daw.call("track.create", {"kind": "midi", "name": "Acordes (ext)"})
    bc = daw.call("midi.create_clip", {"trackId": bass["id"], "lengthTicks": 7680})
    cc = daw.call("midi.create_clip", {"trackId": chords["id"], "lengthTicks": 7680})
    for bar, root in enumerate(roots):
        daw.call("midi.add_note", {
            "trackId": bass["id"], "clipId": bc["id"], "pitch": root,
            "startTick": bar * 1920, "lengthTicks": 960, "velocity": 115})
        for third in (0, 4, 7):
            daw.call("midi.add_note", {
                "trackId": chords["id"], "clipId": cc["id"], "pitch": root + 24 + third,
                "startTick": bar * 1920, "lengthTicks": 1800, "velocity": 80})
    return {"bassTrackId": bass["id"], "chordsTrackId": chords["id"], "notes": 16}
