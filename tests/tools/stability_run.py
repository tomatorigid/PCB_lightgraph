#!/usr/bin/env python3
"""长稳循环：反复开图 -> 调参 -> 图层导出 -> 定期保存/重开，观察内存与句柄是否增长。

用法：
    python tests/tools/stability_run.py [--port 18765] [--rounds 100] [--out DIR]

前置：应用已启动并监听 MCP 端口。素材从 build-v*/ 下的 real-assets、equiv-assets、
bench-assets 里按候选查找；找不到会直接报错而不是跳过（跳过会让"fails=0"失去意义）。
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

_ap = argparse.ArgumentParser()
_ap.add_argument("--port", type=int, default=18765)
_ap.add_argument("--rounds", type=int, default=100)
_ap.add_argument("--out", default=None, help="工作目录，默认 <仓库>/stability-work")
_ARGS = _ap.parse_args()
BASE = f"http://127.0.0.1:{_ARGS.port}/mcp"


def rpc(m, p=None, timeout=300):
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": m, "params": p or {}}).encode()
    req = urllib.request.Request(BASE, body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))["result"]


def tool(n, **a):
    r = rpc("tools/call", {"name": n, "arguments": a})
    return json.loads(next(c["text"] for c in r["content"] if c["type"] == "text"))


def wait(t=120):
    t0 = time.time()
    while time.time() - t0 < t:
        if not tool("app_state").get("animationRunning"):
            return True
    return False


def mem():
    """读工作集与句柄数。仅 Windows；其他平台返回 (None, None) 而不是伪造数字。"""
    if os.name != "nt":
        return None, None
    out = subprocess.check_output(
        ["powershell", "-NoProfile", "-Command",
         "$p=Get-Process PCB_lightgraph; '{0} {1}' -f $p.WorkingSet64,$p.HandleCount"],
        text=True).strip().split()
    return round(int(out[0]) / 1048576, 1), int(out[1])


def find_assets(rel_parts):
    """在 build-* 目录下找素材目录；找不到就抛错（不静默跳过）。"""
    for name in sorted(os.listdir(REPO)):
        if not name.startswith("build-"):
            continue
        d = os.path.join(REPO, name, rel_parts)
        if os.path.isdir(d):
            return d
    raise RuntimeError(f"找不到素材目录 {rel_parts}（在 {REPO}/build-*/ 下）")


def main():
    A = find_assets("real-assets")
    V = find_assets("equiv-assets")
    B = find_assets("bench-assets")
    W = _ARGS.out or os.path.join(REPO, "stability-work")
    print(f"assets: real={A}\n        equiv={V}\n        bench={B}\n        work={W}", flush=True)
    shutil.rmtree(W, ignore_errors=True)
    os.makedirs(W, exist_ok=True)
    imgs = [os.path.join(A, "real_art.png"), os.path.join(A, "real_art.jpg"),
            os.path.join(V, "eq_512.png"), os.path.join(V, "eq_1024.png")]
    missing = [p for p in imgs if not os.path.exists(p)]
    if missing:
        raise RuntimeError("素材缺失: " + ", ".join(missing))

    rpc("initialize", {"protocolVersion": "2025-03-26"})
    fails = []
    ROUNDS = _ARGS.rounds
    for i in range(ROUNDS):
        r = tool("project_open", path=imgs[i % 4])
        if not r.get("ok"):
            fails.append(("open", i, r.get("error")))
        wait()
        r = tool("ui_act", id="goldThreshold", action="set", value=30 + (i * 7) % 60, durationMs=0)
        if not r.get("ok"):
            fails.append(("act", i, r.get("error")))
        wait()
        d = os.path.join(W, "exp%d" % (i % 3))
        os.makedirs(d, exist_ok=True)
        e = tool("layers_export", directory=d)
        if not e.get("ok"):
            fails.append(("export", i, e.get("error")))
        if i % 10 == 0:
            p = os.path.join(W, "c.pcblg")
            s = tool("project_save", path=p)
            o = tool("project_open", path=p)
            if not s.get("ok"):
                fails.append(("save", i, s.get("error")))
            if not o.get("ok"):
                fails.append(("reload", i, o.get("error")))
            wait()
        if i == ROUNDS // 2:
            r = tool("project_open", path=os.path.join(B, "bench_4096.png"))
            if not r.get("ok"):
                fails.append(("open4096", i, r.get("error")))
            wait()
        sample = (0, ROUNDS // 4, ROUNDS // 2, 3 * ROUNDS // 4, ROUNDS - 1)
        if i in sample:
            ws, h = mem()
            print(f"cycle {i+1}: workingSetMiB={ws} handles={h}", flush=True)

    ws, h = mem()
    print(f"FINAL rounds={ROUNDS} fails={len(fails)} workingSetMiB={ws} handles={h} "
          f"alive={rpc('ping') == {}}")
    for f in fails[:8]:
        print(" FAIL", f)
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
