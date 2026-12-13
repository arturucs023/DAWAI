#!/usr/bin/env python3
"""Ejecuta un script de usuario contra DAWAI (scripting integrado, Fase 4).

Uso:
    python runner.py <script.py> [--exe RUTA_DAW] [--allow read,edit,...]
                   [--actor NOMBRE] [--allow-dir RUTA]... [-- <args del script>]

Inyecta en el script: daw (DawClient), DawError y DawClient.
Los permisos los impone el proceso `daw serve` (--allow), no el script:
un script no puede concederse permisos que el runner no le haya dado.
"""
import argparse
import pathlib
import sys
import traceback

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from dawai import DawClient, DawError, find_daw_exe


def main():
    argv = sys.argv[1:]
    script_args = []
    if "--" in argv:
        i = argv.index("--")
        script_args = argv[i + 1:]
        argv = argv[:i]
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("script")
    parser.add_argument("--exe", default=None)
    parser.add_argument("--allow", default="read,edit,export,file")
    parser.add_argument("--actor", default="script")
    parser.add_argument("--allow-dir", action="append", default=[])
    args = parser.parse_args(argv)

    script_path = pathlib.Path(args.script)
    if not script_path.exists():
        print(f"script no encontrado: {script_path}", file=sys.stderr)
        return 2
    perms = [p.strip() for p in args.allow.split(",") if p.strip()]
    daw = DawClient(exe=find_daw_exe(args.exe), permissions=perms, actor=args.actor,
                    allow_dirs=args.allow_dir, cwd=str(pathlib.Path.cwd()))
    old_argv = sys.argv
    sys.argv = [str(script_path)] + script_args
    try:
        code = pathlib.Path(script_path).read_text(encoding="utf-8")
        ns = {"__name__": "__main__", "__file__": str(script_path),
              "daw": daw, "DawError": DawError, "DawClient": DawClient}
        exec(compile(code, str(script_path), "exec"), ns)
        return 0
    except DawError as e:
        print(f"DAW error [{e.code}]: {e.message}", file=sys.stderr)
        return 1
    except Exception:
        traceback.print_exc()
        return 1
    finally:
        sys.argv = old_argv
        daw.close()


if __name__ == "__main__":
    raise SystemExit(main())
