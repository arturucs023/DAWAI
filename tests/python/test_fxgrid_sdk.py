#!/usr/bin/env python3
"""Pruebas Fase 2B.6: FX Grid via SDK Python, CLI, API standalone y MCP.

Usa procesos reales dawai-core + daw.exe (serve/mcp); sin mocks. Verifica
catalogo/errores estructurados, grafo real, macros, automatizacion, presets,
persistencia v8 y rechazo v7 con perdida.
"""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from dawai import DawClient, DawError, SharedSessionClient  # noqa: E402

OK = 0
FAIL = 0


def check(cond, msg):
    global OK, FAIL
    if cond:
        OK += 1
    else:
        FAIL += 1
        print("FAIL:", msg, file=sys.stderr)


def find_exe_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("DAWAI_EXE_DIR")
    if env:
        return pathlib.Path(env)
    for rel in ("build/core-release/Release", "build/qt-release/Release", "build/Release"):
        p = ROOT / rel
        if (p / "dawai-core.exe").exists():
            return p
    return ROOT / "build" / "core-release" / "Release"


def mcp_rpc(proc, method, params, next_id):
    msg = {"jsonrpc": "2.0", "id": next_id, "method": method}
    if params is not None:
        msg["params"] = params
    proc.stdin.write(json.dumps(msg) + "\n")
    proc.stdin.flush()
    while True:
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError("MCP termino sin responder")
        obj = json.loads(line)
        if obj.get("id") == next_id:
            return obj


def mcp_tool(proc, name, args, next_id):
    res = mcp_rpc(proc, "tools/call", {"name": name, "arguments": args or {}}, next_id)["result"]
    text = (res.get("content") or [{}])[0].get("text", "")
    if res.get("isError"):
        try:
            payload = json.loads(text) if text.startswith("{") else {"error": text}
        except Exception:
            payload = {"error": text}
        return False, payload
    try:
        return True, res.get("structuredContent", json.loads(text) if text else None)
    except Exception:
        return True, text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe-dir", default=None)
    args = ap.parse_args()
    exe_dir = find_exe_dir(args.exe_dir)
    core_exe = exe_dir / "dawai-core.exe"
    daw_exe = exe_dir / "daw.exe"
    if not core_exe.exists() or not daw_exe.exists():
        print(f"faltan binarios en {exe_dir}", file=sys.stderr)
        return 2
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b6-py-"))
    pipe = "dawai-2b6-py-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    proc = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                             "--allow-dir", str(root)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    owner = sdk = reopen = standalone = mcp = None
    try:
        for _ in range(300):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists() and proc.poll() is None, "daemon token y proceso vivo")

        info = subprocess.run([str(daw_exe), "info"], capture_output=True, text=True, timeout=20)
        check(info.returncode == 0, "daw info retorna 0")
        inf = json.loads(info.stdout)
        check(inf["info"].get("formatVersion") == 8, "daw info formatVersion=8")
        tools = inf["capabilities"].get("tools", [])
        ftools = {t["name"] for t in tools if str(t.get("name", "")).startswith("fxgrid.")}
        check(len(tools) == 206, f"catalogo 206 comandos (actual {len(tools)})")
        check(len(ftools) == 26, f"26 comandos fxgrid.* (actual {len(ftools)})")
        for req in ("fxgrid.create", "fxgrid.add_node", "fxgrid.connect", "fxgrid.set_parameter",
                    "fxgrid.create_macro", "fxgrid.map_macro", "fxgrid.save_preset",
                    "fxgrid.load_preset", "fxgrid.validate", "fxgrid.inspect",
                    "fxgrid.get_latency", "fxgrid.get_levels"):
            check(req in ftools, f"{req} en catalogo")

        # --- API standalone: grafo real, render offline, preset ---
        standalone = DawClient(exe=str(daw_exe), allow_dirs=[str(root)])
        fx = standalone.call("fxgrid.create", {"trackId": 0, "name": "Master Grid", "instanceId": "fxgrid.master"})
        check(fx["id"] == "fxgrid.master" and fx["attached"] is True and fx["scope"] == "master",
              "standalone fxgrid.create master")
        cats = standalone.call("fxgrid.list_node_types", {"limit": 256})
        check(cats["total"] >= 55 and any(t["typeId"] == "fx.compressor" for t in cats["nodeTypes"]),
              "catalogo node types real")
        dt = standalone.call("fxgrid.describe_node_type", {"typeId": "fx.compressor"})
        check(dt["ok"] and dt["descriptor"]["runtimeAvailable"] is True and
              len(dt["descriptor"]["parameters"]) >= 6, "describe_node_type compresor")
        standalone.call("fxgrid.disconnect", {"instanceId": "fxgrid.master", "edgeId": "route.in.out"})
        standalone.call("fxgrid.add_node", {"instanceId": "fxgrid.master", "typeId": "fx.gain",
                                            "nodeId": "g", "params": {"gainDb": -6.0}})
        standalone.call("fxgrid.connect", {"instanceId": "fxgrid.master", "fromNode": "in", "fromPort": "out",
                                            "toNode": "g", "toPort": "in"})
        standalone.call("fxgrid.connect", {"instanceId": "fxgrid.master", "fromNode": "g", "fromPort": "out",
                                            "toNode": "out", "toPort": "in"})
        gp = standalone.call("fxgrid.get_parameter", {"instanceId": "fxgrid.master", "nodeId": "g",
                                                       "paramId": "gainDb"})
        check(abs(gp["parameter"]["real"] + 6.0) < 1e-9, "standalone get_parameter real -6")
        val = standalone.call("fxgrid.validate", {"instanceId": "fxgrid.master"})
        check(val["valid"] is True and val["errorCount"] == 0, "standalone validate")
        wav_path = root / "fx_standalone.wav"
        rr = standalone.call("render.offline", {"outputPath": str(wav_path), "endTick": 1920})
        check(wav_path.exists() and wav_path.stat().st_size > 44, "standalone render offline con FX Grid")
        standalone.call("fxgrid.save_preset", {
            "instanceId": "fxgrid.master", "path": str(root / "standalone.fxgrid.json"),
            "presetId": "preset.standalone", "name": "Standalone Gain"})
        check((root / "standalone.fxgrid.json").exists(), "standalone save_preset")
        standalone.close()
        standalone = None

        # --- SDK en sesion compartida ---
        owner = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="Py FX Owner")
        owner.create_session("FX Python", audio=False)
        sid = owner.session_id
        token = owner.issue_token("editor", "FX SDK")["token"]
        ro_token = owner.issue_token("restricted", "FX ReadOnly")["token"]
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token=token, label="FX SDK")
        sdk.connect_and_attach()
        check(sdk.actor and sdk.revision == 0, "SDK conectado")

        t1 = sdk.call("track.create", {"kind": "midi", "name": "Lead"})["id"]
        fx1 = sdk.call("fxgrid.create", {"trackId": t1, "name": "Lead FX", "instanceId": "fxgrid.1"})
        fxm = sdk.call("fxgrid.create", {"trackId": 0, "name": "Master FX", "instanceId": "fxgrid.2"})
        check(fx1["attached"] and fxm["scope"] == "master", "fxgrid.create pista + master")
        dup = sdk.request("fxgrid.create", {"trackId": t1, "instanceId": "fxgrid.1"})
        check(dup.get("ok") is False and dup["error"]["code"] == "CONFLICT", "instanceId duplicado rechazado")

        sdk.call("fxgrid.disconnect", {"instanceId": "fxgrid.1", "edgeId": "route.in.out"})
        g = sdk.call("fxgrid.add_node", {"instanceId": "fxgrid.1", "typeId": "fx.gain", "nodeId": "g",
                                         "params": {"gainDb": -6.0}})["node"]
        check(g["id"] == "g" and g["typeId"] == "fx.gain", "add_node gain")
        sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "in", "fromPort": "out",
                                     "toNode": "g", "toPort": "in"})
        sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "g", "fromPort": "out",
                                     "toNode": "out", "toPort": "in"})
        sp = sdk.call("fxgrid.set_parameter", {"instanceId": "fxgrid.1", "nodeId": "g",
                                               "paramId": "gainDb", "value": -12.0})
        check(sp["hotEligible"] is True and abs(sp["real"] + 12.0) < 1e-9, "set_parameter hot real")
        gp = sdk.call("fxgrid.get_parameter", {"instanceId": "fxgrid.1", "nodeId": "g", "paramId": "gainDb"})
        check(abs(gp["parameter"]["real"] + 12.0) < 1e-9 and
              abs(gp["parameter"]["normalized"] - ((-12.0 + 60.0) / 84.0)) < 1e-6, "get_parameter real/normalized")

        # Errores estructurados: puerto invalido, ciclo, feedback gain.
        badport = sdk.request("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "in",
                                                 "fromPort": "nope", "toNode": "g", "toPort": "in"})
        check(badport.get("ok") is False and badport["error"].get("details", {}).get("projectChanged") is False,
              "error estructurado con details.projectChanged=false")
        for nid in ("c1", "c2"):
            sdk.call("fxgrid.add_node", {"instanceId": "fxgrid.1", "typeId": "fx.gain", "nodeId": nid})
        sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "c1", "fromPort": "out",
                                     "toNode": "c2", "toPort": "in"})
        cyc = sdk.request("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "c2", "fromPort": "out",
                                             "toNode": "c1", "toPort": "in"})
        check(cyc.get("ok") is False and cyc["error"]["code"] == "GRAPH_CYCLE_NOT_ALLOWED", "ciclo rechazado")
        sdk.call("fxgrid.remove_node", {"instanceId": "fxgrid.1", "nodeId": "c1"})
        sdk.call("fxgrid.remove_node", {"instanceId": "fxgrid.1", "nodeId": "c2"})
        # Feedback explicito valido en mixer con cadena in->g->fmix->out + fmix.out->fmix.in2
        sdk.call("fxgrid.disconnect", {"instanceId": "fxgrid.1", "edgeId": "e.2"})
        sdk.call("fxgrid.add_node", {"instanceId": "fxgrid.1", "typeId": "fx.mixer", "nodeId": "fmix"})
        sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "g", "fromPort": "out",
                                     "toNode": "fmix", "toPort": "in1"})
        sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "fmix", "fromPort": "out",
                                     "toNode": "out", "toPort": "in"})
        fb = sdk.call("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "fmix", "fromPort": "out",
                                          "toNode": "fmix", "toPort": "in2", "feedback": True, "feedbackGain": 0.25})
        check(fb["connection"]["feedback"] is True and abs(fb["connection"]["feedbackGain"] - 0.25) < 1e-9,
              "feedback explicito aceptado")
        fbbad = sdk.request("fxgrid.connect", {"instanceId": "fxgrid.1", "fromNode": "fmix", "fromPort": "out",
                                               "toNode": "fmix", "toPort": "in2", "feedback": True,
                                               "feedbackGain": 2.0})
        check(fbbad.get("ok") is False and fbbad["error"]["code"] == "GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE",
              "feedbackGain fuera de rango")

        # Macros + automatizacion
        m = sdk.call("fxgrid.create_macro", {"instanceId": "fxgrid.1", "macroId": "macro.mix",
                                             "name": "Nivel"})["macro"]
        check(m["id"] == "macro.mix", "create_macro")
        sdk.call("fxgrid.map_macro", {"instanceId": "fxgrid.1", "macroId": "macro.mix",
                                       "nodeId": "g", "paramId": "gainDb",
                                       "minValue": -60.0, "maxValue": 0.0})
        for val, expected in ((0.0, -60.0), (0.5, -30.0), (1.0, 0.0)):
            sdk.call("fxgrid.set_macro", {"instanceId": "fxgrid.1", "macroId": "macro.mix", "value": val})
            real = sdk.call("fxgrid.get_parameter", {"instanceId": "fxgrid.1", "nodeId": "g",
                                                     "paramId": "gainDb"})["parameter"]["real"]
            check(abs(real - expected) < 1e-6, f"macro {val} -> gain {expected} (actual {real})")
        eff_id = next(e["id"] for e in sdk.call("track.get", {"trackId": t1})["effects"]
                      if e["kind"] == "fxgrid")
        lane = sdk.call("automation.create", {"trackId": t1, "target": "fxgridParam",
                                              "effectId": eff_id, "key": "g/gainDb"})
        sdk.call("automation.add_point", {"laneId": lane["id"], "tick": 0, "value": 0.25})
        mlane = sdk.call("automation.create", {"trackId": t1, "target": "fxgridMacro",
                                               "effectId": eff_id, "key": "macro.mix"})
        sdk.call("automation.add_point", {"laneId": mlane["id"], "tick": 0, "value": 0.75})
        inside = sdk.call("fxgrid.describe", {"instanceId": "fxgrid.1"})
        check(inside["valid"] is True and inside["graph"]["pdcEnabled"] is True and
              len(inside["macros"]) == 1, "describe grafo + macros")

        # Inspeccion / latencia
        lat = sdk.call("fxgrid.get_latency", {"instanceId": "fxgrid.1", "sampleRate": 48000})
        check(lat["outputLatencySamples"] == 0 and lat["pdcEnabled"] is True, "get_latency base")
        insp = sdk.call("fxgrid.inspect", {"instanceId": "fxgrid.1"})
        check(insp["valid"] is True and insp["plan"]["expandedNodeCount"] >= 4 and insp.get("acousticFingerprint"),
              "inspect plan compilado")
        lv = sdk.call("fxgrid.get_levels", {"instanceId": "fxgrid.1"})
        check(lv.get("available") is False and lv.get("instanceId") == "fxgrid.1",
              "get_levels honesto sin motor")

        # Visual metadata + simulate + expectedRevision + opId + batch rollback
        rev = owner.snapshot()["revision"]
        sim = sdk.request("fxgrid.update_node_metadata", {"instanceId": "fxgrid.1", "nodeId": "g", "x": 50.0},
                          simulate=True)
        check(sim.get("ok") and sim["result"]["simulated"] is True and owner.snapshot()["revision"] == rev,
              "simulate metadata visual")
        md = sdk.call("fxgrid.update_node_metadata", {"instanceId": "fxgrid.1", "nodeId": "g", "x": 123.0,
                                                      "y": 45.0, "color": "#FF8F2B"})
        check(md["visualOnly"] is True and md["node"]["metadata"]["ui"]["x"] == 123.0, "metadata visual")
        stale = sdk.request("fxgrid.set_bypass", {"instanceId": "fxgrid.1", "bypass": True},
                            expected_revision=0)
        check(stale.get("ok") is False and stale["error"]["code"] == "STALE_REVISION", "STALE_REVISION")
        r1 = sdk.request("fxgrid.set_bypass", {"instanceId": "fxgrid.1", "bypass": True}, op_id="op-fx-bypass")
        rev1 = owner.snapshot()["revision"]
        r2 = sdk.request("fxgrid.set_bypass", {"instanceId": "fxgrid.1", "bypass": True}, op_id="op-fx-bypass")
        check(r1.get("ok") and r2.get("ok") and r2.get("idempotentReplay") is True and
              owner.snapshot()["revision"] == rev1, "opId replay idempotente")
        sdk.call("history.undo")
        check(sdk.call("fxgrid.describe", {"instanceId": "fxgrid.1"})["bypass"] is False, "undo restaura bypass")
        sdk.call("history.redo")
        check(sdk.call("fxgrid.describe", {"instanceId": "fxgrid.1"})["bypass"] is True, "redo reaplica bypass")
        sdk.call("fxgrid.set_bypass", {"instanceId": "fxgrid.1", "bypass": False})
        rev_b = owner.snapshot()["revision"]
        bad = sdk.request("system.batch", {"commands": [
            {"command": "fxgrid.add_node", "params": {"instanceId": "fxgrid.1", "typeId": "fx.gain", "nodeId": "tx"}},
            {"command": "fxgrid.connect", "params": {"instanceId": "fxgrid.1", "fromNode": "in",
                                                      "fromPort": "out", "toNode": "tx", "toPort": "bad"}},
        ]})
        check(bad.get("ok") is False and owner.snapshot()["revision"] == rev_b, "batch fallido no muta")
        nodes_now = [n["id"] for n in sdk.call("fxgrid.describe", {"instanceId": "fxgrid.1"})["graph"]["nodes"]]
        check("tx" not in nodes_now, "batch fallido revierte nodo")

        # Permisos de perfil restricted/read
        ro = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                 session_token=ro_token, label="FX RO")
        ro.connect_and_attach()
        denied = ro.request("fxgrid.add_node", {"instanceId": "fxgrid.1", "typeId": "fx.gain", "nodeId": "ro"})
        check(denied.get("ok") is False and denied["error"]["code"] == "PERMISSION_DENIED", "read-only no muta")
        allowed = ro.call("fxgrid.describe", {"instanceId": "fxgrid.1"})
        check(allowed["valid"] is True, "read-only describe ok")
        ro.disconnect()
        ro = None

        # Presets + v8 + rechazo v7 + reapertura
        preset_path = root / "lead.fxgrid.json"
        spx = sdk.call("fxgrid.save_preset", {"instanceId": "fxgrid.1", "path": str(preset_path),
                                              "presetId": "preset.leadfx", "name": "Lead FX",
                                              "description": "test", "category": "Test"})
        check(spx["presetId"] == "preset.leadfx" and preset_path.exists(), "save_preset")
        pdoc = json.loads(preset_path.read_text(encoding="utf-8"))
        check(pdoc["schemaVersion"] == 1 and pdoc["compatibility"]["fxGridSchemaVersion"] == 1 and
              pdoc["dependencies"] == [], "preset versionado schema 1")
        dup_save = sdk.request("fxgrid.save_preset", {"instanceId": "fxgrid.1", "path": str(preset_path)})
        check(dup_save.get("ok") is False and dup_save["error"]["code"] == "FILE_EXISTS",
              "save_preset no sobrescribe sin overwrite")
        t2 = sdk.call("track.create", {"kind": "audio", "name": "Loaded"})["id"]
        loaded = sdk.call("fxgrid.load_preset", {"path": str(preset_path), "trackId": t2, "name": "Copy"})
        check(loaded["loadedPresetId"] == "preset.leadfx" and loaded["attached"] is True, "load_preset nueva instancia")
        ldesc = sdk.call("fxgrid.describe", {"instanceId": loaded["id"]})
        check(ldesc["graph"]["nodeCount"] == inside["graph"]["nodeCount"] and len(ldesc["macros"]) == 1 and
              any(c["feedback"] is True for c in ldesc["graph"]["connections"]), "preset restaura grafo/feedback/macros")

        proj_path = root / "fxgrid_v8.daw.json"
        sv = sdk.call("project.save", {"path": str(proj_path), "pretty": True})
        check(sv["formatVersion"] == 8 and proj_path.exists(), "project.save v8")
        raw = json.loads(proj_path.read_text(encoding="utf-8"))
        pj = raw["project"]
        check(len(pj.get("fxGrids", [])) == 3 and len(pj.get("masterEffects", [])) == 1,
              "v8 contiene fxGrids y masterEffects")
        lossy = root / "lossy_v7.daw.json"
        rej = sdk.request("project.save", {"path": str(lossy), "formatVersion": 7})
        check(rej.get("ok") is False and rej["error"]["code"] == "UNSUPPORTED" and not lossy.exists(),
              "v7 forzado con FX Grid rechazado UNSUPPORTED")
        reopen_path = root / "fxgrid_v8_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        reopen = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="FX Reopen")
        reopen.connect()
        reopen.create_session("FX Reopen", audio=False)
        reopen.call("project.load", {"path": str(reopen_path)})
        rl = reopen.call("fxgrid.list", {"limit": 64})
        check(rl["total"] == 3, "reapertura v8 conserva 3 FX Grid")
        rd = reopen.call("fxgrid.describe", {"instanceId": "fxgrid.1"})
        check(rd["valid"] is True and len(rd["macros"]) == 1 and rd["bypass"] is False,
              "reapertura v8 describe FX valido")
        reopen.close_session()
        reopen.disconnect()
        reopen = None

        # --- MCP conectado ---
        sess_tok_path = root / "mcp_fx.token"
        issued = owner.issue_token("editor", "FX MCP")["token"]
        sess_tok_path.write_text(issued, encoding="utf-8")
        mcp = subprocess.Popen([str(daw_exe), "mcp", "--connect", "--pipe", pipe,
                                "--token-file", str(token_file), "--session", sid,
                                "--session-token-file", str(sess_tok_path), "--label", "FX MCP"],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
        init = mcp_rpc(mcp, "initialize", {"protocolVersion": "2025-03-26"}, 1)
        check(bool((init.get("result") or {}).get("serverInfo")), "MCP initialize")
        mcp.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
        mcp.stdin.flush()
        tl = mcp_rpc(mcp, "tools/list", {}, 2)
        names = {t["name"] for t in (tl.get("result") or {}).get("tools", [])}
        check("fxgrid.create" in names and "fxgrid.add_node" in names and "fxgrid.set_parameter" in names and
              "fxgrid.get_latency" in names, "MCP tools/list expone fxgrid.*")
        okd, desc_mcp = mcp_tool(mcp, "fxgrid.describe", {"instanceId": "fxgrid.1"}, 3)
        check(okd and desc_mcp["valid"] is True and desc_mcp["graph"]["nodeCount"] >= 4, "MCP fxgrid.describe")
        okp, param_mcp = mcp_tool(mcp, "fxgrid.set_parameter", {"instanceId": "fxgrid.1", "nodeId": "g",
                                                                "paramId": "gainDb", "value": -9.0}, 4)
        check(okp and abs(param_mcp["real"] + 9.0) < 1e-9, "MCP fxgrid.set_parameter")
        oke, err_mcp = mcp_tool(mcp, "fxgrid.add_node", {"instanceId": "fxgrid.1", "typeId": "fx.nope"}, 5)
        check(not oke and "FXGRID_UNKNOWN_NODE_TYPE" in json.dumps(err_mcp), "MCP error estructurado")
        okv, val_mcp = mcp_tool(mcp, "fxgrid.validate", {"instanceId": "fxgrid.1"}, 6)
        check(okv and val_mcp["valid"] is True, "MCP fxgrid.validate")
        mcp.stdin.close()
        mcp.wait(timeout=8)
        mcp = None

        try:
            sdk.close_session()
        except DawError as exc:
            check(exc.code == "PERMISSION_DENIED", "editor no cierra sesion")
        sdk.disconnect()
        sdk = None
        owner.close_session()
        owner.disconnect()
        owner = None
        closer = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="closer")
        closer.connect()
        closer._meta("daemon.shutdown")
        closer.disconnect()
        try:
            proc.wait(timeout=8)
        except Exception:
            pass
        check(proc.poll() is not None, "daemon apagado")
        print(f"FASE 2B.6 PYTHON FXGRID OK={OK} FAIL={FAIL}")
        return 0 if FAIL == 0 else 1
    except Exception as exc:
        import traceback
        traceback.print_exc()
        print(f"FASE 2B.6 PYTHON FXGRID EXCEPTION: {exc}", file=sys.stderr)
        return 1
    finally:
        for obj in (standalone, reopen, sdk, owner):
            try:
                if obj is not None:
                    obj.disconnect()
            except Exception:
                pass
        for p in (mcp, proc):
            try:
                if p is not None and p.poll() is None:
                    p.kill()
            except Exception:
                pass
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
