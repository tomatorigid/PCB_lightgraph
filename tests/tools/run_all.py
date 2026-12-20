#!/usr/bin/env python3
"""一键跑完全部验证：单测 → 冒烟 → 动态 → 导出矩阵 → 长稳 → 打包产物冒烟。

把分散的验证套件串成一条可重复执行的流水线，统一启动、汇总与退出码。

设计要点：
- **只杀自己启动的进程**（不 taskkill /IM，避免误杀用户正在用的实例）。
- 端口占用时**直接报错退出**，不复用已有实例。
- 每套失败都记下来，最后统一汇总；退出码非 0 表示至少一套失败。

用法：
    python tests/tools/run_all.py [--port 18765] [--rounds 20] [--skip smoke,dynamic]
"""
import argparse
import datetime
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request

TOOLS = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(TOOLS))
WORK = os.path.join(REPO, ".verify-work")


def find_exe():
    cands = []
    for name in sorted(os.listdir(REPO)):
        d = os.path.join(REPO, name)
        if not name.startswith("build-") or not os.path.isdir(d):
            continue
        for rel in (("release", "PCB_lightgraph.exe"), ("PCB_lightgraph.exe",)):
            p = os.path.join(d, *rel)
            if os.path.exists(p):
                cands.append(p)
    if not cands:
        raise SystemExit("找不到 PCB_lightgraph.exe（在 build-*/ 下）；先构建")
    return cands[-1]


def health(port):
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=1) as r:
            return json.loads(r.read().decode() or "{}")
    except Exception:
        return None


def wait_health(port, limit=60):
    t0 = time.time()
    while time.time() - t0 < limit:
        if health(port):
            return True
        time.sleep(0.4)
    return False


def run_stream(tag, cmd, env=None, timeout=3600):
    """跑一个子进程，实时回显最后若干行，返回 (ok, 摘要)。"""
    e = os.environ.copy()
    if env:
        e.update(env)
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                           errors="replace", env=e, timeout=timeout, cwd=REPO)
    except subprocess.TimeoutExpired:
        return False, f"{tag}: 超时"
    out = (r.stdout or "").strip().splitlines()
    tail = out[-1] if out else ""
    return r.returncode == 0, f"{tag}: exit={r.returncode} {tail[:110]}"


def find_dist_exe():
    """打包产物 dist/PCB_lightgraph.exe。找不到返回 None。"""
    p = os.path.join(REPO, "dist", "PCB_lightgraph.exe")
    return p if os.path.exists(p) else None


def _export_hashes(port, outdir, art):
    """在已启动的实例上载图并导出，返回 {文件名: sha256}。"""
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                       "params": {"name": "project_open", "arguments": {"path": art}}}).encode()
    req = urllib.request.Request("http://127.0.0.1:%d/mcp" % port, body,
                                 {"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=180) as r:
        json.loads(r.read().decode())
    time.sleep(1.0)
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                       "params": {"name": "layers_export",
                                  "arguments": {"directory": outdir}}}).encode()
    req = urllib.request.Request("http://127.0.0.1:%d/mcp" % port, body,
                                 {"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=300) as r:
        json.loads(r.read().decode())
    out = {}
    for f in sorted(os.listdir(outdir)):
        if f.endswith(".png"):
            with open(os.path.join(outdir, f), "rb") as fh:
                out[f] = hashlib.sha256(fh.read()).hexdigest()
    return out


def dist_smoke(port, exe):
    """在**去掉 Qt 的 PATH** 下启动 dist，验最小可用性。

    为什么要单独一套：其余应用级测试都用 build-*/release 里的开发构建，而用户拿到的是
    dist/。打包漏 DLL、windeployqt 少带插件时，run_all 照样全绿——这套专门堵这个洞。
    返回 (ok, msg, log_path)。
    """
    log_path = os.path.join(WORK, "app-dist.log")
    env3 = os.environ.copy()
    env3.update({"PCBLG_SKIP_WELCOME": "1", "PCBLG_SKIP_TUTORIAL": "1",
                 "PCBLG_MCP_PORT": str(port)})
    # 剥掉任何包含 Qt bin 的 PATH 项，强制它只依赖 dist 里自带的 DLL。
    parts = [x for x in env3.get("PATH", "").split(os.pathsep)
             if x and "Qt" not in x and "qt" not in x.lower()]
    env3["PATH"] = os.pathsep.join(parts)
    p3 = subprocess.Popen([exe], stdout=open(log_path, "wb"),
                          stderr=subprocess.STDOUT, env=env3,
                          cwd=os.path.dirname(exe))
    try:
        if not wait_health(port):
            return False, "dist: 在剥离 Qt 的 PATH 下无法启动（日志 %s）" % log_path, log_path
        # 最小功能集：载图 → 导出 5 层 → 读回哈希。
        def tool(name, **kw):
            body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                               "params": {"name": name, "arguments": kw}}).encode()
            req = urllib.request.Request("http://127.0.0.1:%d/mcp" % port, body,
                                         {"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=180) as r:
                j = json.loads(r.read().decode())
            return json.loads(next(c["text"] for c in j["result"]["content"] if c["type"] == "text"))
        art = os.path.join(REPO, "build-v180", "real-assets", "real_art.png")
        if not os.path.exists(art):
            return False, "dist: 缺少素材 %s" % art, log_path
        if not tool("project_open", path=art).get("ok"):
            return False, "dist: 载图失败", log_path
        outdir = os.path.join(WORK, "dist-export")
        shutil.rmtree(outdir, ignore_errors=True)
        os.makedirs(outdir, exist_ok=True)
        e = tool("layers_export", directory=outdir)
        pngs = [f for f in os.listdir(outdir) if f.endswith(".png")]
        if not e.get("ok") or len(pngs) < 4:
            return False, "dist: 导出失败（ok=%s files=%d）" % (e.get("ok"), len(pngs)), log_path
        h_dist = _export_hashes(port, outdir, art)
    finally:
        try:
            p3.terminate()
            p3.wait(timeout=15)
        except Exception:
            try:
                p3.kill()
            except Exception:
                pass
        time.sleep(0.8)
    # 与开发构建逐字节对比：dist 的渲染结果必须等于我测过的那个二进制。
    dev = find_exe()
    devdir = os.path.join(WORK, "dist-dev-export")
    shutil.rmtree(devdir, ignore_errors=True)
    os.makedirs(devdir, exist_ok=True)
    env4 = os.environ.copy()
    env4.update({"PCBLG_SKIP_WELCOME": "1", "PCBLG_SKIP_TUTORIAL": "1",
                 "PCBLG_MCP_PORT": str(port + 2)})
    p4 = subprocess.Popen([dev], stdout=open(os.path.join(WORK, "app-dist-dev.log"), "wb"),
                          stderr=subprocess.STDOUT, env=env4, cwd=os.path.dirname(dev))
    try:
        if not wait_health(port + 2):
            return False, "dist: 开发构建未能启动（对比基线缺失）", log_path
        h_dev = _export_hashes(port + 2, devdir, art)
    finally:
        try:
            p4.terminate()
            p4.wait(timeout=15)
        except Exception:
            try:
                p4.kill()
            except Exception:
                pass
        time.sleep(0.8)
    same = sum(1 for f in h_dev if h_dev.get(f) == h_dist.get(f))
    if same != len(h_dev) or not h_dev:
        diff = [f for f in h_dev if h_dev.get(f) != h_dist.get(f)]
        return False, "dist: 与开发构建导出不一致 %d/%d，差异 %s" % (same, len(h_dev), diff[:3]), log_path
    return True, "dist: 剥离 Qt 的 PATH 下启动 OK，导出 %d 层且与开发构建逐字节一致" % len(pngs), log_path


def run_unit_tests():
    """跑 build-tests/*/release/*_tests.exe（已构建的）。"""
    base = os.path.join(REPO, "build-tests")
    if not os.path.isdir(base):
        return None, "unit: 跳过（无 build-tests/，先跑 scripts\\build-tests.bat）"
    total = failed = suites = 0
    details = []
    # 不假设「目录名 == exe 名」：build-tests/ 下可能同时存在短名目录（旧脚本）与全名目录
    # （scripts/build-tests.bat），命名不一致。直接收集 release/ 下的 exe，避免挑到陈旧产物。
    # 同一套测试可能在短名目录与全名目录各有一份（历史脚本造成），取 mtime 最新的那个，
    # 否则会把 13 套跑成 26 套、项数翻倍（实测 184 项正是这么来的）。
    newest = {}
    seen = {}          # name -> [(dir, exe_path, mtime), ...] 用于报告重复
    for d in sorted(os.listdir(base)):
        rel = os.path.join(base, d, "release")
        if not os.path.isdir(rel):
            continue
        for f in sorted(os.listdir(rel)):
            if not f.endswith(".exe"):
                continue
            path = os.path.join(rel, f)
            name = f[:-4]
            mt = os.path.getmtime(path)
            seen.setdefault(name, []).append((d, path, mt))
            if name not in newest or mt > newest[name][0]:
                newest[name] = (mt, d, path)
    # 同一个测试可执行文件出现在多个 build-tests/<dir>/release 下（历史遗留的短名/全名两套目录），
    # 各自可能新旧不同。**必须显式报出来**：静默取最新的话，一旦「最新」其实是陈旧的，
    # 项数就会少（实测曾报 90 而非 92），而输出看起来完全正常。
    dups = {n: v for n, v in seen.items() if len(v) > 1}
    if dups:
        print(f"WARN build-tests 下有 {len(dups)} 个同名测试存在多个构建目录（取 mtime 最新者）:",
              flush=True)
        for n in sorted(dups)[:5]:
            picked = newest[n][2]
            for d, path, mt in dups[n]:
                mark = " <== 采用" if path == picked else ""
                ts = datetime.datetime.fromtimestamp(mt).strftime("%m-%d %H:%M")
                print(f"     {n}: {d} (mtime {ts}){mark}", flush=True)
        print("     建议：删除陈旧目录或重新跑 scripts\\build-tests.bat。", flush=True)
    exes = [(d, name, path) for name, (mt, d, path) in sorted(newest.items())]
    for d, name, rel in exes:
        suites += 1
        out_txt = os.path.join(os.path.dirname(rel), "out.txt")
        if os.path.exists(out_txt):
            os.remove(out_txt)
        e = os.environ.copy()
        e["QT_QPA_PLATFORM"] = "offscreen"
        subprocess.run([rel, "-o", out_txt, "-txt"], capture_output=True, env=e,
                       timeout=1800, cwd=os.path.dirname(rel))
        passed = failed_n = -1
        try:
            with open(out_txt, encoding="utf-8", errors="replace") as f:
                for line in f:
                    if line.startswith("Totals:"):
                        parts = line.replace(",", "").split()
                        passed = int(parts[1])
                        failed_n = int(parts[3])
        except OSError:
            pass
        if passed < 0:
            failed += 1
            details.append(f"{name}: 无 Totals 行")
            continue
        total += passed
        failed += failed_n
        details.append(f"{name}: {passed} passed / {failed_n} failed")
    ok = failed == 0 and suites > 0
    return ok, f"unit: {suites} 套 {total} 项，失败 {failed}"


def main():
    ap = argparse.ArgumentParser(description="一键跑完全部验证")
    ap.add_argument("--port", type=int, default=18765)
    ap.add_argument("--rounds", type=int, default=20, help="长稳轮数（默认 20，够看趋势）")
    ap.add_argument("--skip", default="", help="逗号分隔：unit,smoke,dynamic,matrix,stability,dist")
    args = ap.parse_args()
    skip = {s.strip() for s in args.skip.split(",") if s.strip()}
    os.makedirs(WORK, exist_ok=True)

    results = []
    if "unit" not in skip:
        ok, msg = run_unit_tests()
        results.append(("unit", ok, msg))
        print(("PASS " if ok else ("SKIP " if ok is None else "FAIL ")) + msg, flush=True)
    need_app = [s for s in ("smoke", "dynamic", "matrix", "stability") if s not in skip]
    if need_app:
        if health(args.port):
            print(f"FAIL 端口 {args.port} 已被占用；请先停止占用该端口的进程。", flush=True)
            return 2
        exe = find_exe()
        try:
            plan = [
                ("smoke", [sys.executable, os.path.join(TOOLS, "smoke_matrix.py"),
                           "--port", str(args.port)], {"PCBLG_MCP_PORT": str(args.port)}),
                ("dynamic", [sys.executable, os.path.join(TOOLS, "mcp_dynamic_test.py"),
                             "--port", str(args.port), "--out", os.path.join(WORK, "dyn")], None),
                ("matrix", [sys.executable, os.path.join(TOOLS, "eprj3_matrix.py"),
                            "--port", str(args.port)], None),
                ("stability", [sys.executable, os.path.join(TOOLS, "stability_run.py"),
                               "--port", str(args.port), "--rounds", str(args.rounds),
                               "--out", os.path.join(WORK, "stab")], None),
            ]
            for name, cmd, env2 in plan:
                if name in skip:
                    continue
                print(f"--- {name} ---", flush=True)
                # 每套用独立的应用实例，避免前一套遗留的教程激活、彩丝、双面等状态影响后续结果。
                log_path = os.path.join(WORK, f"app-{name}.log")
                env3 = os.environ.copy()
                env3.update({"PCBLG_SKIP_WELCOME": "1", "PCBLG_SKIP_TUTORIAL": "1",
                             "PCBLG_MCP_PORT": str(args.port)})
                p3 = subprocess.Popen([exe], stdout=open(log_path, "wb"),
                                      stderr=subprocess.STDOUT, env=env3,
                                      cwd=os.path.dirname(exe))
                try:
                    if not wait_health(args.port):
                        results.append((name, False, f"{name}: 应用未就绪，日志 {log_path}"))
                        print(f"FAIL {name}: 应用未就绪，日志见 {log_path}", flush=True)
                        continue
                    ok, msg = run_stream(name, cmd, env2)
                finally:
                    try:
                        p3.terminate()
                        p3.wait(timeout=15)
                    except Exception:
                        try:
                            p3.kill()
                        except Exception:
                            pass
                    time.sleep(0.8)   # 等端口释放
                results.append((name, ok, msg))
                print(("PASS " if ok else "FAIL ") + msg, flush=True)
        finally:
            pass

    # 打包产物冒烟：其余应用级测试跑的都是 build-*/ 的开发构建，这一套专门验 dist/。
    if "dist" not in skip:
        dex = find_dist_exe()
        if not dex:
            print("SKIP dist: 未找到 dist/PCB_lightgraph.exe（先跑 build-and-package.bat）", flush=True)
        else:
            print("--- dist ---", flush=True)
            dok, dmsg, _ = dist_smoke(args.port + 1, dex)
            results.append(("dist", dok, dmsg))
            print(("PASS " if dok else "FAIL ") + dmsg, flush=True)

    bad = [r for r in results if r[1] is False]
    print()
    print(f"TOTAL: {len(results) - len(bad)}/{len(results)} 套通过")
    for name, ok, msg in bad:
        print("  FAILED", name, msg)
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
