import json, os, socket, struct, sys, time, urllib.request, zipfile, zlib

import argparse as _ap

_ap_ = _ap.ArgumentParser(description="MCP 动态回归（协议/生命周期/畸形输入/并发）")
_ap_.add_argument("--port", type=int, default=18765)
_ap_.add_argument("--out", default=None, help="工作目录，默认 <仓库>/mcp-dyn")
_ARGS = _ap_.parse_args()

BASE = f"http://127.0.0.1:{_ARGS.port}"
# tests/tools/ -> tests/ -> 仓库根
_REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = _ARGS.out or os.path.join(_REPO, "mcp-dyn")
os.makedirs(os.path.join(OUT, "dyn"), exist_ok=True)
seq = 0

def rpc(method, params=None, timeout=60):
    global seq
    seq += 1
    body = json.dumps({"jsonrpc": "2.0", "id": seq, "method": method, "params": params or {}}).encode()
    req = urllib.request.Request(BASE + "/mcp", body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))["result"]

def tool(name, **args):
    r = rpc("tools/call", {"name": name, "arguments": args})
    text = next(c["text"] for c in r["content"] if c["type"] == "text")
    return json.loads(text)

def png(path, w, h):
    rows = []
    for y in range(h):
        row = bytearray([0])
        for x in range(w):
            if 40 <= x < 120 and 40 <= y < 200:
                row += bytes((220, 180, 40))   # 金色竖条（金属候选）
            elif x < 40:
                row += bytes((240, 240, 240))  # 白色（丝印候选）
            else:
                row += bytes((10, 60, 30))     # 深绿（阻焊/铜）
        rows.append(bytes(row))
    raw = b"".join(rows)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

def check(cond, msg):
    print(("PASS " if cond else "FAIL ") + msg)
    if not cond:
        global failed
        failed += 1

failed = 0
init = rpc("initialize", {"protocolVersion": "2025-03-26"})
check(init["serverInfo"]["version"] == "1.8.0", "initialize version=" + init["serverInfo"]["version"])
tools = rpc("tools/list")["tools"]
names = [t["name"] for t in tools]
# 断言「必需工具集合齐全 + 数量不少于下限」，而不是硬编码精确数量：
# 精确数量会在每次扩展 MCP 接口时误报，反而掩盖真正的工具丢失。
REQUIRED_TOOLS = {"ui_list", "ui_get", "ui_act", "app_state", "preview_state", "preview_zoom",
                  "preview_screenshot", "preview_pointer", "project_open", "project_save",
                  "layers_export", "eprj3_export"}
missing = REQUIRED_TOOLS - set(names)
check(not missing and len(names) >= 12,
      "tools/list count=%d missing=%s" % (len(names), sorted(missing)))

src = os.path.join(OUT, "dyn", "synthetic.png")
png(src, 256, 256)
opened = tool("project_open", path=src)
check(opened.get("ok") is True, "project_open image: %s" % opened)
st = tool("app_state")
# 原写「... or True」使这条断言恒真，等于没验证。改为检查 app_state 的实质内容：
# 打开图片后必须能报出源图尺寸、渲染后端已确定、且 fullResolutionCurrent 为布尔值。
_ss = st.get("sourceSize") or {}
_rb = (st.get("render") or {}).get("active")
check(isinstance(_ss.get("width"), int) and _ss["width"] > 0
      and _ss.get("height", 0) > 0
      and _rb in ("cpu", "gpu")
      and isinstance(st.get("fullResolutionCurrent"), bool),
      "app_state after open sourceSize=%s backend=%s fullRes=%s"
      % (_ss, _rb, st.get("fullResolutionCurrent")))
print("  renderMs=%s backend=%s" % (st.get("renderMs"), st.get("render")))

blg = os.path.join(OUT, "dyn", "saved.pcblg")
saved = tool("project_save", path=blg)
check(saved.get("ok") is True and os.path.exists(blg), "project_save: %s size=%s" % (saved, os.path.getsize(blg) if os.path.exists(blg) else -1))
check(zipfile.is_zipfile(blg), "saved .pcblg is zip")
with zipfile.ZipFile(blg) as z:
    zn = sorted(z.namelist())
    check("source.png" in zn and "args.json" in zn, "zip entries=%s" % zn)

layers = os.path.join(OUT, "dyn", "layers")
exp = tool("layers_export", directory=layers)
files = sorted(os.listdir(layers)) if os.path.isdir(layers) else []
check(exp.get("ok") is True and len(files) >= 4, "layers_export ok=%s files=%s" % (exp.get("ok"), files))

# 重新打开工程并对比关键状态
tool("project_open", path=src)  # 先切回原图，确保后面确实来自工程
reopened = tool("project_open", path=blg)
check(reopened.get("ok") is True, "project_open .pcblg: %s" % reopened)
st2 = tool("app_state")
check(st2.get("fullResolutionCurrent") is True, "fullResolutionCurrent after reopen=%s" % st2.get("fullResolutionCurrent"))

# 恶意宽高：不得崩溃，应返回失败
bad = tool("eprj3_export", directory=os.path.join(OUT, "dyn", "eprj_bad"), projectName="bad", widthMm=1e308)
check(bad.get("ok") is False, "eprj3_export rejects non-finite/overflow size: %s" % bad.get("error", bad))

# ZIP 炸弹防护：65 个条目应被拒绝，应用保持存活
bomb = os.path.join(OUT, "dyn", "many_entries.pcblg")
with zipfile.ZipFile(bomb, "w", zipfile.ZIP_DEFLATED) as z:
    for i in range(65):
        z.writestr("f%02d.txt" % i, b"x")
res = tool("project_open", path=bomb)
check(res.get("ok") is False, "zip with 65 entries rejected: %s" % res.get("error", res))
check(rpc("ping") == {}, "server alive after bomb attempt")

# 发完即断：模拟客户端请求后立刻关闭连接，随后服务必须仍可用
s = socket.create_connection(("127.0.0.1", _ARGS.port), timeout=5)
payload = json.dumps({"jsonrpc": "2.0", "id": 999, "method": "tools/call", "params": {"name": "app_state", "arguments": {}}}).encode()
s.sendall(b"POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n" % _ARGS.port + b"Content-Type: application/json\r\nContent-Length: %d\r\n\r\n" % len(payload) + payload)
s.close()
time.sleep(0.5)
check(rpc("ping") == {}, "server alive after client disconnect race")

# 202 Accepted reason phrase
s = socket.create_connection(("127.0.0.1", _ARGS.port), timeout=5)
notif = json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}).encode()
s.sendall(b"POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n" % _ARGS.port + b"Content-Type: application/json\r\nContent-Length: %d\r\n\r\n" % len(notif) + notif)
resp = b""
while True:
    chunk = s.recv(4096)
    if not chunk:
        break
    resp += chunk
s.close()
first = resp.split(b"\r\n", 1)[0]
check(first.startswith(b"HTTP/1.1 202 Accepted"), "notification status line: %s" % first)

print("FAILED=%d" % failed)
sys.exit(1 if failed else 0)
