#!/usr/bin/env python3
"""Ejecuta una acción de una extensión (host de la Fase 4).

Uso:
    python run_extension.py --entry entry.py --action accion \
        --params params.json --exe daw.exe --allow read,edit --actor extension:id

Imprime una línea `RESULT_JSON: {...}` con {"ok": true, "result": ...}
o {"ok": false, "error": "..."}. La extensión recibe (action, params, daw)
donde daw es un DawClient con SOLO los permisos declarados en su manifiesto
(impuestos por `daw serve --allow`), nunca los del llamante si son menores.
"""
import argparse
import importlib.util
import json
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from dawai import DawClient, DawError, find_daw_exe


def emit(obj):
    print("RESULT_JSON: " + json.dumps(obj), flush=True)


def main():
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--entry", required=True)
    parser.add_argument("--action", required=True)
    parser.add_argument("--params", required=True)
    parser.add_argument("--exe", default=None)
    parser.add_argument("--allow", default="read")
    parser.add_argument("--actor", default="extension")
    parser.add_argument("--bridge-pipe", default=None)
    parser.add_argument("--bridge-token", default=None)
    args = parser.parse_args()

    try:
        params = json.loads(pathlib.Path(args.params).read_text(encoding="utf-8"))
    except Exception as e:
        emit({"ok": False, "error": f"params ilegibles: {e}"})
        return 1
    perms = [p.strip() for p in args.allow.split(",") if p.strip()]
    if args.bridge_pipe:
        daw = DawClient(permissions=perms, actor=args.actor,
                        bridge_pipe=args.bridge_pipe, bridge_token=args.bridge_token)
    else:
        daw = DawClient(exe=find_daw_exe(args.exe), permissions=perms, actor=args.actor)
    try:
        spec = importlib.util.spec_from_file_location("dawai_extension", args.entry)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        handle = getattr(mod, "handle", None)
        if not callable(handle):
            emit({"ok": False, "error": "la extension no define handle(action, params, daw)"})
            return 1
        result = handle(args.action, params, daw)
        emit({"ok": True, "result": result if result is not None else {}})
        return 0
    except DawError as e:
        emit({"ok": False, "error": f"{e.code}: {e.message}"})
        return 1
    except Exception as e:
        emit({"ok": False, "error": f"{type(e).__name__}: {e}"})
        return 1
    finally:
        daw.close()


if __name__ == "__main__":
    raise SystemExit(main())
