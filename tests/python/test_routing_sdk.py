#!/usr/bin/env python3
"""Pruebas Fase 2B.5: Routing Graph via SDK Python, CLI, API standalone y MCP.

Usa procesos reales dawai-core + daw.exe/serve/mcp; sin mocks. Verifica
comandos routing.*, errores estructurados, batch atomico, undo/redo, simulate,
expectedRevision/opId, guardado v8, rechazo de v7 con perdida y reapertura.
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
    root = pathlib.Path(tempfile.mkdtemp(prefix="dawai-2b5-py-"))
    pipe = "dawai-2b5-py-" + os.urandom(4).hex()
    token_file = root / "daemon.token"
    proc = subprocess.Popen([str(core_exe), "--pipe", pipe, "--token-file", str(token_file),
                             "--allow-dir", str(root)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    owner = sdk = reopen = standalone = None
    mcp = None
    try:
        for _ in range(300):
            if token_file.exists() and token_file.read_text().strip():
                break
            time.sleep(0.02)
        check(token_file.exists() and proc.poll() is None, "daemon token y proceso vivo")

        # --- CLI info: 180 comandos (164 historicos + 16 routing.*), v8 ---
        info = subprocess.run([str(daw_exe), "info"], capture_output=True, text=True, timeout=20)
        check(info.returncode == 0, "daw info retorna 0")
        inf = json.loads(info.stdout)
        check(inf["info"].get("formatVersion") == 8, "daw info formatVersion=8")
        tools = inf["capabilities"].get("tools", [])
        rtools = {t["name"] for t in tools if str(t.get("name", "")).startswith("routing.")}
        check(len(tools) == 180, f"catalogo 180 comandos (actual {len(tools)})")
        check(len(rtools) == 16, f"16 comandos routing.* (actual {len(rtools)})")
        check("routing.connect" in rtools and "routing.get_levels" in rtools,
              "routing.connect/get_levels en catalogo")

        # --- API standalone via daw serve --no-audio ---
        standalone = DawClient(exe=str(daw_exe), allow_dirs=[str(root)])
        st_desc = standalone.call("routing.describe")
        check(st_desc["routing"]["nodeCount"] == 1 and st_desc["routing"]["nodes"][0]["id"] == "master",
              "standalone routing.describe inicial solo master")
        st_tid = standalone.call("track.create", {"kind": "midi", "name": "Standalone"})["id"]
        st_desc2 = standalone.call("routing.describe")
        check(st_desc2["routing"]["nodeCount"] == 2 and
              any(n["id"] == f"track.{st_tid}" for n in st_desc2["routing"]["nodes"]),
              "standalone track.create agrega nodo routing")
        standalone.close()
        standalone = None

        # --- SDK en sesion compartida ---
        owner = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="Py Owner")
        owner.create_session("Routing Python", audio=False)
        sid = owner.session_id
        token = owner.issue_token("editor", "Routing SDK")["token"]
        sdk = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), session_id=sid,
                                  session_token=token, label="Routing SDK")
        sdk.connect_and_attach()
        check(sdk.actor and sdk.revision == 0, "SDK conectado con identidad y revision inicial")

        desc = sdk.call("routing.describe")
        check(desc["routing"]["nodeCount"] == 1 and desc["valid"] is True,
              "describe inicial valido (master)")
        check(desc["routing"]["capabilities"]["busToBus"] is True and
              desc["routing"]["capabilities"]["audioFeedback"] is False,
              "capabilities routing 2B.5")

        t1 = sdk.call("track.create", {"kind": "midi", "name": "Lead"})["id"]
        t2 = sdk.call("track.create", {"kind": "midi", "name": "Drums"})["id"]
        bus = sdk.call("routing.create_bus", {"name": "Bus"})["id"]
        ret = sdk.call("routing.create_return", {"name": "Return"})["id"]
        send = sdk.call("routing.connect", {
            "sourceNodeId": f"track.{t1}", "targetNodeId": f"return.{ret}",
            "kind": "send", "sendMode": "pre_fader", "gainDb": -6.0,
            "connectionId": "send.lead.return"})["connection"]
        check(send["id"] == "send.lead.return" and send["sendMode"] == "pre_fader",
              "routing.connect send pre-fader canonico")
        comp = sdk.call("effects.add", {"trackId": t1, "kind": "compressor"})["id"]
        sc = sdk.call("routing.connect", {
            "sourceNodeId": f"track.{t2}", "targetNodeId": f"track.{t1}",
            "kind": "sidechain", "targetEffectId": comp,
            "connectionId": "sidechain.drums.lead"})["connection"]
        check(sc["id"] == "sidechain.drums.lead" and sc["targetEffectId"] == comp,
              "routing.connect sidechain a compressor")
        desc = sdk.call("routing.describe")
        check(desc["routing"]["nodeCount"] == 5 and desc["routing"]["connectionCount"] == 6,
              "describe: 5 nodos / 6 conexiones")
        val = sdk.call("routing.validate")
        check(val["valid"] is True and val["errorCount"] == 0, "validate sin errores")

        # Error estructurado de ciclo con detalles y sin mutar.
        rev0 = owner.snapshot()["revision"]
        err = sdk.request("routing.connect", {
            "sourceNodeId": f"bus.{bus}", "targetNodeId": f"track.{t1}",
            "kind": "direct", "replaceDirect": True})
        check(err.get("ok") is False and err["error"]["code"] == "ROUTING_INVALID_TARGET",
              "direct a pista rechazado")
        err2 = sdk.request("routing.connect", {
            "sourceNodeId": "master", "targetNodeId": f"bus.{bus}", "kind": "direct"})
        check(err2.get("ok") is False and err2["error"]["code"] == "ROUTING_INVALID_SOURCE",
              "master como origen rechazado")
        # Ciclo real: bus -> return? return default -> master, bus default -> master;
        # crear bus2 y conectar bus -> bus2 -> bus.
        bus2 = sdk.call("routing.create_bus", {"name": "Bus2"})["id"]
        sdk.call("routing.connect", {"sourceNodeId": f"bus.{bus}", "targetNodeId": f"bus.{bus2}",
                                     "kind": "direct", "replaceDirect": True,
                                     "connectionId": "chain.bus.bus2"})
        rev_cycle = sdk.snapshot()["revision"]
        cyc = sdk.request("routing.connect", {
            "sourceNodeId": f"bus.{bus2}", "targetNodeId": f"bus.{bus}",
            "kind": "direct", "replaceDirect": True})
        check(cyc.get("ok") is False and cyc["error"]["code"] == "ROUTING_CYCLE_DETECTED",
              "ciclo detectado con ROUTING_CYCLE_DETECTED")
        det = cyc["error"].get("details") or {}
        check(isinstance(det.get("cyclePath"), list) and len(det["cyclePath"]) >= 3 and
              det.get("projectChanged") is False, "cyclePath y projectChanged en detalles")
        check(owner.snapshot()["revision"] == rev_cycle, "ciclo no incrementa revision")

        # Simulate, expectedRevision, opId replay, batch rollback.
        rev = owner.snapshot()["revision"]
        sim = sdk.request("routing.update_node_metadata",
                          {"nodeId": f"track.{t2}", "x": 77.0}, simulate=True)
        check(sim.get("ok") and (sim.get("result") or {}).get("simulated") is True,
              "simulate=true en metadata")
        check(owner.snapshot()["revision"] == rev, "simulate no incrementa revision")
        stale = sdk.request("routing.set_send_gain",
                            {"connectionId": "send.lead.return", "gainDb": -8.0}, expected_revision=0)
        check(stale.get("ok") is False and stale["error"]["code"] == "STALE_REVISION",
              "expectedRevision obsoleta -> STALE_REVISION")
        r1 = sdk.request("routing.update_node_metadata",
                         {"nodeId": f"track.{t2}", "group": "g1"}, op_id="op-meta-1")
        rev1 = owner.snapshot()["revision"]
        r2 = sdk.request("routing.update_node_metadata",
                         {"nodeId": f"track.{t2}", "group": "g1"}, op_id="op-meta-1")
        check(r1.get("ok") and rev1 == rev + 1, "opId primera ejecucion aplica y revisa +1")
        check(r2.get("ok") and r2.get("idempotentReplay") is True and
              owner.snapshot()["revision"] == rev1, "opId replay idempotente sin revision nueva")
        rev_b = owner.snapshot()["revision"]
        bad = sdk.request("system.batch", {"commands": [
            {"command": "routing.update_node_metadata",
             "params": {"nodeId": f"track.{t2}", "x": 999.0}},
            {"command": "routing.connect",
             "params": {"sourceNodeId": f"track.{t2}", "targetNodeId": f"track.{t2}", "kind": "direct"}},
        ]})
        check(bad.get("ok") is False and bad["error"]["code"] == "ROUTING_SELF_CONNECTION",
              "batch con auto-conexion falla con codigo estructurado")
        check(owner.snapshot()["revision"] == rev_b, "batch fallido no incrementa revision")
        d2 = sdk.call("routing.describe", {"nodeId": f"track.{t2}"})
        n2 = next(n for n in d2["routing"]["nodes"] if n["id"] == f"track.{t2}")
        check(n2["metadata"]["ui"].get("x", 0) != 999.0, "batch fallido revierte primer cambio")

        # Undo / redo.
        sdk.call("routing.set_send_gain", {"connectionId": "send.lead.return", "gainDb": -9.0})
        sdk.call("history.undo")
        conn = next(c for c in sdk.call("routing.describe")["routing"]["connections"]
                    if c["id"] == "send.lead.return")
        check(abs(conn["gainDb"] + 6.0) < 1e-9, "undo restaura gain -6")
        sdk.call("history.redo")
        conn = next(c for c in sdk.call("routing.describe")["routing"]["connections"]
                    if c["id"] == "send.lead.return")
        check(abs(conn["gainDb"] + 9.0) < 1e-9, "redo restaura gain -9")

        # V8 save + rechazo v7 lossy + reopen en sesion nueva.
        snap_before = owner.snapshot()
        proj_path = root / "routing_py.daw.json"
        sv = sdk.call("project.save", {"path": str(proj_path), "pretty": True})
        check(sv.get("formatVersion") == 8 and proj_path.exists(), "project.save automatico v8")
        raw = proj_path.read_text(encoding="utf-8")
        doc = json.loads(raw)
        pj = doc.get("project", {})
        check(doc.get("formatVersion") == 8 and len(pj["routing"]["nodes"]) == 6 and
              len(pj["routing"]["connections"]) == 7, "v8 contiene routing 6 nodos / 7 conexiones")
        check('"sends"' not in raw and "sidechainTrackId" not in raw,
              "v8 no persiste proyecciones legacy duplicadas")
        lossy_path = root / "lossy_py.daw.json"
        rej = sdk.request("project.save", {"path": str(lossy_path), "formatVersion": 7})
        check(rej.get("ok") is False and rej["error"]["code"] == "UNSUPPORTED" and
              not lossy_path.exists(), "v7 forzado con perdida rechazado sin escribir archivo")
        reopen_path = root / "routing_py_reopen.daw.json"
        shutil.copy2(proj_path, reopen_path)
        reopen = SharedSessionClient(pipe_name=pipe, token_file=str(token_file), label="Py Reopen")
        reopen.connect()
        reopen.create_session("Reopen Python", audio=False)
        reopen.call("project.load", {"path": str(reopen_path)})
        rd = reopen.call("routing.describe")
        check(rd["routing"]["nodeCount"] == 6 and rd["routing"]["connectionCount"] == 7 and
              rd["valid"] is True, "reapertura v8 conserva routing valido")
        rs = reopen.snapshot()["project"]
        check(len(rs.get("tracks", [])) == 5, "reapertura v8: 5 pistas (3 + bus + return)")
        lead_r = next(t for t in rs["tracks"] if t["id"] == t1)
        comp_r = next(e for e in lead_r["effects"] if e["id"] == comp)
        check(comp_r.get("params", {}).get("sidechainTrackId") == t2,
              "proyeccion sidechainTrackId reconstruida en memoria")
        reopen.close_session()
        reopen.disconnect()
        reopen = None

        # --- MCP conectado: tools/list + routing.describe + error estructurado ---
        sess_tok_path = root / "mcp.session.token"
        issued = owner.issue_token("editor", "MCP Python")["token"]
        sess_tok_path.write_text(issued, encoding="utf-8")
        mcp = subprocess.Popen([str(daw_exe), "mcp", "--connect", "--pipe", pipe,
                                "--token-file", str(token_file), "--session", sid,
                                "--session-token-file", str(sess_tok_path), "--label", "MCP Python"],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
        init = mcp_rpc(mcp, "initialize", {"protocolVersion": "2025-03-26"}, 1)
        check(bool((init.get("result") or {}).get("serverInfo")), "MCP initialize ok")
        mcp.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
        mcp.stdin.flush()
        tl = mcp_rpc(mcp, "tools/list", {}, 2)
        names = {t["name"] for t in (tl.get("result") or {}).get("tools", [])}
        check("routing.connect" in names and "routing.inspect" in names and "routing.get_levels" in names,
              "MCP tools/list expone routing.*")
        ok_d, desc_mcp = mcp_tool(mcp, "routing.describe", {}, 3)
        check(ok_d and desc_mcp["routing"]["nodeCount"] == 6, "MCP routing.describe")
        ok_s, sim_mcp = mcp_tool(mcp, "routing.update_node_metadata",
                                 {"nodeId": f"track.{t2}", "x": 12.0}, 4)
        # sin extra simulate: muta; usar tools/call params simulate no es estandar JSON-RPC base;
        # verificamos comando real.
        check(ok_s and sim_mcp["node"]["metadata"]["ui"]["x"] == 12.0, "MCP routing.update_node_metadata")
        ok_e, err_mcp = mcp_tool(mcp, "routing.connect", {
            "sourceNodeId": f"track.{t2}", "targetNodeId": f"track.{t2}", "kind": "direct"}, 5)
        check(not ok_e and "ROUTING_SELF_CONNECTION" in json.dumps(err_mcp),
              "MCP propaga error estructurado")
        mcp.stdin.close()
        mcp.wait(timeout=8)
        mcp = None

        # Cierre ordenado (el editor no puede cerrar la sesion; solo el owner).
        try:
            sdk.close_session()
        except DawError as exc:
            check(exc.code == "PERMISSION_DENIED", "editor no puede cerrar sesion (PERMISSION_DENIED)")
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
        print(f"FASE 2B.5 PYTHON ROUTING OK={OK} FAIL={FAIL}")
        return 0 if FAIL == 0 else 1
    except Exception as exc:
        import traceback
        traceback.print_exc()
        print(f"FASE 2B.5 PYTHON ROUTING EXCEPTION: {exc}", file=sys.stderr)
        return 1
    finally:
        for obj in (standalone, reopen):
            try:
                if obj is not None:
                    obj.close_session()
            except Exception:
                pass
            try:
                if obj is not None:
                    obj.disconnect()
            except Exception:
                pass
        for obj in (sdk, owner):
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
