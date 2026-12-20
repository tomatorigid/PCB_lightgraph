"""校验器自检：逐个注入单一缺陷，确认各自被对应的检查（而非兜底）抓到。"""
import json, os, shutil, subprocess, sys, tempfile
PY = sys.executable
VAL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "validate_eprj3.py")
SRC = sys.argv[1] if len(sys.argv) > 1 else ""
if not SRC or not os.path.isdir(SRC):
    print("用法: python selftest_validate_eprj3.py <一个含彩色丝印导出的工程目录>")
    sys.exit(2)

def read_lines(p):
    with open(p, "rb") as f:
        raw = f.read()
    return raw.decode("utf-8").split("\n")

def write_lines(p, lines):
    # 保持原文件的末尾换行结构（split 后最后一个是空串）
    with open(p, "wb") as f:
        f.write("\n".join(lines).encode("utf-8"))

def run(path):
    r = subprocess.run([PY, VAL, path], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return r.returncode, r.stdout

def mutate(name, fn, expect_substr):
    d = tempfile.mkdtemp(prefix="valmut-")
    tgt = os.path.join(d, "proj")
    shutil.copytree(SRC, tgt)
    fn(tgt)
    code, out = run(tgt)
    fails = [l for l in out.splitlines() if l.startswith("FAIL")]
    hit = code != 0 and any(expect_substr in l for l in fails)
    print(f"{'OK  ' if hit else 'MISS'} {name} -> {fails[:2]}")
    shutil.rmtree(d, ignore_errors=True)
    return hit

def pcb(t): return os.path.join(t, "pcb", "PCB1.epcb2")

def bad_json(t):
    p = pcb(t); L = read_lines(p)
    for i, l in enumerate(L):
        if '"type":"IMAGE"' in l and '"layerId":1' in l:
            L[i] = l.replace('"layerId":1', '"layerId":')
            break
    write_lines(p, L)

def missing_type(t):
    p = pcb(t); L = read_lines(p)
    L = [l for l in L if '"type":"META"' not in l]
    write_lines(p, L)

def bad_layer_id(t):
    # 只改 IMAGE 行的 layerId；彩色丝印场景里 layerId=3 属于 OBJ，必须挑一个真正出现在 IMAGE 里的。
    p = pcb(t); L = read_lines(p)
    for i, l in enumerate(L):
        if '"type":"IMAGE"' in l:
            import re
            L[i] = re.sub(r'"layerId":\d+', '"layerId":99', l, count=1)
            break
    write_lines(p, L)

def no_trailing_pipe(t):
    p = pcb(t); L = read_lines(p)
    for i, l in enumerate(L):
        if '"type":"META"' in l:
            L[i] = l.rstrip("|"); break
    write_lines(p, L)

def bad_blob_hash(t):
    p = pcb(t); L = read_lines(p)
    for i, l in enumerate(L):
        if '"type":"BLOB"' in l:
            L[i] = l.replace('"id":"', '"id":"zz', 1); break
    write_lines(p, L)

def crlf_line_endings(t):
    # 官方规范明确要求 LF；注入 CRLF 应被校验器抓出。
    p = pcb(t)
    with open(p, "rb") as f:
        raw = f.read()
    with open(p, "wb") as f:
        f.write(raw.replace(b"\n", b"\r\n"))

def empty_record_id(t):
    # 元素类记录（IMAGE）的 id 为空串时应被拒绝（id 不能缺失/为空）。
    p = pcb(t); L = read_lines(p)
    import re
    for i, l in enumerate(L):
        if '"type":"IMAGE"' in l:
            L[i] = re.sub(r'"id":"[^"]*"', '"id":""', l, count=1); break
    write_lines(p, L)

def stale_manifest_identity(t):
    # 把清单里的 pcb 条目 uuid 改掉，模拟「清单与 .epcb2 不是同一次导出」。
    import glob, os
    man = glob.glob(os.path.join(t, "*.eprj3"))[0]
    with open(man, encoding="utf-8") as f:
        m = json.load(f)
    pcbs = m["profile"]["pcbs"]
    key = list(pcbs.keys())[0]
    pcbs["deadbeefdeadbeef"] = pcbs.pop(key)
    with open(man, "w", encoding="utf-8") as f:
        json.dump(m, f, ensure_ascii=False)

cases = [
    ("清单身份与 PCB 不符", stale_manifest_identity, "跨文件"),
    ("CRLF 行尾", crlf_line_endings, "CRLF"),
    ("IMAGE id 为空", empty_record_id, ""),
    ("破坏 payload JSON", bad_json, "非法 JSON"),
    ("删除 META 记录", missing_type, "缺少必需记录类型 META"),
    ("layerId=99 越界", bad_layer_id, "不在允许集合"),
    ("记录未以 | 结尾", no_trailing_pipe, "未以 '|' 结尾"),
    ("BLOB hash 非法", bad_blob_hash, "BLOB header.id"),
]
res = [mutate(n, f, e) for n, f, e in cases]
print(f"\nSELFTEST: {sum(res)}/{len(res)}")
sys.exit(0 if all(res) else 1)
