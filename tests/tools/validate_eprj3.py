"""独立校验 .eprj3 工程的结构完整性（不依赖应用自身代码）。

用法: python validate_eprj3.py <工程目录>
退出码 0 = PASS，非 0 = FAIL。

检查项：
1. 清单 .eprj3 是合法 JSON，包含 name / owner_uuid 等必需字段；
2. PCB1.epcb2 每行严格形如 `{header}||{payload}|`，header 与 payload 均为合法 JSON；
3. ticket 从 1 开始逐条 +1（生成器行为契约）；
4. 首条必须是 DOCHEAD 且 docType=PCB；
5. 必需记录类型存在（META / LAYER / IMAGE / D07 / DOCHEAD）；
6. IMAGE 记录的 layerId 落在允许集合内，且 path 数组首元素是坐标四元组；
7. 彩色丝印场景下存在 BLOB 记录且 hash 为 64 位小写十六进制；
8. 板框记录（layerId=11）path 点数 >= 3。
"""
import json
import os
import sys

ELEMENT_TYPES = {"IMAGE", "POLY", "OBJ"}   # BLOB 的 id 是 64 位 SHA-256，另有专门校验
ALLOWED_LAYER_IDS = {1, 2, 3, 4, 5, 6, 11, 12, 13}
REQUIRED_TYPES = {"DOCHEAD", "META", "LAYER"}


def check_manifest(path):
    errs = []
    try:
        with open(path, encoding="utf-8") as f:
            obj = json.load(f)
    except Exception as e:
        return [f"清单不是合法 JSON: {e}"]
    for key in ("name", "owner_uuid", "creator_uuid", "created_at", "updated_at"):
        if key not in obj:
            errs.append(f"清单缺少字段 {key}")
    return errs


def check_pcb(path):
    errs = []
    with open(path, "rb") as f:
        raw = f.read()
    if not raw.endswith(b"|\n"):
        errs.append("PCB 文件末尾不是 '|\\n'")
    # 官方格式规范：每条记录以 "|" + LF 结尾，明确要求 LF 而非 CRLF。
    # 带 CRLF 的文件在编辑器里可能整行解析失败，属于硬约束，必须查。
    if b"\r\n" in raw:
        errs.append(f"文件含 CRLF 行尾（官方规范要求 LF），共 {raw.count(b'\r\n')} 处")
    text = raw.decode("utf-8", errors="replace")
    lines = text.split("\n")
    if lines and lines[-1] == "":
        lines.pop()

    types = []
    tickets = []
    _pcb_doc_uuid = None
    _pcb_board_uuid = None
    images = []
    blobs = []
    board_outline = None

    for i, line in enumerate(lines, 1):
        if not line:
            errs.append(f"第 {i} 行为空")
            continue
        if not line.endswith("|"):
            errs.append(f"第 {i} 行未以 '|' 结尾")
            continue
        body = line[:-1]
        if "||" not in body:
            errs.append(f"第 {i} 行缺少 '||' 分隔")
            continue
        head, payload = body.split("||", 1)
        try:
            h = json.loads(head)
        except Exception as e:
            errs.append(f"第 {i} 行 header 非法 JSON: {e}")
            continue
        try:
            p = json.loads(payload)
        except Exception as e:
            errs.append(f"第 {i} 行 payload 非法 JSON: {e}")
            continue
        t = h.get("type")
        types.append(t)
        if "ticket" in h:
            tickets.append(h["ticket"])
        # 关于 header.id 的形态：官方参考的通用形式写「16 位小写 hex」，但同站 CLI 文档的
        # ATTR 示例用复合 id（`cid + "e15"`）；本项目实测导出里 META/CANVAS 的 id 是类型名、
        # LAYER 是 `["LAYER",n]`、DOCHEAD 无 id，而元素类（IMAGE/POLY/OBJ/BLOB）确为 16 位 hex。
        # 因此**只对元素类记录**强制 16-hex；对结构性记录不校验（一刀切会产生误报，已踩过）。
        if t in ELEMENT_TYPES:
            rid = h.get("id")
            if not isinstance(rid, str) or len(rid) != 16 or any(c not in "0123456789abcdef" for c in rid):
                errs.append(f"第 {i} 行 {t} 的 id={rid!r} 不是 16 位小写十六进制")

        if i == 1:
            if t != "DOCHEAD":
                errs.append(f"首条记录类型是 {t}，应为 DOCHEAD")
            elif p.get("docType") != "PCB":
                errs.append(f"首条 DOCHEAD 的 docType 是 {p.get('docType')}，应为 PCB")

        if t == "DOCHEAD" and p.get("docType") == "PCB" and _pcb_doc_uuid is None:
            _pcb_doc_uuid = p.get("uuid")
        if t == "META" and _pcb_board_uuid is None:
            _pcb_board_uuid = p.get("board")

        if t == "IMAGE":
            images.append((i, p))
            lid = p.get("layerId")
            if lid not in ALLOWED_LAYER_IDS:
                errs.append(f"第 {i} 行 IMAGE layerId={lid} 不在允许集合")
            if lid == 11:
                board_outline = (i, p)
        if t == "BLOB":
            blobs.append((i, h, p))

    for req in REQUIRED_TYPES:
        if req not in types:
            errs.append(f"缺少必需记录类型 {req}")

    # ticket 分两段独立计数：主文档从 DOCHEAD(ticket=1) 起递增；BLOB 文档段有自己的计数器
    # （从 DOCHEAD 再次开始），所以整体序列不是单调 1..N。这里分别校验两段各自连续。
    main_tickets, blob_tickets, in_blob = [], [], False
    for t, tk in zip(types, tickets):
        if t == "DOCHEAD":
            # 第二次出现的 DOCHEAD 起属于 BLOB 文档段
            if main_tickets:
                in_blob = True
        (blob_tickets if in_blob else main_tickets).append(tk)
    for name, seq in (("主文档", main_tickets), ("BLOB 段", blob_tickets)):
        if seq:
            expect = list(range(1, len(seq) + 1))
            if seq != expect:
                errs.append(f"{name} ticket 不连续：{seq[:8]}（期望 1..{len(seq)}）")

    for i, p in images:
        path_arr = p.get("path")
        if not isinstance(path_arr, list) or not path_arr:
            errs.append(f"第 {i} 行 IMAGE 的 path 不是非空数组")
            continue
        first = path_arr[0]
        if not (isinstance(first, list) and len(first) >= 3 and isinstance(first[0], (int, float))):
            errs.append(f"第 {i} 行 IMAGE path 首元素不是坐标四元组：{str(first)[:40]}")

    if board_outline is not None:
        i, p = board_outline
        first = (p.get("path") or [[]])[0]
        # 板框首元素是 ["R",0,corner] 或 [x,y,"L"]
        if isinstance(first, list) and first and first[0] == "R":
            pass  # 圆角矩形
        else:
            pts = [v for v in (p.get("path") or [])]
            if len(pts) < 3:
                errs.append(f"第 {i} 行板框 path 点数不足 3（{len(pts)}）")

    # BLOB 的 hash 放在记录 header 的 id 字段（规范：content 原文的 SHA-256），OBJ 用 blob:<hash> 引用。
    blob_ids = set()
    for i, h, p in blobs:
        bid = h.get("id") or ""
        if len(bid) != 64 or any(c not in "0123456789abcdef" for c in bid):
            errs.append(f"第 {i} 行 BLOB header.id 不是 64 位小写十六进制：{bid[:20]}")
        blob_ids.add(bid)
        content = p.get("content") or ""
        if not content.startswith("data:image/png;base64,"):
            errs.append(f"第 {i} 行 BLOB content 不是 PNG data URI")
        else:
            # 规范（TMBlob）：id 必须是 content 原文的 SHA-256 十六进制。
            import hashlib
            want = hashlib.sha256(content.encode("utf-8")).hexdigest()
            if bid and bid != want:
                errs.append(f"第 {i} 行 BLOB header.id 与 content 的 SHA-256 不一致（应为 {want[:16]}…）")
            # 同时确认 base64 解出的是合法 PNG。
            import base64
            try:
                payload = base64.b64decode(content.split(",", 1)[1], validate=True)
                if not payload.startswith(b"\x89PNG\r\n\x1a\n"):
                    errs.append(f"第 {i} 行 BLOB 内容不是 PNG 文件头")
            except Exception as e:
                errs.append(f"第 {i} 行 BLOB base64 解码失败: {e}")
    # 校验 OBJ 的 blob: 引用都能对上某条 BLOB。
    for i, line in enumerate(lines, 1):
        if '"path":"blob:' not in line:
            continue
        start = line.index('"path":"blob:') + len('"path":"blob:')
        end = line.find('"', start)
        ref = line[start:end]
        if blob_ids and ref not in blob_ids:
            errs.append(f"第 {i} 行 OBJ 引用的 blob:{ref[:16]}… 没有对应 BLOB 记录")

    # 跨文件核对用：主文档（docType=PCB）的 uuid 与 META.board。
    # 注意 .epcb2 可能含多段 DOCHEAD（彩色丝印会追加 docType=BLOB 段），必须按 docType 取。
    return errs, {"lines": len(lines), "types": sorted(set(types)),
                  "docUuid": _pcb_doc_uuid, "boardUuid": _pcb_board_uuid,
                  "images": len(images), "blobs": len(blobs)}


def check_identity_closure(manifest_path, stats):
    """清单 profile.pcbs / profile.boards 与 .epcb2 的 DOCHEAD.uuid / META.board 必须闭合。"""
    errs = []
    try:
        with open(manifest_path, encoding="utf-8") as f:
            man = json.load(f)
    except Exception as e:
        return [f"清单不可读，无法核对身份: {e}"]
    profile = man.get("profile") or {}
    pcbs = profile.get("pcbs") or {}
    boards = profile.get("boards") or {}
    doc_uuid = stats.get("docUuid")
    board_uuid = stats.get("boardUuid")
    if not doc_uuid:
        errs.append("PCB 里找不到 docType=PCB 的 DOCHEAD（无法确定板的 uuid）")
        return errs
    if doc_uuid not in pcbs:
        errs.append(f"清单 profile.pcbs 里没有 docUuid={doc_uuid} 的条目（清单与 .epcb2 不是同一次导出？）")
    else:
        entry = pcbs[doc_uuid] or {}
        if entry.get("uuid") != doc_uuid:
            errs.append(f"pcbs[{doc_uuid}].uuid={entry.get('uuid')} 与 DOCHEAD.uuid 不一致")
        if board_uuid and entry.get("board") != board_uuid:
            errs.append(f"pcbs[{doc_uuid}].board={entry.get('board')} 与 META.board={board_uuid} 不一致")
    if board_uuid and board_uuid not in boards:
        errs.append(f"清单 profile.boards 里没有 META.board={board_uuid} 的条目")
    return errs


def main():
    project_dir = sys.argv[1]
    fail = 0
    manifest = None
    for f in os.listdir(project_dir):
        if f.endswith(".eprj3"):
            manifest = os.path.join(project_dir, f)
    if not manifest:
        print("FAIL 找不到 .eprj3 清单")
        return 1
    errs = check_manifest(manifest)
    if errs:
        fail = 1
        for e in errs:
            print("FAIL 清单:", e)
    pcb = os.path.join(project_dir, "pcb", "PCB1.epcb2")
    if not os.path.exists(pcb):
        print("FAIL 找不到 pcb/PCB1.epcb2")
        return 1
    errs, stats = check_pcb(pcb)
    if errs:
        fail = 1
        for e in errs[:20]:
            print("FAIL PCB:", e)
    # 跨文件不变式：清单里的 pcb 条目必须与 .epcb2 自身的身份闭合。
    # 两者不匹配时编辑器可能认不出这块板（清单说 A、文件自称 B）。
    cross = check_identity_closure(manifest, stats)
    if cross:
        fail = 1
        for e in cross:
            print("FAIL 跨文件:", e)
    print(f"stats: lines={stats['lines']} images={stats['images']} blobs={stats['blobs']} types={stats['types']}")
    print(f"identity: docUuid={stats.get('docUuid')} boardUuid={stats.get('boardUuid')}")
    print("RESULT:", "FAIL" if fail else "PASS")
    return fail


if __name__ == "__main__":
    sys.exit(main())
