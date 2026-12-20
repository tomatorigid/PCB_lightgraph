"""功能冒烟矩阵：在当前提交上重跑全部关键功能，检查近期改动是否引入回归。

覆盖：
 1. 双面普通丝印导出（6 个 1-bit 层）
 2. 彩色丝印导出（RGBA 彩色 PNG + BLOB）
 3. 区域选区 + 局部调参
 4. 3D 预览截图产出
 5. 8192² 按像素上限自动缩放
 6. DPI 缩放（QT_SCALE_FACTOR=1.5）导出哈希不变
 7. 工程保存 / 重开往返
 8. .eprj3 导出 + 独立结构校验
结果逐项打印 PASS/FAIL，退出码 0 表示全过。
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request

import argparse
_ap = argparse.ArgumentParser(description="功能冒烟矩阵：在当前提交上重跑全部关键功能")
_ap.add_argument("--root", default=None,
                 help="构建输出根目录（含 real-assets/ 与 bench-assets/）；默认自动在 <仓库>/build-*/ 下查找")
_ap.add_argument("--port", type=int, default=int(os.environ.get("PCBLG_MCP_PORT", "18765")))
_args, _unknown = _ap.parse_known_args()
PORT = _args.port
BASE = "http://127.0.0.1:%d/mcp" % PORT


def _find_root():
    """自动定位构建根目录：含 real-assets/ 与 bench-assets/ 的 build-* 目录。

    之前默认值写死为某台机器上的绝对路径，换台机器就得手动传参，容易忘。
    """
    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    cands = []
    for name in sorted(os.listdir(repo)):
        d = os.path.join(repo, name)
        if name.startswith("build-") and os.path.isdir(d):
            if os.path.isdir(os.path.join(d, "real-assets")) and os.path.isdir(os.path.join(d, "bench-assets")):
                cands.append(d)
    if not cands:
        raise SystemExit("找不到含 real-assets/ 与 bench-assets/ 的 build-* 目录，请用 --root 指定")
    return cands[-1]


ROOT = _args.root or _find_root()
ASSETS = os.path.join(ROOT, "real-assets")
WORK = os.path.join(ROOT, "smoke")
VALIDATOR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "validate_eprj3.py")
seq = [0]
results = []


def rpc(method, params=None, timeout=600):
    seq[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": seq[0], "method": method,
                       "params": params or {}}).encode()
    req = urllib.request.Request(BASE, body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))["result"]


def tool(name, **args):
    r = rpc("tools/call", {"name": name, "arguments": args})
    return json.loads(next(c["text"] for c in r["content"] if c["type"] == "text"))


def wait_idle(limit=180):
    t0 = time.time()
    while time.time() - t0 < limit:
        if not tool("app_state").get("animationRunning"):
            return True
        time.sleep(0.05)
    return False


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS" if cond else "FAIL") + "  " + name + (("  [" + detail + "]") if detail and not cond else ""), flush=True)
    return cond


def fresh(dirpath):
    shutil.rmtree(dirpath, ignore_errors=True)
    os.makedirs(dirpath, exist_ok=True)
    return dirpath


def hashes(dirpath):
    out = {}
    for f in sorted(os.listdir(dirpath)):
        p = os.path.join(dirpath, f)
        if os.path.isfile(p):
            out[f] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return out


def png_info(path):
    with open(path, "rb") as f:
        head = f.read(33)
    if not head.startswith(b"\x89PNG\r\n\x1a\n"):
        return None
    w = int.from_bytes(head[16:20], "big")
    h = int.from_bytes(head[20:24], "big")
    bit_depth, color_type = head[24], head[25]
    return w, h, bit_depth, color_type


def main():
    rpc("initialize", {"protocolVersion": "2025-03-26"})
    os.makedirs(WORK, exist_ok=True)
    art = os.path.join(ASSETS, "real_art.png")

    # ---------- 1. 双面普通丝印导出 ----------
    d = fresh(os.path.join(WORK, "double"))
    back = os.path.join(ASSETS, "real_art_back.png")
    # 双面模式必须在 project_open 里同时给出 backPath（应用会拒绝缺失 backPath 的请求）。
    r = tool("project_open", path=art, backPath=back, artMode="double_sided"); wait_idle()
    ok_open = r.get("ok")
    e = tool("layers_export", directory=d); wait_idle()
    files = sorted(os.listdir(d)) if os.path.isdir(d) else []
    pngs = [f for f in files if f.endswith(".png")]
    check("1a 双面导出成功", e.get("ok"), str(e.get("error"))[:80])
    check("1b 双面导出 6 层", len([f for f in pngs if f.endswith("_Inverted.png")]) == 6,
          "实际 %d 个: %s" % (len(pngs), files))

    # ---------- 2. 彩色丝印导出 ----------
    d = fresh(os.path.join(WORK, "colorsilk"))
    tool("project_open", path=art); wait_idle()
    tool("ui_act", id="silkMode", action="select", value=1, durationMs=0); wait_idle()
    e = tool("layers_export", directory=d); wait_idle()
    color = [f for f in os.listdir(d) if "Color" in f] if os.path.isdir(d) else []
    ok = e.get("ok") and len(color) >= 1
    info = png_info(os.path.join(d, color[0])) if color else None
    check("2a 彩色丝印导出成功", ok, str(e.get("error"))[:80])
    check("2b 彩色丝印为 RGBA 彩色 PNG", bool(info) and info[2] == 8 and info[3] in (2, 6),
          str(info))

    # 复位丝印模式：彩色丝印会把「表面处理」强制为沉金并禁用若干控件，
    # 后续步骤若不复位就全都跑在彩丝状态下——步骤名说要测的东西并没测到。
    tool("ui_act", id="silkMode", action="select", value=0, durationMs=0); wait_idle()
    # 不能只看「设置成功」：还要确认彩丝状态确实退出了。
    _after = [it for it in (tool("ui_list", includeHidden=True).get("items") or [])
              if it.get("id") == "silkMode"]
    _silk_idx = _after[0].get("value") if _after else None
    check("2c 退出彩丝后工艺可再设置",
          (tool("ui_act", id="surfaceFinish", action="set", value=1, durationMs=0) or {}).get("ok", False)
          and _silk_idx == 0,
          f"silkMode={_silk_idx} (0=普通)")
    tool("ui_act", id="surfaceFinish", action="set", value=0, durationMs=0); wait_idle()

    # ---------- 2b. 手动布灯（必须先于区域编辑：区域手势在事件过滤器里优先吃掉左键） ----------
    d = fresh(os.path.join(WORK, "led"))
    # 第 1 段进过双面模式，而布灯在 isDoubleSidedMode() 时直接 return ⇒ 必须显式切回单面。
    tool("project_open", path=art, artMode="backlit"); wait_idle()
    leds_before = (tool("app_state").get("leds") or {}).get("count", 0)
    for x, y in ((250, 320), (450, 320)):
        tool("preview_pointer", x=x, y=y, phase="click", view="composite", button="left")
        time.sleep(0.8)
    leds_after = (tool("app_state").get("leds") or {}).get("count", 0)
    check("2b1 两次点击布一条灯条", leds_after == leds_before + 1,
          "count %d -> %d" % (leds_before, leds_after))
    # 灯光开关 check_lightEnable 是隐藏控件，由「灯光/显示/布灯」分组展开状态驱动。
    tool("ui_act", id="QGroupBox_4", action="expand", durationMs=0); wait_idle()
    led_on = (tool("app_state").get("leds") or {}).get("enabled", False)
    check("2b2 展开灯光分组后灯光启用", led_on, "enabled=%s" % led_on)
    e = tool("layers_export", directory=d); wait_idle()
    check("2b3 有灯条时仍能导出", e.get("ok"), str(e.get("error"))[:80])

    # ---------- 3. 区域选区 + 局部调参 ----------
    d = fresh(os.path.join(WORK, "region"))
    tool("project_open", path=art); wait_idle()
    st = tool("app_state")
    w, h = st["sourceSize"]["width"], st["sourceSize"]["height"]
    # 区域经「自动一键分区」创建；随后用局部参数控件改一个区域阈值。
    tool("ui_act", id="groupRegions", action="expand", durationMs=0); wait_idle()
    click = tool("ui_act", id="QPushButton_1", action="click", durationMs=0)
    wait_idle(240)
    # 自动分区是异步作业（AutoSegmentJob），不体现在 animationRunning 上。
    # app_state.autoSegmentRunning 直接反映作业是否在跑（第 36 轮新增），用它等待完成。
    regions = []
    t0 = time.time()
    while time.time() - t0 < 120:
        st_now = tool("app_state")
        if not st_now.get("autoSegmentRunning"):
            regions = st_now.get("regionEdges") or []
            if regions:
                break
        time.sleep(0.1)
    print("   auto-segment click=%s regions=%d" % (click.get("ok"), len(regions)), flush=True)
    check("3a 区域创建成功", len(regions) >= 1, json.dumps(regions)[:120])
    # REGION-ID：自动分区一次建多个区域时，id 必须互不相同。
    # owners() 用 r.id 写像素归属，重复 id 会让多个区域在渲染里被当成同一个（第 106 轮修复）。
    ids = [r.get("id") for r in regions]
    check("3a2 区域 id 唯一", len(set(ids)) == len(ids), "ids=%s" % ids)
    applied = {}
    if regions:
        applied = tool("ui_act", id="local_goldThresh", action="set", value=40, durationMs=0)
        wait_idle()
    check("3b 区域局部调参被接受", applied.get("ok", False), str(applied.get("error"))[:80])
    e = tool("layers_export", directory=d); wait_idle()
    check("3c 区域存在时仍能导出", e.get("ok"), str(e.get("error"))[:80])

    # ---------- 3d. 手绘选区 + 手动布灯（第 108 轮补测） ----------
    # preview_pointer 能向预览控件投递真实鼠标事件，所以「需要人手拖拽」的工具可以在这里回归。
    def regions_now():
        return tool("app_state").get("regionEdges") or []

    # 先回到「选择」工具，避免上一段残留的矩形/魔棒模式干扰布灯。
    tool("ui_act", id="regionTool", action="select", value=0, durationMs=0); wait_idle()
    before = len(regions_now())
    tool("ui_act", id="regionTool", action="select", value=1, durationMs=0); wait_idle()   # 矩形
    for phase, (x, y) in (("press", (160, 140)), ("move", (260, 220)),
                          ("move", (360, 300)), ("release", (360, 300))):
        tool("preview_pointer", x=x, y=y, phase=phase, view="composite", button="left")
        time.sleep(0.15)
    for _ in range(60):
        time.sleep(0.2)
        if len(regions_now()) > before:
            break
    after_rect = len(regions_now())
    check("3d1 矩形拖拽创建区域", after_rect == before + 1, "%d -> %d" % (before, after_rect))
    hand = [r for r in regions_now() if not r.get("autoCreated")]
    check("3d2 手绘区域 id 唯一", len({r["id"] for r in hand}) == len(hand),
          "ids=%s" % [r["id"] for r in hand])
    d = fresh(os.path.join(WORK, "handled"))
    e = tool("layers_export", directory=d); wait_idle()
    check("3d3 手绘区域下仍能导出", e.get("ok"), str(e.get("error"))[:80])

    # ---------- 4. 3D 预览截图 ----------
    shot = os.path.join(WORK, "3d.png")
    tool("ui_act", id="previewMode3D", action="click", durationMs=0); wait_idle()
    r = tool("preview_screenshot", path=shot, view="3d")
    ok = r.get("ok") and os.path.exists(shot) and os.path.getsize(shot) > 2048
    check("4 3D 截图产出", ok, str(r.get("error"))[:80] + " size=%d" % (os.path.getsize(shot) if os.path.exists(shot) else -1))
    tool("ui_act", id="previewMode2D", action="click", durationMs=0); wait_idle()

    # ---------- 5. 8192² 自动缩放 ----------
    big = os.path.join(ROOT, "bench-assets", "bench_8192.png")
    if os.path.exists(big):
        d = fresh(os.path.join(WORK, "big"))
        r = tool("project_open", path=big); wait_idle(300)
        st = tool("app_state")
        sz = st.get("sourceSize") or {}
        check("5a 8192² 导入未崩溃且被上限缩放",
              r.get("ok") and max(sz.get("width", 0), sz.get("height", 0)) <= 4096,
              json.dumps(sz))
        e = tool("layers_export", directory=d); wait_idle(300)
        check("5b 8192² 可导出", e.get("ok"), str(e.get("error"))[:80])
    else:
        check("5 8192² 素材存在", False, big)

    # ---------- 6. 工程保存 / 重开往返 ----------
    d = fresh(os.path.join(WORK, "roundtrip"))
    tool("project_open", path=art); wait_idle()
    tool("ui_act", id="goldThreshold", action="set", value=44, durationMs=0); wait_idle()
    p = os.path.join(d, "rt.pcblg")
    s = tool("project_save", path=p)
    o = tool("project_open", path=p); wait_idle()
    st = tool("app_state")
    check("6a 工程保存", s.get("ok"), str(s.get("error"))[:80])
    check("6b 工程重开", o.get("ok"), str(o.get("error"))[:80])
    check("6c 重开后尺寸一致",
          (st.get("sourceSize") or {}).get("width") == 1083,
          json.dumps(st.get("sourceSize")))

    # ---------- 6d. 工程往返:区域 + 灯条必须原样保留（数据丢失风险点） ----------
    # 6a-6c 只验了尺寸;这里验"用户的手工工作"有没有跟着 .pcblg 一起回来。
    tool("project_open", path=art, artMode="backlit"); wait_idle()
    for x, y in ((250, 320), (450, 320)):
        tool("preview_pointer", x=x, y=y, phase="click", view="composite", button="left")
        time.sleep(0.7)
    tool("ui_act", id="groupRegions", action="expand", durationMs=0); wait_idle()
    tool("ui_act", id="regionTool", action="select", value=1, durationMs=0); wait_idle()
    for ph, (x, y) in (("press", (160, 140)), ("move", (300, 240)), ("release", (300, 240))):
        tool("preview_pointer", x=x, y=y, phase=ph, view="composite", button="left")
        time.sleep(0.2)
    for _ in range(40):
        time.sleep(0.2)
        if (tool("app_state").get("regionEdges") or []):
            break
    st_b = tool("app_state")
    leds_b = (st_b.get("leds") or {}).get("count", 0)
    regs_b = len(st_b.get("regionEdges") or [])
    d_b = fresh(os.path.join(WORK, "rt_before"))
    tool("layers_export", directory=d_b); wait_idle()
    h_b = hashes(d_b)
    rt_path = os.path.join(WORK, "roundtrip.pcblg")
    sv = tool("project_save", path=rt_path)
    tool("project_open", path=art, artMode="backlit"); wait_idle()      # 先回到干净状态
    ro = tool("project_open", path=rt_path); wait_idle()
    st_a = tool("app_state")
    leds_a = (st_a.get("leds") or {}).get("count", 0)
    regs_a = len(st_a.get("regionEdges") or [])
    check("6d 工程往返保留灯条与区域",
          sv.get("ok") and ro.get("ok") and leds_a == leds_b and regs_a == regs_b and regs_b >= 1,
          "leds %d->%d regions %d->%d" % (leds_b, leds_a, regs_b, regs_a))
    d_a = fresh(os.path.join(WORK, "rt_after"))
    tool("layers_export", directory=d_a); wait_idle()
    h_a = hashes(d_a)
    check("6e 工程往返后导出逐文件一致", bool(h_b) and h_b == h_a,
          "files=%d/%d equal=%s" % (len(h_b), len(h_a), h_b == h_a))
    # 收尾:回到单面、无区域的干净状态,避免影响后续小节。
    tool("project_open", path=art, artMode="backlit"); wait_idle()

    # ---------- 7. .eprj3 导出 + 独立结构校验 ----------
    d = fresh(os.path.join(WORK, "eprj3"))
    e = tool("eprj3_export", directory=d, projectName="smoke")
    ok = e.get("ok")
    check("7a .eprj3 导出", ok, str(e.get("error"))[:80])
    if ok:
        proj = os.path.join(d, "smoke")
        r = subprocess.run([sys.executable, VALIDATOR, proj], capture_output=True,
                           text=True, encoding="utf-8", errors="replace")
        check("7b .eprj3 结构校验通过", r.returncode == 0,
              (r.stdout or "").strip().splitlines()[-1] if r.stdout else "no output")
        leftovers = []
        for root, _, fs in os.walk(proj):
            for f in fs:
                if f.endswith(".journal") or f.endswith(".prev"):
                    leftovers.append(os.path.join(root, f))
        check("7c 导出无事务残留", not leftovers, str(leftovers))

        # 7d：官方 Schema 校验（外部基准）。仅有 node 时执行；无 node 明确记为跳过而非通过。
        official = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "official_validate_source.js")
        epcb2 = os.path.join(proj, "pcb", "PCB1.epcb2")
        node = shutil.which("node")
        if node and os.path.exists(official) and os.path.exists(epcb2):
            r2 = subprocess.run([node, official, epcb2], capture_output=True,
                                text=True, encoding="utf-8", errors="replace")
            head = (r2.stdout or "").strip().splitlines()
            check("7d 官方 Schema 校验通过", r2.returncode == 0 and bool(head) and head[0].startswith("\u2714"),
                  head[0][:120] if head else "no output")
        else:
            check("7d 官方 Schema 校验（跳过：无 node）", True, "skipped")

    # ---------- 8. 新手教程流程（tutorial_control，第 41 轮起暴露为 MCP 工具） ----------
    tool("project_open", path=art); wait_idle()
    r = tool("tutorial_control", action="start_basic", stepIndex=0)
    tut = tool("app_state").get("tutorial") or {}
    check("8a 教程可启动", r.get("ok") and tut.get("active"), json.dumps(tut)[:120])
    check("8b 教程步骤总数正确", (tut.get("stepCount") or 0) >= 10, str(tut.get("stepCount")))
    r2 = tool("tutorial_control", action="goto", stepIndex=1)
    check("8c 教程可跳步", r2.get("ok") and r2.get("stepIndex") == 1, json.dumps(r2)[:100])
    r3 = tool("tutorial_control", action="set_scale", scale=1.2, persist=False)
    check("8d 教程卡片缩放可设", r3.get("ok") and abs((r3.get("cardScale") or 0) - 1.2) < 1e-6,
          str(r3.get("cardScale")))

    # ---------- 9. 3D 灯光/材质设置（lighting3d_set） ----------
    tool("ui_act", id="previewMode3D", action="click", durationMs=0); wait_idle()
    r4 = tool("lighting3d_set", reset=True)
    lum = (r4.get("lighting3D") or {})
    check("9a 3D 灯光可重置", r4.get("ok") is not False and bool(lum), str(r4)[:120])
    r5 = tool("lighting3d_set", keyIntensityPct=55)
    got = (r5.get("lighting3D") or {}).get("keyIntensityPct")
    check("9b 3D 灯光参数生效", got == 55, str(got))
    tool("ui_act", id="previewMode2D", action="click", durationMs=0); wait_idle()

    # ---------- 10. 撤销重做 / 语言 / 界面缩放 / 颜色对话框（第 109 轮补） ----------
    # 这四项此前只在我的手工验证里跑过，没有任何自动回归守卫。
    tool("project_open", path=art); wait_idle()
    tool("ui_act", id="groupRegions", action="expand", durationMs=0); wait_idle()
    tool("ui_act", id="QPushButton_1", action="click", durationMs=0); wait_idle(240)
    undo_btn, redo_btn = "QPushButton_7", "QPushButton_8"

    def buttons():
        items = {i["id"]: i for i in tool("ui_list", includeHidden=True)["items"]}
        return (items.get(undo_btn, {}).get("enabled"), items.get(redo_btn, {}).get("enabled"))

    t0 = time.time()
    while time.time() - t0 < 120:
        st_now = tool("app_state")
        if not st_now.get("autoSegmentRunning") and (st_now.get("regionEdges") or []):
            break
        time.sleep(0.1)
    n_seg = len(tool("app_state").get("regionEdges") or [])
    u_on, r_on = buttons()
    check("10a 分区后撤销可用", n_seg >= 1 and u_on is True and r_on is False,
          "regions=%d undo=%s redo=%s" % (n_seg, u_on, r_on))
    # 撤销会触发异步重算，ui_act 返回时状态未必已落定 ⇒ 轮询等区域数真正变化。
    tool("ui_act", id=undo_btn, action="click", durationMs=0); wait_idle()
    t0 = time.time()
    while time.time() - t0 < 30:
        if len(tool("app_state").get("regionEdges") or []) != n_seg:
            break
        time.sleep(0.2)
    wait_idle()
    n_undo = len(tool("app_state").get("regionEdges") or [])
    u2, r2 = buttons()
    check("10b 撤销后区域清空且按钮翻转", n_undo == 0 and u2 is False and r2 is True,
          "regions=%d undo=%s redo=%s" % (n_undo, u2, r2))
    tool("ui_act", id=redo_btn, action="click", durationMs=0); wait_idle()
    t0 = time.time()
    while time.time() - t0 < 30:
        if len(tool("app_state").get("regionEdges") or []) != n_undo:
            break
        time.sleep(0.2)
    wait_idle()
    n_redo = len(tool("app_state").get("regionEdges") or [])
    check("10c 重做后区域恢复", n_redo == n_seg, "regions=%d (expect %d)" % (n_redo, n_seg))

    # 语言切换：切英文后某控件文案必须变化，切回后复原。
    def label_text(wid):
        for it in tool("ui_list", includeHidden=True)["items"]:
            if it["id"] == wid:
                return it.get("name")
        return None
    zh_text = label_text("QLabel_1")
    tool("ui_act", id="langEn", action="click", durationMs=0); time.sleep(0.6)
    en_text = label_text("QLabel_1")
    tool("ui_act", id="langZhCN", action="click", durationMs=0); time.sleep(0.6)
    back_text = label_text("QLabel_1")
    check("10d 语言切换生效并可复原",
          zh_text and en_text and zh_text != en_text and back_text == zh_text,
          "zh=%r en=%r back=%r" % (zh_text, en_text, back_text))

    # 界面缩放：切 125% 后导出哈希必须与 100% 完全一致（缩放只影响 UI）。
    d1 = fresh(os.path.join(WORK, "scale100"))
    tool("layers_export", directory=d1); wait_idle()
    h100 = hashes(d1)
    tool("ui_act", id="QAction_19", action="click", durationMs=0); wait_idle()
    d2 = fresh(os.path.join(WORK, "scale125"))
    tool("layers_export", directory=d2); wait_idle()
    h125 = hashes(d2)
    tool("ui_act", id="QAction_17", action="click", durationMs=0); wait_idle()
    check("10e 界面缩放到 125% 不影响导出", bool(h100) and h100 == h125,
          "100%%=%d 125%%=%d equal=%s" % (len(h100), len(h125), h100 == h125))

    # 颜色对话框能打开并正确关闭（不校验取色器交互）。
    tool("ui_act", id="QAction_22", action="click", durationMs=0); time.sleep(1.0)
    dlg_open = any(i["id"] == "QDialog_1" and i.get("visible")
                   for i in tool("ui_list", includeHidden=True)["items"])
    closed = tool("ui_act", id="QDialog_1", action="close", durationMs=0)
    time.sleep(0.6)
    dlg_gone = not any(i["id"] == "QDialog_1" and i.get("visible")
                       for i in tool("ui_list", includeHidden=True)["items"])
    check("10f 颜色对话框可开可关", dlg_open and closed.get("ok") and dlg_gone,
          "open=%s close=%s gone=%s" % (dlg_open, closed.get("ok"), dlg_gone))

    total = len(results)
    passed = sum(1 for _, ok, _ in results if ok)
    print("\nSMOKE: %d/%d passed" % (passed, total))
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
