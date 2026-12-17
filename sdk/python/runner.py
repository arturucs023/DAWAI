#!/usr/bin/env python3
"""Ejecuta un script de usuario contra DAWAI (scripting integrado, Fase 4/2B.2).

Uso standalone:
    python runner.py <script.py> [--exe RUTA_DAW] [--allow read,edit,...]
                   [--actor NOMBRE] [--allow-dir RUTA]... [-- <args del script>]

Uso conectado a una sesion compartida del daemon:
    python runner.py <script.py> --pipe NOMBRE --token-file RUTA --session ID
                   --session-token-file RUTA [--resume-token-file RUTA]
                   [--label L] [--profile P] [-- <args del script>]

Inyecta en el script: daw (DawClient o SharedSessionClient), DawError,
DawClient y SharedSessionClient (ademas de SessionEventStream).
"""
import argparse
import pathlib
import sys
import traceback

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from dawai import DawClient, DawError, SessionEventStream, SharedSessionClient, find_daw_exe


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
    parser.add_argument("--pipe", default="dawai-core")
    parser.add_argument("--token-file", default=None)
    parser.add_argument("--session", default=None)
    parser.add_argument("--session-token-file", default=None)
    parser.add_argument("--resume-token-file", default=None)
    parser.add_argument("--label", default="script")
    parser.add_argument("--profile", default=None)
    args = parser.parse_args(argv)

    script_path = pathlib.Path(args.script)
    if not script_path.exists():
        print(f"script no encontrado: {script_path}", file=sys.stderr)
        return 2
    connected = bool(args.token_file or args.session or args.session_token_file)
    if connected:
        if not (args.token_file and args.session and args.session_token_file):
            print("modo conectado exige --token-file, --session y --session-token-file", file=sys.stderr)
            return 2
        daw = SharedSessionClient(pipe_name=args.pipe, token_file=args.token_file,
                                  session_id=args.session,
                                  session_token_file=args.session_token_file,
                                  resume_token_file=args.resume_token_file,
                                  label=args.label, profile=args.profile)
        try:
            daw.connect_and_attach()
        except DawError as e:
            print(f"DAW error [{e.code}]: {e.message}", file=sys.stderr)
            return 1
    else:
        perms = [p.strip() for p in args.allow.split(",") if p.strip()]
        daw = DawClient(exe=find_daw_exe(args.exe), permissions=perms, actor=args.actor,
                        allow_dirs=args.allow_dir, cwd=str(pathlib.Path.cwd()))
    old_argv = sys.argv
    sys.argv = [str(script_path)] + script_args
    try:
        code = pathlib.Path(script_path).read_text(encoding="utf-8")
        ns = {"__name__": "__main__", "__file__": str(script_path),
              "daw": daw, "DawError": DawError, "DawClient": DawClient,
              "SharedSessionClient": SharedSessionClient,
              "SessionEventStream": SessionEventStream}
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
        if connected:
            daw.disconnect()  # nunca cierra la sesion compartida
        else:
            daw.close()


if __name__ == "__main__":
    raise SystemExit(main())
