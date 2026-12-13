"""Extension de ejemplo: herramientas MIDI con permisos minimos (read, edit)."""


def handle(action, params, daw):
    if action == "quantize":
        return daw.call("midi.quantize", {
            "trackId": params["trackId"],
            "clipId": params["clipId"],
            "gridTicks": params.get("gridTicks", 480),
            "strengthPercent": params.get("strengthPercent", 100),
        })
    if action == "transpose":
        return daw.call("midi.transpose", {
            "trackId": params["trackId"],
            "clipId": params["clipId"],
            "semitones": params["semitones"],
        })
    if action == "delete_track":
        # Esta extension NO tiene permiso delete en su manifiesto: el
        # dispatcher debe denegarlo y aqui lo reportamos sin romper nada.
        try:
            daw.call("track.delete", {"trackId": params["trackId"]}, confirm=True)
            return {"deleted": True}
        except Exception as e:
            return {"deleted": False, "denied": True, "error": str(e)}
    return {"ok": False, "error": f"accion no soportada: {action}"}
