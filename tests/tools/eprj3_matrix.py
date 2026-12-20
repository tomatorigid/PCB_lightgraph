#!/usr/bin/env python3
"""导出矩阵：对多种导出配置各导出一次 .eprj3，并用两套校验器检查。

为什么要单独有这个脚本：应用内冒烟只覆盖一种配置，而导出格式的分支很多
（普通 / 白阻焊 / 圆角+孔 / 喷锡 / OSP / 彩色丝印 / LED 灯条 / 双面 / 双面+彩丝）。
这些分支产出的图元类型不同（IMAGE / PAD / POLY@13 / OBJ+BLOB），
任何一条分支少写字段都只会在对应配置下暴露——第 53 轮缺 `folder` 就是全配置共有的，
而若某缺陷只影响 LED 分支，单配置冒烟永远发现不了。

用法：
    python tests/tools/eprj3_matrix.py [--port 18765] [--keep]

前置：应用已启动并监听 MCP 端口（见 README 的自动化开关）。
校验器：validate_eprj3.py（自洽+身份闭合）与 official_validate_source.js（官方 Schema，需 node）。
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.dirname(os.path.abspath(__file__))
# 素材位置随构建目录而变：扫描 <仓库>/build-*/ 与仓库根，找到哪个用哪个（启动时打印，避免用错）。
def _asset_candidates():
    cands = []
    for name in sorted(os.listdir(ROOT)):
        d = os.path.join(ROOT, name)
        if name.startswith("build-") and os.path.isdir(d):
            cands.append(os.path.join(d, "real-assets"))
    cands.append(os.path.join(ROOT, "real-assets"))
    return cands
OUT = os.path.join(ROOT, "eprj3-matrix")

_seq = [0]


def rpc(base, method, params=None, timeout=600):
    _seq[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": _seq[0], "method": method,
                       "params": params or {}}).encode()
    req = urllib.request.Request(base, body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))["result"]


def tool(base, name, **args):
    r = rpc(base, "tools/call", {"name": name, "arguments": args})
    return json.loads(next(c["text"] for c in r["content"] if c["type"] == "text"))


def wait_idle(base, limit=300):
    t0 = time.time()
    while time.time() - t0 < limit:
        if not tool(base, "app_state").get("animationRunning"):
            return True
        time.sleep(0.05)
    return False


def set_ctl(base, cid, value):
    """设置控件；失败要显式报错，不能静默跳过后当成"配置已生效"。"""
    r = tool(base, "ui_act", id=cid, action="set", value=value, durationMs=0)
    if not r.get("ok"):
        raise RuntimeError(f"设置 {cid}={value!r} 失败: {r.get('error')}")
    wait_idle(base)
    return r


def export(base, name):
    d = os.path.join(OUT, name)
    r = tool(base, "eprj3_export", directory=d, projectName=name)
    if not r.get("ok"):
        raise RuntimeError(f"导出 {name} 失败: {r.get('error')}")
    proj = os.path.join(d, name)
    return proj


# 每个配置：先 project_open 复位到已知状态，再按需设置选项。
CONFIGS = [
    ("plain",        dict(open={}),                 dict()),
    ("white_mask",   dict(open={}),                 dict(maskColor="白色")),
    ("rounded_hole", dict(open={}),                 dict(cornerRadius=12, holeEnable=True)),
    ("finish_hasl",  dict(open={}),                 dict(surfaceFinish="喷锡 (银色)")),
    ("finish_osp",   dict(open={}),                 dict(surfaceFinish="OSP (玫瑰金)")),
    ("color_silk",   dict(open={}),                 dict(silkMode=1)),
    ("led5",         dict(open={}),                 dict(_led=True)),
    ("double",       dict(open=dict(artMode="double_sided", back=True)), dict()),
    ("double_color", dict(open=dict(artMode="double_sided", back=True)), dict(silkMode=1)),
]


def find_assets():
    for d in _asset_candidates():
        if os.path.exists(os.path.join(d, "real_art.png")):
            return d
    raise RuntimeError("找不到 real_art.png，候选目录: " + ", ".join(_asset_candidates()))


def apply_open(base, spec, assets):
    art = os.path.join(assets, "real_art.png")
    if spec.get("back"):
        r = tool(base, "project_open", path=art,
                 backPath=os.path.join(assets, "real_art.jpg"),
                 artMode=spec.get("artMode", "backlit"))
    else:
        r = tool(base, "project_open", path=art)
    wait_idle(base)
    # 必须立刻校验：否则缺图会在后面才以“导出失败”的形式暴露，误导排查方向。
    st = tool(base, "app_state")
    if not r.get("ok") or not (st.get("sourceSize") or {}).get("width"):
        raise RuntimeError(f"打开素材失败: {r.get('error')}")


# 基线：每档都先复位到这套已知状态，否则上一档的设置会泄漏到下一档
# （实测过：color_silk 之后导出的 double 也带上了 OBJ+BLOB，两档记录数完全相同）。
# 顺序有意义：彩丝模式下 combo_surfaceFinish 被禁用，必须先退出彩丝再设工艺。
BASELINE = dict(silkMode=0, surfaceFinish="沉金 (金黄色)", maskColor="蓝色",
                cornerRadius=0, holeEnable=False)


def apply_options(base, opts):
    if opts.get("_led"):
        tool(base, "ui_act", id="QGroupBox_4", action="expand", durationMs=0)
        wait_idle(base)
        set_ctl(base, "lightEnable", True)
        set_ctl(base, "autoLedSense", 5)
        tool(base, "ui_act", id="btnAutoLed", action="click", durationMs=0)
        wait_idle(base)
        time.sleep(0.5)
        n = (tool(base, "app_state").get("leds") or {}).get("count")
        if not n:
            raise RuntimeError("自动布灯后灯条数为 0，LED 分支实际未被覆盖")
        return
    for cid, value in opts.items():
        set_ctl(base, cid, value)


def run_self_validator(proj):
    r = subprocess.run([sys.executable, os.path.join(TOOLS, "validate_eprj3.py"), proj],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    tail = [l for l in (r.stdout or "").strip().splitlines() if l.startswith(("RESULT", "FAIL"))]
    return r.returncode == 0, " | ".join(tail[:2])


def run_official(proj):
    official = os.path.join(TOOLS, "official_validate_source.js")
    node = shutil.which("node")
    epcb2 = os.path.join(proj, "pcb", "PCB1.epcb2")
    if not node or not os.path.exists(official) or not os.path.exists(epcb2):
        return None, "skipped (no node)"
    r = subprocess.run([node, official, epcb2], capture_output=True,
                       text=True, encoding="utf-8", errors="replace")
    first = (r.stdout or "").strip().splitlines()
    return r.returncode == 0, (first[0][:110] if first else "no output")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18765)
    ap.add_argument("--keep", action="store_true", help="保留导出目录（默认保留，便于排查）")
    args = ap.parse_args()
    base = f"http://127.0.0.1:{args.port}/mcp"

    rpc(base, "initialize", {"protocolVersion": "2025-03-26"})
    _seq[0] = 0
    if not args.keep:
        shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT, exist_ok=True)

    assets = find_assets()
    print(f"assets: {assets}")

    rows = []
    fails = []
    for name, open_spec, opts in CONFIGS:
        try:
            apply_open(base, open_spec["open"], assets)
            apply_options(base, BASELINE)   # 先复位，再施加本档选项
            apply_options(base, opts)
            proj = export(base, name)
            ok_self, msg_self = run_self_validator(proj)
            ok_off, msg_off = run_official(proj)
            recs = open(os.path.join(proj, "pcb", "PCB1.epcb2"), "rb").read().count(b"||")
            ok = ok_self and (ok_off is not False)
            rows.append((name, recs, ok_self, ok_off, ok))
            if not ok:
                fails.append((name, msg_self, msg_off))
            print(f"{'PASS' if ok else 'FAIL'}  {name:14s} records={recs:3d} "
                  f"self={'ok' if ok_self else 'FAIL'} official={msg_off}")
        except Exception as e:
            rows.append((name, 0, False, False, False))
            fails.append((name, str(e), ""))
            print(f"FAIL  {name:14s} {e}")

    print()
    passed = sum(1 for r in rows if r[4])
    print(f"MATRIX: {passed}/{len(rows)} configurations passed")
    for name, m1, m2 in fails:
        print(f"  {name}: self={m1} official={m2}")
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
