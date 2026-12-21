#include "eprj3exporter.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPoint>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr double kMmToMil = 1000.0 / 25.4;

QString randomHex16() {
    return QUuid::createUuid().toString(QUuid::Id128).left(16).toLower();
}

QString randomHex32() {
    return QUuid::createUuid().toString(QUuid::Id128).toLower();
}

QByteArray fmtNum(double v, int decimals = 3) {
    if (std::abs(v) < 0.0005) v = 0.0;
    QByteArray s = QByteArray::number(v, 'f', decimals);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    if (s == "-0") s = "0";
    return s;
}

QString mapBoardColor(const QString& maskColorKey) {
    if (maskColorKey.contains(QStringLiteral("黑"))) return QStringLiteral("black");
    if (maskColorKey.contains(QStringLiteral("红"))) return QStringLiteral("red");
    if (maskColorKey.contains(QStringLiteral("绿"))) return QStringLiteral("green");
    if (maskColorKey.contains(QStringLiteral("白"))) return QStringLiteral("white");
    if (maskColorKey.contains(QStringLiteral("黄"))) return QStringLiteral("yellow");
    if (maskColorKey.contains(QStringLiteral("紫"))) return QStringLiteral("purple");
    return QStringLiteral("blue");
}

QString mapSprayColor(const QString& finishKey) {
    if (finishKey.contains(QStringLiteral("喷锡")) || finishKey.contains(QStringLiteral("HASL"), Qt::CaseInsensitive)) {
        return QStringLiteral("silver");
    }
    return QStringLiteral("gold");
}

struct GridPt {
    int x = 0;
    int y = 0;
};

double pointToSegmentDistSq(const GridPt& p, const GridPt& a, const GridPt& b) {
    const double dx = double(b.x - a.x);
    const double dy = double(b.y - a.y);
    const double l2 = dx * dx + dy * dy;
    if (l2 <= 1e-12) {
        const double px = double(p.x - a.x);
        const double py = double(p.y - a.y);
        return px * px + py * py;
    }
    const double t = qBound(0.0, ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 1.0);
    const double projX = double(a.x) + t * dx;
    const double projY = double(a.y) + t * dy;
    const double ex = double(p.x) - projX;
    const double ey = double(p.y) - projY;
    return ex * ex + ey * ey;
}

void rdpSegment(const std::vector<GridPt>& pts, int start, int end, double epsSq, std::vector<uint8_t>& keep) {
    if (end <= start + 1) return;
    double maxDistSq = -1.0;
    int maxIdx = -1;
    for (int i = start + 1; i < end; ++i) {
        const double d2 = pointToSegmentDistSq(pts[i], pts[start], pts[end]);
        if (d2 > maxDistSq) {
            maxDistSq = d2;
            maxIdx = i;
        }
    }
    if (maxDistSq > epsSq && maxIdx > start && maxIdx < end) {
        keep[size_t(maxIdx)] = 1;
        rdpSegment(pts, start, maxIdx, epsSq, keep);
        rdpSegment(pts, maxIdx, end, epsSq, keep);
    }
}

std::vector<GridPt> simplifyClosedLoop(const std::vector<GridPt>& loop, double eps) {
    const int n = int(loop.size());
    if (n <= 4 || eps <= 0.0) return loop;

    // 保留包围盒极值点（防止简化导致图层外接框收缩、影响与板框的精确配准）
    int idxMinX = 0, idxMaxX = 0, idxMinY = 0, idxMaxY = 0;
    for (int i = 1; i < n; ++i) {
        if (loop[i].x < loop[idxMinX].x) idxMinX = i;
        if (loop[i].x > loop[idxMaxX].x) idxMaxX = i;
        if (loop[i].y < loop[idxMinY].y) idxMinY = i;
        if (loop[i].y > loop[idxMaxY].y) idxMaxY = i;
    }

    // 找距离 idxMinX 最远的点作为闭合环分割点
    int split = idxMaxX;
    if (split == idxMinX) split = (idxMinX + n / 2) % n;

    // 按 idxMinX 旋转数组
    std::vector<GridPt> rot;
    rot.reserve(size_t(n) + 1);
    for (int i = 0; i < n; ++i) rot.push_back(loop[size_t((idxMinX + i) % n)]);
    rot.push_back(rot[0]);

    const int splitRot = (split - idxMinX + n) % n;
    std::vector<uint8_t> keep(rot.size(), 0);
    keep[0] = 1;
    keep[size_t(splitRot)] = 1;
    keep[size_t(n)] = 1;
    keep[size_t((idxMaxX - idxMinX + n) % n)] = 1;
    keep[size_t((idxMinY - idxMinX + n) % n)] = 1;
    keep[size_t((idxMaxY - idxMinX + n) % n)] = 1;

    const double epsSq = eps * eps;
    // 对所有预置锚点之间的分段执行 RDP
    int segStart = 0;
    for (int i = 1; i <= n; ++i) {
        if (keep[size_t(i)]) {
            rdpSegment(rot, segStart, i, epsSq, keep);
            segStart = i;
        }
    }

    std::vector<GridPt> out;
    out.reserve(size_t(n));
    for (int i = 0; i < n; ++i) {
        if (keep[size_t(i)]) out.push_back(rot[size_t(i)]);
    }
    return out.size() >= 3 ? out : loop;
}

struct VectorizedLayer {
    bool valid = false;
    double startXMil = 0.0;
    double startYMil = 0.0;
    double widthMil = 0.0;
    double heightMil = 0.0;
    int subpathCount = 0;
    QByteArray pathJson; // TPcbComplexPolygon JSON array: [[x0,y0,"L",x1,y1,...],...]
};

/**
 * @brief 将二值掩膜图（白色 >128 为实心前景）精确矢量化为 JLCEDA Pro TPcbComplexPolygon。
 *        采用像素边界有向边追踪（外轮廓在 Y-up 坐标系下为逆时针 +面积，内洞为顺时针 -面积），
 *        自动合并共线边并按紧包围盒定位，保证多图层 0.001 mil 级配准且零自交。
 */
VectorizedLayer vectorizeBinaryMask(
    const QImage& rawMask,
    double boardWidthMil,
    double boardHeightMil,
    bool mirrorX,
    bool simplifyContours)
{
    VectorizedLayer res;
    if (rawMask.isNull() || rawMask.width() <= 0 || rawMask.height() <= 0) return res;

    QImage img = (rawMask.format() == QImage::Format_RGB32 || rawMask.format() == QImage::Format_ARGB32)
        ? rawMask
        : rawMask.convertToFormat(QImage::Format_RGB32);
    if (mirrorX) img = img.mirrored(true, false);

    // 开启轮廓简化时，若原图分辨率远超 PCB 物理制程极限（~0.085 mm/px），
    // 先按制程分辨率适度降采样再矢量化，可避免生成数十万微米级锯齿顶点导致嘉立创 Gerber 导出卡顿或超时
    if (simplifyContours) {
        const double boardLongMm = qMax(boardWidthMil, boardHeightMil) / kMmToMil;
        const int maxUsefulPx = qBound(480, int(std::round(boardLongMm / 0.085)), 1280);
        const int curLongPx = qMax(img.width(), img.height());
        if (curLongPx > maxUsefulPx) {
            const double scale = double(maxUsefulPx) / double(curLongPx);
            const int tw = qMax(16, int(std::round(img.width() * scale)));
            const int th = qMax(16, int(std::round(img.height() * scale)));
            img = img.scaled(tw, th, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    }

    const int imgW = img.width();
    const int imgH = img.height();

    // 1. 提取二值位图与紧包围盒
    std::vector<uint8_t> bin(size_t(imgW) * size_t(imgH), 0);
    int minX = imgW, maxX = -1, minY = imgH, maxY = -1;
    for (int y = 0; y < imgH; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        uint8_t *dst = bin.data() + size_t(y) * size_t(imgW);
        for (int x = 0; x < imgW; ++x) {
            // 原始未反色层均为灰度 0/255，取绿色通道最快且与 qGray 一致
            if (qGreen(line[x]) > 128) {
                dst[x] = 1;
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) return res;

    const int bw = maxX - minX + 1;
    const int bh = maxY - minY + 1;
    const int gw = bw + 1;
    const int gh = bh + 1;

    // 2. 在紧包围盒局部网格 [0..bw] x [0..bh] 上构建有向边界边掩码（4 bit = 4 方向）
    // 方向定义（屏幕坐标 gy 向下）：0=右(+1,0)  1=下(0,+1)  2=左(-1,0)  3=上(0,-1)
    // 映射到 PCB Y-up 坐标后：前景在边左侧 => 外轮廓逆时针 (+面积)，内洞顺时针 (-面积)
    std::vector<uint8_t> outEdges(size_t(gw) * size_t(gh), 0);
    // 用“相邻像素 0/1 转场”一次生成全部边界边，替代原先对每个前景像素做 4 次
    // neighbor 判断（含越界检查与两次乘加）。转场只发生在真实边界上，写入次数与
    // 边数同阶，且每条边的方向/位置与原实现逐条对应，输出位图完全一致。
    // 水平转场：决定竖直边（dir=1 下 / dir=3 上）。
    for (int ly = 0; ly < bh; ++ly) {
        const uint8_t *row = bin.data() + size_t(ly + minY) * size_t(imgW) + minX;
        uint8_t *e0 = outEdges.data() + size_t(ly) * size_t(gw);
        uint8_t *e1 = e0 + gw;
        int prev = 0;
        for (int lx = 0; lx < bw; ++lx) {
            const int cur = row[lx];
            if (cur != prev) {
                if (cur) e0[lx] |= uint8_t(1u << 1);       // 左方为背景：左边 (lx,ly)->(lx,ly+1)，dir=1
                else     e1[lx] |= uint8_t(1u << 3);       // 右方为背景：右边 (lx,ly+1)->(lx,ly)，dir=3
            }
            prev = cur;
        }
        if (prev) e1[bw] |= uint8_t(1u << 3);              // 行末仍为前景：最右侧边 dir=3
    }
    // 垂直转场：决定水平边（dir=2 左 / dir=0 右）。
    for (int ly = 0; ly + 1 < bh; ++ly) {
        const uint8_t *row = bin.data() + size_t(ly + minY) * size_t(imgW) + minX;
        const uint8_t *nrow = row + imgW;
        uint8_t *e1 = outEdges.data() + size_t(ly + 1) * size_t(gw);
        for (int lx = 0; lx < bw; ++lx) {
            if (row[lx] == nrow[lx]) continue;
            if (nrow[lx]) e1[lx + 1] |= uint8_t(1u << 2);  // 下方为前景、上方背景：上边 dir=2
            else          e1[lx] |= uint8_t(1u << 0);      // 下方为背景：下边 dir=0
        }
    }
    // 首行上边、末行下边（越过 bbox 即视为背景）。
    {
        const uint8_t *row = bin.data() + size_t(minY) * size_t(imgW) + minX;
        uint8_t *e0 = outEdges.data();
        for (int lx = 0; lx < bw; ++lx)
            if (row[lx]) e0[lx + 1] |= uint8_t(1u << 2);
    }
    // 末行下边：bh==1 时与首行同一行，按位或幂等，无需额外分支。
    {
        const uint8_t *row = bin.data() + size_t(bh - 1 + minY) * size_t(imgW) + minX;
        uint8_t *e1 = outEdges.data() + size_t(bh) * size_t(gw);
        for (int lx = 0; lx < bw; ++lx)
            if (row[lx]) e1[lx] |= uint8_t(1u << 0);
    }

    static constexpr int kDx[4] = { 1, 0, -1, 0 };
    static constexpr int kDy[4] = { 0, 1, 0, -1 };

    // 3. 追踪全部闭合无交轮廓环并合并共线顶点
    std::vector<std::vector<GridPt>> loops;
    loops.reserve(256);
    // 复用单个追踪缓冲：每环都新建 vector 会产生十万级 malloc/free（148,887 环实测）。
    // 追踪完再拷贝进 loops，输出顺序与内容不变。
    std::vector<GridPt> loopBuf;
    loopBuf.reserve(256);

    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            const size_t startIdx = size_t(gy) * size_t(gw) + size_t(gx);
            while (outEdges[startIdx] != 0) {
                int startDir = 0;
                while (startDir < 4 && !(outEdges[startIdx] & (1u << startDir))) ++startDir;
                if (startDir >= 4) break;

                loopBuf.clear();

                int cx = gx;
                int cy = gy;
                int dir = startDir;
                int prevDir = -1;
                int firstDir = startDir;

                while (true) {
                    const size_t idx = size_t(cy) * size_t(gw) + size_t(cx);
                    outEdges[idx] &= uint8_t(~(1u << dir));

                    if (dir != prevDir) {
                        loopBuf.push_back(GridPt{cx, cy});
                    }
                    prevDir = dir;
                    cx += kDx[dir];
                    cy += kDy[dir];

                    if (cx == gx && cy == gy) {
                        // 若末尾方向与起点方向一致，合并首尾共线点
                        if (loopBuf.size() > 2 && prevDir == firstDir) {
                            loopBuf.erase(loopBuf.begin());
                        }
                        break;
                    }

                    const uint8_t avail = outEdges[size_t(cy) * size_t(gw) + size_t(cx)];
                    // 优先左转 (dir+3)%4 消解棋盘鞍点，其次直行 dir，其次右转 (dir+1)%4
                    const int pref[3] = { (dir + 3) & 3, dir, (dir + 1) & 3 };
                    int nextDir = -1;
                    for (int k = 0; k < 3; ++k) {
                        if (avail & (1u << pref[k])) {
                            nextDir = pref[k];
                            break;
                        }
                    }
                    if (nextDir < 0) break;
                    dir = nextDir;
                }

                if (loopBuf.size() >= 3) {
                    if (simplifyContours) {
                        // 过滤 1 像素级不可制造的孤立粉尘环（面积 <= 1.5 px²），大幅减轻嘉立创 Gerber 布尔运算负担
                        qint64 area2 = 0;
                        for (size_t i = 0; i < loopBuf.size(); ++i) {
                            const GridPt& a = loopBuf[i];
                            const GridPt& b = loopBuf[(i + 1) % loopBuf.size()];
                            area2 += qint64(a.x) * qint64(b.y) - qint64(b.x) * qint64(a.y);
                        }
                        if (std::abs(area2) <= 3) continue;
                        if (loopBuf.size() > 6) {
                            loopBuf = simplifyClosedLoop(loopBuf, 0.68);
                        }
                    }
                    loops.push_back(loopBuf);
                }
            }
        }
    }

    if (loops.empty()) return res;

    // 4. 计算紧包围盒对应的 PCB 世界位置与居中局部 mil 坐标
    const double scaleX = boardWidthMil / double(imgW);
    const double scaleY = boardHeightMil / double(imgH);
    res.startXMil = double(minX) * scaleX;
    res.startYMil = boardHeightMil - double(minY) * scaleY;
    res.widthMil  = double(bw) * scaleX;
    res.heightMil = double(bh) * scaleY;
    res.subpathCount = int(loops.size());

    const double halfW = res.widthMil * 0.5;
    const double halfH = res.heightMil * 0.5;

    // 坐标只依赖整数网格下标：x ∈ [0,bw]、y ∈ [0,bh]，全图最多 bw+1 + bh+1 个不同取值。
    // 逐顶点调用 fmtNum 会重复格式化同一批数字上百万次，这里先建好字符串表再查表，
    // 输出与逐次 fmtNum 完全一致（同一个 double 的同一个格式化结果）。
    std::vector<QByteArray> coordX(size_t(bw) + 1);
    std::vector<QByteArray> coordY(size_t(bh) + 1);
    for (int i = 0; i <= bw; ++i) coordX[size_t(i)] = fmtNum(double(i) * scaleX - halfW, 2);
    for (int i = 0; i <= bh; ++i) coordY[size_t(i)] = fmtNum(halfH - double(i) * scaleY, 2);

    // 估算输出字节数以减少重分配
    size_t estVertices = 0;
    for (const auto& lp : loops) estVertices += lp.size();
    QByteArray json;
    json.reserve(int(estVertices * 18 + loops.size() * 40 + 16));
    json.append('[');

    for (size_t li = 0; li < loops.size(); ++li) {
        const auto& lp = loops[li];
        if (li > 0) json.append(',');
        json.append('[');
        const QByteArray &x0 = coordX[size_t(lp[0].x)];
        const QByteArray &y0 = coordY[size_t(lp[0].y)];
        json.append(x0);
        json.append(',');
        json.append(y0);
        json.append(",\"L\"");
        for (size_t vi = 1; vi < lp.size(); ++vi) {
            json.append(',');
            json.append(coordX[size_t(lp[vi].x)]);
            json.append(',');
            json.append(coordY[size_t(lp[vi].y)]);
        }
        // 显式闭合回起点
        json.append(',');
        json.append(x0);
        json.append(',');
        json.append(y0);
        json.append(']');
    }
    json.append(']');

    res.pathJson = std::move(json);
    res.valid = true;
    return res;
}

struct BlobEntry {
    QString hash;
    QString fileName;
    QByteArray dataUri;
};

QString encodePngToBlob(const QImage& img, bool mirrorX, const QString& fileName, QVector<BlobEntry>& blobs) {
    if (img.isNull()) return QString();
    QImage out = mirrorX ? img.mirrored(true, false) : img;
    QByteArray pngBytes;
    QBuffer buf(&pngBytes);
    buf.open(QIODevice::WriteOnly);
    if (!out.save(&buf, "PNG")) return QString();

    QByteArray dataUri = "data:image/png;base64," + pngBytes.toBase64();
    // 规范要求（TMBlob）：id 为 content 原文（data URL 字符串）的 SHA-256 十六进制（64 字符小写）
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(dataUri, QCryptographicHash::Sha256).toHex());

    bool exists = false;
    for (const BlobEntry& b : blobs) {
        if (b.hash == hash) { exists = true; break; }
    }
    if (!exists) {
        blobs.append(BlobEntry{hash, fileName, std::move(dataUri)});
    }
    return hash;
}

QByteArray jsonCompact(const QJsonObject& obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

QByteArray makeRecord(const QString& type, int& ticket, const QString& id, const QByteArray& payloadJson) {
    ++ticket;
    QByteArray line;
    line.reserve(payloadJson.size() + 96);
    line.append("{\"type\":\"");
    line.append(type.toUtf8());
    line.append("\",\"ticket\":");
    line.append(QByteArray::number(ticket));
    if (!id.isEmpty()) {
        line.append(",\"id\":");
        // 利用 QJsonDocument 保证特殊字符（如 ["LAYER",1] 中的引号）正确转义
        QJsonObject tmp;
        tmp.insert(QStringLiteral("i"), id);
        const QByteArray enc = QJsonDocument(tmp).toJson(QJsonDocument::Compact);
        // enc = {"i":"..."} -> 取冒号后到末尾前一位
        line.append(enc.mid(5, enc.size() - 6));
    }
    line.append("}||");
    line.append(payloadJson);
    line.append("|\n");
    return line;
}

QByteArray makeRecordObj(const QString& type, int& ticket, const QString& id, const QJsonObject& payload) {
    return makeRecord(type, ticket, id, jsonCompact(payload));
}

} // namespace

QString Eprj3Exporter::sanitizeProjectName(const QString& rawName) {
    QString s = rawName.trimmed();
    s.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]+")), QStringLiteral("_"));
    s.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral("_"));
    while (s.endsWith(QLatin1Char('.'))) s.chop(1);
    if (s.isEmpty()) s = QStringLiteral("PCB_Art");
    if (s.size() > 64) s = s.left(64);
    return s;
}

QString Eprj3Exporter::defaultProjectsDirectory() {
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString lceda = QDir(docs).filePath(QStringLiteral("LCEDA-Pro/projects"));
    if (QDir(lceda).exists()) return lceda;
    const QString easyeda = QDir(docs).filePath(QStringLiteral("EasyEDA-Pro/projects"));
    if (QDir(easyeda).exists()) return easyeda;
    return docs.isEmpty() ? QDir::homePath() : docs;
}

bool Eprj3Exporter::recoverInterruptedExport(const QString& projectDirPath, QString* outDetail) {
    if (projectDirPath.isEmpty()) return false;
    const QDir projectDir(projectDirPath);
    const QString journalPath = projectDir.filePath(QStringLiteral(".eprj3-export.journal"));
    QFile journal(journalPath);
    if (!journal.exists()) return false;
    if (!journal.open(QIODevice::ReadOnly)) {
        if (outDetail) *outDetail = QStringLiteral("检测到未完成的导出，但无法读取事务日志：%1").arg(journalPath);
        return false;
    }
    const QByteArray journalBytes = journal.readAll();
    journal.close();
    QJsonParseError parseErr{};
    const QJsonDocument jdoc = QJsonDocument::fromJson(journalBytes, &parseErr);
    if (jdoc.isNull() || !jdoc.isObject()) {
        // 日志损坏（截断/非 JSON）时旧路径会得到空对象：所有摘要为空 ⇒ 落入“无需回滚”的
        // 末尾分支 ⇒ 把 .prev 与日志一并删除，唯一可信的旧 PCB 备份就丢了。
        // 正确做法是保留现场、交人工检查（EPRJ-4）。
        if (outDetail) *outDetail = QStringLiteral(
            "检测到事务日志损坏、无法解析，无法判断上次导出中断在哪一步；已保留备份与日志：%1").arg(journalPath);
        return false;
    }
    const QJsonObject obj = jdoc.object();

    const QString pcbName = obj.value(QStringLiteral("epcb2")).toString(QStringLiteral("PCB1.epcb2"));
    const QString pcbPath = projectDir.filePath(QStringLiteral("pcb/") + pcbName);
    const QString eprj3Name = projectDir.dirName() + QStringLiteral(".eprj3");
    const QString eprj3Path = projectDir.filePath(eprj3Name);
    const QString prevPath = pcbPath + QStringLiteral(".prev");
    const QString newPcbSha = obj.value(QStringLiteral("newPcbSha256")).toString();
    const QString newManifestSha = obj.value(QStringLiteral("newManifestSha256")).toString();
    const QString prevPcbSha = obj.value(QStringLiteral("prevPcbSha256")).toString();
    if (newPcbSha.isEmpty() || newManifestSha.isEmpty()) {
        // 结构上能解析但缺关键摘要：同样无法判断状态，不能静默当作“无需回滚”而删备份。
        if (outDetail) *outDetail = QStringLiteral(
            "事务日志缺少关键字段、无法判断上次导出中断在哪一步；已保留备份与日志：%1").arg(journalPath);
        return false;
    }

    auto digest = [](const QString& path) -> QString {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return QString();
        return QString::fromLatin1(QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex());
    };

    const QString pcbSha = digest(pcbPath);
    const QString manifestSha = digest(eprj3Path);

    bool repaired = false;
    // 修复失败（回滚写入失败、备份恢复失败、清理新 PCB 失败）时必须保留 .prev 与日志：
    // 它们是唯一可信的备份与重试线索。旧代码在分支判完后无条件删除，等于把工程最后的
    // 退路也清掉，停在「新 PCB + 旧清单」且无法再次自动恢复（EPRJ-3）。
    bool keepArtifacts = false;
    QString detail;
    if (!newManifestSha.isEmpty() && manifestSha == newManifestSha) {
        // 清单已是本次导出的新内容 ⇒ PCB 与清单都已提交，只需收尾。
        detail = QStringLiteral("上次导出实际已完成，仅残留事务日志，已清理。");
    } else if (!newPcbSha.isEmpty() && pcbSha == newPcbSha) {
        // PCB 已替换而清单仍是旧的 ⇒ 回滚 PCB 到 .prev，恢复“旧 PCB + 旧清单”。
        // 只有在日志里记过旧 PCB 摘要、且 .prev 确实与之相符时才敢回滚：
        // 否则 .prev 可能是被截断的备份或上一次留下的陈旧文件，rename 回去等于毁掉工程。
        bool canRollback = false;
        QByteArray prevBytes;
        if (!prevPcbSha.isEmpty() && QFile::exists(prevPath)) {
            QFile prevFile(prevPath);
            if (prevFile.open(QIODevice::ReadOnly)) {
                prevBytes = prevFile.readAll();
                prevFile.close();
                const QString actualPrev = QString::fromLatin1(
                    QCryptographicHash::hash(prevBytes, QCryptographicHash::Sha256).toHex());
                canRollback = (actualPrev == prevPcbSha);
            }
        }
        if (canRollback) {
            // 回滚本身也必须抗断电：用 QSaveFile 原子替换（写同目录临时文件后改名）。
            // 旧实现是「先 QFile::remove(pcbPath) 再 rename(.prev→pcb)」——两步之间断电会留下
            // 「PCB 缺失 + .prev 仍在」，而下次恢复会把 .prev 当无用文件删掉，唯一一份旧 PCB 就丢了。
            QSaveFile rf(pcbPath);
            bool rolled = rf.open(QIODevice::WriteOnly) && rf.write(prevBytes) == prevBytes.size();
            if (rolled) rolled = rf.commit();
            else rf.cancelWriting();
            repaired = rolled;
            keepArtifacts = !rolled;
            detail = repaired ? QStringLiteral("上次导出在提交清单前被中断，已把 PCB 回滚到上一版本。")
                              : QStringLiteral("上次导出被中断，PCB 回滚失败（已保留 .prev 与日志，可重试）：%1").arg(pcbPath);
        } else {
            // 没有可信的旧 PCB 备份：只能移除这次写进去的新 PCB，让工程停在
            // 「旧清单 + 缺 PCB」这种一眼可见的缺失状态，而不是静默的不一致。
            const bool removed = QFile::remove(pcbPath);
            repaired = removed || !QFile::exists(pcbPath);
            keepArtifacts = !repaired;
            detail = repaired
                ? QStringLiteral("上次导出在提交清单前被中断，且没有可用的 PCB 备份，已移除新建的 PCB；请重新导出该工程。")
                : QStringLiteral("上次导出被中断，清理 PCB 失败：%1").arg(pcbPath);
        }
    } else if (!QFile::exists(pcbPath) && !prevPcbSha.isEmpty() && QFile::exists(prevPath)) {
        // PCB 缺失但备份可信：上次恢复在回滚途中被打断（旧版 remove→rename 的窗口），
        // 或其它原因留下的状态。把 .prev 放回，而不是当「无需回滚」把它一并删掉。
        QFile prevFile(prevPath);
        QByteArray prevBytes;
        bool ok = false;
        if (prevFile.open(QIODevice::ReadOnly)) {
            prevBytes = prevFile.readAll();
            prevFile.close();
            ok = QString::fromLatin1(QCryptographicHash::hash(prevBytes, QCryptographicHash::Sha256).toHex())
                 == prevPcbSha;
        }
        if (ok) {
            QSaveFile rf(pcbPath);
            bool restored = rf.open(QIODevice::WriteOnly) && rf.write(prevBytes) == prevBytes.size();
            if (restored) restored = rf.commit();
            else rf.cancelWriting();
            repaired = restored;
            keepArtifacts = !restored;
            detail = restored ? QStringLiteral("检测到 PCB 缺失但备份可信，已从备份恢复上一版本 PCB。")
                              : QStringLiteral("PCB 缺失，备份恢复失败（已保留 .prev 与日志，可重试）：%1").arg(pcbPath);
        } else {
            detail = QStringLiteral("上次导出已中断，PCB 保持上一版本，未发现不一致。");
        }
    } else {
        // PCB 未被替换（仍是旧的或不存在）⇒ 无需回滚。
        detail = QStringLiteral("上次导出已中断，PCB 保持上一版本，未发现不一致。");
    }
    if (!keepArtifacts) {
        QFile::remove(prevPath);
        QFile::remove(journalPath);
    }
    if (outDetail) *outDetail = detail;
    return repaired;
}

Eprj3ExportResult Eprj3Exporter::exportProject(const Eprj3ExportInput& input, const Eprj3ExportOptions& options) {
    Eprj3ExportResult result;

    if (options.parentDirectory.isEmpty()) {
        result.errorMessage = QStringLiteral("导出父目录不能为空。");
        return result;
    }
    if (!std::isfinite(options.widthMm) || !std::isfinite(options.heightMm)
        || options.widthMm < 0.1 || options.heightMm < 0.1
        || options.widthMm > 1000.0 || options.heightMm > 1000.0) {
        result.errorMessage = QStringLiteral("板子物理尺寸必须是 0.1–1000 mm 之间的有限数值。");
        return result;
    }
    // F06：层按 X/Y 独立比例拉伸，但板框圆角与孔 PAD 目前按短边等比生成，
    // 宽高比与源图不一致时圆角会变成圆而非椭圆、孔与开窗错位。在几何支持非等比之前，
    // 明确拒绝非等比尺寸，避免静默产出错误的制造文件。
    {
        const QSize refSize = input.sourceSize.isValid() && !input.sourceSize.isEmpty()
            ? input.sourceSize
            : (!input.topCopper.isNull() ? input.topCopper.size() : QSize());
        if (refSize.width() > 0 && refSize.height() > 0) {
            const double srcAspect = double(refSize.width()) / double(refSize.height());
            // 用「按源图比例由宽度推得的高度」与用户高度比较：
            // 容差 = expectedH × 1% + 高度舍入 0.005mm + 宽度舍入 0.005mm 经比例放大的量。
            // 这样极端长宽比下（由宽度反推的 expectedH 很大时）宽度两位小数的舍入不会被误判为不等比。
            const double expectedH = options.widthMm / srcAspect;
            const double tolH = expectedH * 0.01 + 0.005 + 0.005 / srcAspect;
            if (std::abs(options.heightMm - expectedH) > tolH) {
                result.errorMessage = QStringLiteral(
                    "板子宽高比（%1:%2）与源图宽高比（%3:%4）不一致，会导致板框圆角与孔位错位；"
                    "请使用与源图等比的宽高尺寸（可勾选锁定纵横比自动计算）后再导出。")
                    .arg(options.widthMm, 0, 'f', 2).arg(options.heightMm, 0, 'f', 2)
                    .arg(refSize.width()).arg(refSize.height());
                return result;
            }
        }
    }

    const QString projectName = sanitizeProjectName(options.projectName);
    const QString projectDir = QDir(options.parentDirectory).filePath(projectName);
    const QString pcbDir = QDir(projectDir).filePath(QStringLiteral("pcb"));
    if (!QDir().mkpath(pcbDir)) {
        result.errorMessage = QStringLiteral("无法创建工程目录：%1").arg(pcbDir);
        return result;
    }

    const QString eprj3Path = QDir(projectDir).filePath(projectName + QStringLiteral(".eprj3"));
    const QString epcb2Path = QDir(pcbDir).filePath(QStringLiteral("PCB1.epcb2"));

    // F15 崩溃原子性：PCB 与清单纯 rename 无法做到跨文件原子，进程在两次提交之间被杀
    // 会留下“新 PCB + 旧清单”。这里在动手前先写一份事务日志（记录旧文件的字节数/摘要），
    // 成功提交后删除；若日志残留，说明上次导出被中断，由 Eprj3Exporter::recoverInterruptedExport
    // 在下次打开该工程时回滚到一致状态。
    const QString journalPath = QDir(projectDir).filePath(QStringLiteral(".eprj3-export.journal"));

    // F15：若上次导出在本目录被中断（日志残留），先把它修复到一致状态再开始新导出。
    // 这样即使调用方不主动调用恢复接口，下一次导出也会自愈。
    recoverInterruptedExport(projectDir, nullptr);
    // 恢复没成功时（.prev 与日志被刻意保留），**不能**继续：下面这段导出会把磁盘上那份
    // 不一致的新 PCB 当作“上一版本”备份，覆盖掉唯一可信的旧备份；若随后写 PCB 又失败，
    // 还会把刚保护下来的日志删掉，工程停在「新 PCB + 旧清单」且再无恢复线索。
    if (QFile::exists(journalPath)) {
        result.errorMessage = QStringLiteral(
            "该工程上一次导出被中断，且自动恢复未成功（已保留备份与事务日志）：%1\n"
            "常见原因是磁盘空间不足或目录/文件只读。请先解决后重新导出；本次未改动任何文件。")
            .arg(journalPath);
        return result;
    }

    const QString ownerUuid = randomHex32();
    const QString clientId  = randomHex16();
    const QString boardUuid = randomHex16();
    const QString pcbUuid   = randomHex16();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QString nowStr = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));

    const double artWMil = options.widthMm * kMmToMil;
    const double artHMil = options.heightMm * kMmToMil;
    const double shortMil = qMin(artWMil, artHMil);

    const QSize refArtSize = input.sourceSize.isValid() && !input.sourceSize.isEmpty()
        ? input.sourceSize
        : (!input.topCopper.isNull() ? input.topCopper.size() : QSize(1000, 1000));
    const BoardShape::PixelGeometry pg = BoardShape::resolvePixelGeometry(input.boardShape, refArtSize, false);
    const double W = (pg.artWidth > 0 && pg.width > 0) ? (artWMil * double(pg.width) / double(pg.artWidth)) : artWMil;
    const double H = (pg.artHeight > 0 && pg.height > 0) ? (artHMil * double(pg.height) / double(pg.artHeight)) : artHMil;

    // ==================== 1. 生成 <ProjectName>.eprj3 清单 ====================
    const QString descText = QStringLiteral("Generated by PCB_lightgraph (%1, %2, %3x%4 mm)")
        .arg(input.doubleSided ? QStringLiteral("Double-Sided") : QStringLiteral("Backlit"))
        .arg(input.colorSilk ? QStringLiteral("Color Silkscreen") : QStringLiteral("Normal Silkscreen"))
        .arg(options.widthMm, 0, 'f', 1)
        .arg(options.heightMm, 0, 'f', 1);

    QJsonObject boardEntry;
    boardEntry[QStringLiteral("uuid")] = boardUuid;
    boardEntry[QStringLiteral("title")] = QStringLiteral("Board1");
    boardEntry[QStringLiteral("zIndex")] = 1;

    QJsonObject pcbEntry;
    pcbEntry[QStringLiteral("uuid")] = pcbUuid;
    pcbEntry[QStringLiteral("title")] = QStringLiteral("PCB1");
    pcbEntry[QStringLiteral("board")] = boardUuid;
    pcbEntry[QStringLiteral("parent_uuid")] = QString();
    pcbEntry[QStringLiteral("source")] = QString();
    pcbEntry[QStringLiteral("version")] = QString::number(nowMs);
    pcbEntry[QStringLiteral("updateTime")] = double(nowMs);

    QJsonObject boardsMap;
    boardsMap[boardUuid] = boardEntry;
    QJsonObject pcbsMap;
    pcbsMap[pcbUuid] = pcbEntry;
    QJsonObject ownerObj;
    ownerObj[QStringLiteral("uuid")] = ownerUuid;

    QJsonObject profile;
    profile[QStringLiteral("boards")] = boardsMap;
    profile[QStringLiteral("schematics")] = QJsonObject();
    profile[QStringLiteral("sheets")] = QJsonObject();
    profile[QStringLiteral("pcbs")] = pcbsMap;
    profile[QStringLiteral("panels")] = QJsonObject();
    profile[QStringLiteral("blockSymbols")] = QJsonObject();
    profile[QStringLiteral("owner")] = ownerObj;
    profile[QStringLiteral("simSchematics")] = QJsonObject();
    profile[QStringLiteral("simulations")] = QJsonObject();

    QJsonObject cfg;
    cfg[QStringLiteral("defaultSheet")] = QString();
    cfg[QStringLiteral("settings")] = QJsonObject();

    QJsonObject manifest;
    manifest[QStringLiteral("name")] = projectName;
    manifest[QStringLiteral("owner_uuid")] = ownerUuid;
    manifest[QStringLiteral("creator_uuid")] = ownerUuid;
    manifest[QStringLiteral("created_at")] = nowStr;
    manifest[QStringLiteral("updated_at")] = nowStr;
    manifest[QStringLiteral("modifier_uuid")] = ownerUuid;
    manifest[QStringLiteral("content")] = descText;
    manifest[QStringLiteral("archive")] = false;
    manifest[QStringLiteral("cbb_project")] = 0;
    manifest[QStringLiteral("thumb")] = QString();
    manifest[QStringLiteral("ticket")] = 1;
    manifest[QStringLiteral("g_ticket")] = 1;
    manifest[QStringLiteral("boards")] = QJsonArray();
    manifest[QStringLiteral("block_symbol_attrs_groups")] = QJsonObject();
    manifest[QStringLiteral("default_sheet")] = QString();
    manifest[QStringLiteral("branch_uuid")] = QString();
    manifest[QStringLiteral("pcb_count")] = 1;
    manifest[QStringLiteral("format")] = QStringLiteral("folder");
    manifest[QStringLiteral("profile")] = profile;
    manifest[QStringLiteral("config")] = cfg;

    // ==================== 2. 生成 pcb/PCB1.epcb2（UTF-8, LF, '|' 结尾） ====================
    QByteArray out;
    out.reserve(512 * 1024);
    int ticket = 0;

    // 2.1 DOCHEAD + META + CANVAS
    QJsonObject userObj;
    userObj[QStringLiteral("uuid")] = ownerUuid;
    userObj[QStringLiteral("nickname")] = QStringLiteral("PCB_lightgraph");
    userObj[QStringLiteral("username")] = QStringLiteral("PCB_lightgraph");
    userObj[QStringLiteral("avatar")] = QString();

    QJsonObject docHead;
    docHead[QStringLiteral("docType")] = QStringLiteral("PCB");
    docHead[QStringLiteral("client")] = clientId;
    docHead[QStringLiteral("uuid")] = pcbUuid;
    docHead[QStringLiteral("updateTime")] = double(nowMs);
    docHead[QStringLiteral("version")] = QString::number(nowMs);
    docHead[QStringLiteral("editVersion")] = QStringLiteral("4.1.126");
    docHead[QStringLiteral("user")] = userObj;
    out.append(makeRecordObj(QStringLiteral("DOCHEAD"), ticket, QString(), docHead));

    QJsonObject meta;
    meta[QStringLiteral("title")] = QStringLiteral("PCB1");
    meta[QStringLiteral("parent")] = QString();
    meta[QStringLiteral("source")] = QString();
    meta[QStringLiteral("board")] = boardUuid;
    // 官方 TMPcb 的必填字段是 board/parent/title/source/zIndex/folder。
    // 早期这里把 zIndex 写成 null 且漏了 folder，用官方 validate-source.js 校验会报
    // SCHEMA_REQUIRED（缺少必填字段 "folder"）。zIndex 实际含义是 PCB 在工程树中的排序位。
    meta[QStringLiteral("zIndex")] = 1;
    meta[QStringLiteral("folder")] = QString();
    out.append(makeRecordObj(QStringLiteral("META"), ticket, QStringLiteral("META"), meta));

    QJsonObject canvas;
    canvas[QStringLiteral("originX")] = 0;
    canvas[QStringLiteral("originY")] = 0;
    canvas[QStringLiteral("unit")] = QStringLiteral("mm");
    canvas[QStringLiteral("gridXSize")] = 5;
    canvas[QStringLiteral("gridYSize")] = 5;
    canvas[QStringLiteral("snapXSize")] = 5;
    canvas[QStringLiteral("snapYSize")] = 5;
    canvas[QStringLiteral("altSnapXSize")] = 1;
    canvas[QStringLiteral("altSnapYSize")] = 1;
    canvas[QStringLiteral("gridType")] = QStringLiteral("OUTLETS");
    canvas[QStringLiteral("multiGridType")] = QStringLiteral("NONE");
    canvas[QStringLiteral("multiGridRatio")] = 5;
    canvas[QStringLiteral("highlightValue")] = 0.5;
    canvas[QStringLiteral("layerBrightness")] = QStringLiteral("NORMAL");
    out.append(makeRecordObj(QStringLiteral("CANVAS"), ticket, QStringLiteral("CANVAS"), canvas));

    // 2.2 标准双面板层表与物理叠层
    struct LayerSpec {
        int id; const char* type; const char* name; bool use; bool show;
        const char* activeCol; double activeTrans; const char* inactiveCol;
    };
    static constexpr LayerSpec kLayers[] = {
        { 1,  "TOP",             "Top Layer",               true,  true,  "#ff0000", 1.0, "#7f0000" },
        { 2,  "BOTTOM",          "Bottom Layer",            true,  true,  "#0000ff", 1.0, "#00007f" },
        { 3,  "TOP_SILK",        "Top Silkscreen Layer",    true,  true,  "#ffcc00", 1.0, "#7f6600" },
        { 4,  "BOT_SILK",        "Bottom Silkscreen Layer", true,  true,  "#66cc33", 1.0, "#336619" },
        { 5,  "TOP_SOLDER_MASK", "Top Solder Mask Layer",   true,  true,  "#800080", 0.7, "#400040" },
        { 6,  "BOT_SOLDER_MASK", "Bottom Solder Mask Layer",true,  true,  "#aa00ff", 0.7, "#55007f" },
        { 7,  "TOP_PASTE_MASK",  "Top Paste Mask Layer",    true,  true,  "#808080", 1.0, "#404040" },
        { 8,  "BOT_PASTE_MASK",  "Bottom Paste Mask Layer", true,  true,  "#800000", 1.0, "#400000" },
        { 9,  "TOP_ASSEMBLY",    "Top Assembly Layer",      true,  true,  "#33cc99", 1.0, "#19664c" },
        { 10, "BOT_ASSEMBLY",    "Bottom Assembly Layer",   true,  true,  "#5555ff", 1.0, "#2a2a7f" },
        { 11, "OUTLINE",         "Board Outline Layer",     true,  true,  "#ff00ff", 1.0, "#7f007f" },
        { 12, "MULTI",           "Multi-Layer",             true,  true,  "#c0c0c0", 1.0, "#606060" },
        { 13, "DOCUMENT",        "Document Layer",          true,  true,  "#ffffff", 1.0, "#7f7f7f" },
        { 14, "MECHANICAL",      "Mechanical Layer",        true,  true,  "#f022f0", 1.0, "#781178" },
        { 47, "HOLE",            "Hole Layer",              true,  true,  "#222222", 1.0, "#111111" },
        { 56, "DRILL_DRAWING",   "Drill Drawing Layer",     true,  true,  "#008080", 1.0, "#004040" },
        { 361,"SUBSTRATE",       "Dielectric1",             false, false, "#000000", 1.0, "#000000" }
    };
    for (const LayerSpec& ls : kLayers) {
        QJsonObject lo;
        lo[QStringLiteral("layerId")] = ls.id;
        lo[QStringLiteral("layerType")] = QString::fromLatin1(ls.type);
        lo[QStringLiteral("layerName")] = QString::fromLatin1(ls.name);
        lo[QStringLiteral("use")] = ls.use;
        lo[QStringLiteral("show")] = ls.show;
        lo[QStringLiteral("locked")] = false;
        lo[QStringLiteral("activeColor")] = QString::fromLatin1(ls.activeCol);
        lo[QStringLiteral("activateTransparency")] = ls.activeTrans;
        lo[QStringLiteral("inactiveColor")] = QString::fromLatin1(ls.inactiveCol);
        lo[QStringLiteral("inactiveTransparency")] = 0.5;
        out.append(makeRecordObj(QStringLiteral("LAYER"), ticket, QStringLiteral("[\"LAYER\",%1]").arg(ls.id), lo));
    }

    const QString boardColor = input.colorSilk ? QStringLiteral("white") : mapBoardColor(input.maskColorKey);
    const QString solderMaskMat = QStringLiteral("solder_mask_") + boardColor;

    struct PhysSpec { int id; const char* mat; double thick; double perm; double lt; int zIndex; bool hasMat; bool hasPerm; };
    static constexpr PhysSpec kPhys[] = {
        { 3,   nullptr, 0.0,    0.0, 0.0,  1,     false, false },
        { 7,   nullptr, 0.0,    0.0, 0.0,  2,     false, false },
        { 5,   "",      0.394,  3.3, 0.02, 3,     true,  true  },
        { 1,   nullptr, 1.379,  0.0, 0.0,  1000,  false, false },
        { 361, "FR4",   59.449, 4.5, 0.0,  1001,  true,  true  },
        { 2,   nullptr, 1.378,  0.0, 0.0,  9000,  false, false },
        { 6,   "",      0.394,  3.3, 0.02, 10000, true,  true  },
        { 8,   nullptr, 0.0,    0.0, 0.0,  10001, false, false },
        { 4,   nullptr, 0.0,    0.0, 0.0,  10002, false, false }
    };
    for (const PhysSpec& ps : kPhys) {
        QJsonObject po;
        if (ps.id == 5 || ps.id == 6) {
            po[QStringLiteral("material")] = solderMaskMat;
        } else {
            po[QStringLiteral("material")] = ps.hasMat ? QJsonValue(QString::fromLatin1(ps.mat)) : QJsonValue::Null;
        }
        po[QStringLiteral("thickness")] = ps.thick;
        po[QStringLiteral("permittivity")] = ps.hasPerm ? QJsonValue(ps.perm) : QJsonValue::Null;
        po[QStringLiteral("lossTangent")] = ps.hasPerm ? QJsonValue(ps.lt) : QJsonValue::Null;
        po[QStringLiteral("isKeepIsland")] = true;
        po[QStringLiteral("zIndex")] = ps.zIndex;
        out.append(makeRecordObj(QStringLiteral("LAYER_PHYS"), ticket, QStringLiteral("[\"LAYER_PHYS\",%1]").arg(ps.id), po));
    }

    out.append(makeRecordObj(QStringLiteral("ACTIVE_LAYER"), ticket, QStringLiteral("ACTIVE_LAYER"),
                             QJsonObject{{QStringLiteral("layerId"), 1}}));

    // 关键修复：SILK_OPTS 为嘉立创 EDA 彩色丝印专属记录！
    // 若在普通丝印模式下写入 SILK_OPTS，嘉立创会误判文档「包含彩色图元」并弹出彩印确认框，
    // 进而导致一键打样无头调用挂起超时。仅在彩色丝印模式下写入 SILK_OPTS！
    const QString effectiveBoardColor = input.colorSilk ? QStringLiteral("white") : boardColor;
    if (input.colorSilk) {
        for (int silkLayer : {3, 4}) {
            QJsonObject so;
            so[QStringLiteral("defaultColor")] = QStringLiteral("#000000");
            so[QStringLiteral("baseColor")] = QStringLiteral("#FFFFFF");
            out.append(makeRecordObj(QStringLiteral("SILK_OPTS"), ticket, QStringLiteral("[\"SILK_OPTS\",%1]").arg(silkLayer), so));
        }
    }

    QJsonObject d3;
    d3[QStringLiteral("materials")] = QStringLiteral("substrate_yellow");
    d3[QStringLiteral("silkTechnology")] = input.colorSilk ? QStringLiteral("colorfulSilk") : QStringLiteral("standardSilk");
    d3[QStringLiteral("backgroundColor")] = QStringLiteral("#000000");
    d3[QStringLiteral("boardColor")] = effectiveBoardColor;
    d3[QStringLiteral("sprayColor")] = input.colorSilk ? QStringLiteral("gold") : mapSprayColor(input.surfaceFinishKey);
    d3[QStringLiteral("layerExpose")] = 0;
    d3[QStringLiteral("substrateHeight")] = 0;
    out.append(makeRecordObj(QStringLiteral("D3_ATTRIBUTE"), ticket, QStringLiteral("D3_ATTRIBUTE"), d3));

    // 2.3 板框外轮廓（layerId=11, BOARD_OUTLINE：支持自定义 DXF/PNG 异形轮廓、外置挂耳融合轮廓与圆角矩形）
    const double cornerRMil = qBound(0.0,
        (qBound(0, input.boardShape.cornerRadiusPct, 50) / 100.0) * shortMil,
        shortMil * 0.499);
    {
        QByteArray polyJson;
        polyJson.append("{\"partitionId\":\"\",\"groupId\":0,\"netName\":\"\",\"layerId\":11,\"width\":10,\"path\":[");
        if (input.boardShape.hasCustomOutline() || pg.holeExternalTab) {
            const QPolygonF unified = BoardShape::buildUnifiedOutlinePolygon(input.boardShape, refArtSize, false);
            const double invPgW = (pg.width > 0) ? (1.0 / double(pg.width)) : 0.001;
            const double invPgH = (pg.height > 0) ? (1.0 / double(pg.height)) : 0.001;
            for (int i = 0; i < unified.size(); ++i) {
                const double xMil = (unified[i].x() * invPgW) * W;
                const double yMil = (1.0 - unified[i].y() * invPgH) * H;
                if (i == 0) {
                    polyJson.append(fmtNum(xMil, 4));
                    polyJson.append(',');
                    polyJson.append(fmtNum(yMil, 4));
                    polyJson.append(",\"L\"");
                } else {
                    polyJson.append(',');
                    polyJson.append(fmtNum(xMil, 4));
                    polyJson.append(',');
                    polyJson.append(fmtNum(yMil, 4));
                }
            }
            if (!unified.isEmpty()) {
                polyJson.append(',');
                polyJson.append(fmtNum((unified[0].x() * invPgW) * W, 4));
                polyJson.append(',');
                polyJson.append(fmtNum((1.0 - unified[0].y() * invPgH) * H, 4));
            }
        } else {
            polyJson.append("\"R\",0,");
            polyJson.append(fmtNum(H, 4));
            polyJson.append(',');
            polyJson.append(fmtNum(W, 4));
            polyJson.append(',');
            polyJson.append(fmtNum(H, 4));
            polyJson.append(",0,");
            polyJson.append(fmtNum(cornerRMil, 4));
        }
        polyJson.append("],\"locked\":false,\"zIndex\":-1,\"polyType\":\"BOARD_OUTLINE\"}");
        out.append(makeRecord(QStringLiteral("POLY"), ticket, randomHex16(), polyJson));
    }

    // 2.4 辅助：写入二值矢量 IMAGE 图层
    // 注意：嘉立创 EDA 专业版对底层图元（layerId = 2/4/6）会按 (isBottomLayer != mirror) 对 X 取反绕 startX 翻转；
    // 因此底层写入 mirror=true 可使变换因子为 +1，精确落位在 [startX .. startX + width]。
    auto emitVectorImageLayer = [&](int layerId, const QImage& maskImg, bool mirrorX) {
        if (maskImg.isNull()) return;
        const VectorizedLayer vl = vectorizeBinaryMask(maskImg, W, H, mirrorX, options.simplifyContours);
        if (!vl.valid) return;
        const bool isBottomLayer = (layerId == 2 || layerId == 4 || layerId == 6);
        QByteArray imgJson;
        imgJson.reserve(vl.pathJson.size() + 192);
        imgJson.append("{\"partitionId\":\"\",\"groupId\":0,\"layerId\":");
        imgJson.append(QByteArray::number(layerId));
        imgJson.append(",\"startX\":");
        imgJson.append(fmtNum(vl.startXMil, 4));
        imgJson.append(",\"startY\":");
        imgJson.append(fmtNum(vl.startYMil, 4));
        imgJson.append(",\"width\":");
        imgJson.append(fmtNum(vl.widthMil, 4));
        imgJson.append(",\"height\":");
        imgJson.append(fmtNum(vl.heightMil, 4));
        imgJson.append(",\"angle\":0,\"mirror\":");
        imgJson.append(isBottomLayer ? "true" : "false");
        imgJson.append(",\"path\":");
        imgJson.append(vl.pathJson);
        imgJson.append(",\"locked\":false}");
        out.append(makeRecord(QStringLiteral("IMAGE"), ticket, randomHex16(), imgJson));
        ++result.vectorLayerCount;
        result.totalSubpaths += vl.subpathCount;
    };

    // 2.5 辅助：写入彩色丝印 OBJ + BLOB 图层
    QVector<BlobEntry> blobs;
    auto emitColorSilkObj = [&](int layerId, const QImage& colorImg, bool mirrorPng, const QString& fileName) {
        if (colorImg.isNull()) return;
        const QString hash = encodePngToBlob(colorImg, mirrorPng, fileName, blobs);
        if (hash.isEmpty()) return;
        const bool isBottomLayer = (layerId == 2 || layerId == 4 || layerId == 6);
        QJsonObject obj;
        obj[QStringLiteral("partitionId")] = QString();
        obj[QStringLiteral("groupId")] = 0;
        obj[QStringLiteral("layerId")] = layerId;
        obj[QStringLiteral("locked")] = false;
        obj[QStringLiteral("zIndex")] = -1;
        obj[QStringLiteral("fileName")] = fileName;
        obj[QStringLiteral("startX")] = 0;
        obj[QStringLiteral("startY")] = std::round(H * 10000.0) / 10000.0;
        obj[QStringLiteral("width")] = std::round(W * 10000.0) / 10000.0;
        obj[QStringLiteral("height")] = std::round(H * 10000.0) / 10000.0;
        obj[QStringLiteral("angle")] = 0;
        obj[QStringLiteral("mirror")] = isBottomLayer;
        obj[QStringLiteral("path")] = QStringLiteral("blob:") + hash;
        out.append(makeRecordObj(QStringLiteral("OBJ"), ticket, randomHex16(), obj));
        ++result.colorImageCount;
    };

    // 正面三层：Top_Copper(1)、Top_Mask(5)、Top_Silk(3)
    emitVectorImageLayer(1, input.topCopper, false);
    emitVectorImageLayer(5, input.topMask, false);
    if (input.colorSilk) {
        emitColorSilkObj(3, input.topSilk, false, QStringLiteral("top_silk_color.png"));
    } else {
        emitVectorImageLayer(3, input.topSilk, false);
    }

    // 背面图层
    if (input.doubleSided) {
        // 双面艺术画：背面正读编辑 -> 写入顶视 PCB 坐标时水平镜像对齐
        emitVectorImageLayer(2, input.bottomCopper, true);
        emitVectorImageLayer(6, input.bottomMask, true);
        if (input.colorSilk) {
            emitColorSilkObj(4, input.bottomSilk, true, QStringLiteral("bottom_silk_color.png"));
        } else {
            emitVectorImageLayer(4, input.bottomSilk, true);
        }
    } else {
        // 透光艺术画：bottomMask 为正面视角透光窗，不镜像直接对齐顶层铜与阻焊
        emitVectorImageLayer(6, input.bottomMask, false);
    }

    // 2.6 钥匙链贯通孔 / 长条圆角开槽（多层焊盘 PAD：PTH 金属包边环 plated=true / NPTH 光孔或光槽 plated=false）
    if (input.boardShape.holeEnabled && pg.holeEnabled && pg.width > 0 && pg.height > 0) {
        const double shortPx = double(qMax(1, qMin(pg.artWidth, pg.artHeight)));
        const double cxMil = (pg.holeCenter.x() / double(pg.width)) * W;
        const double cyMil = H - (pg.holeCenter.y() / double(pg.height)) * H;
        const bool isSlot = (pg.slotHalfSpan > 1e-4);
        const double holeHeightMil = (2.0 * pg.holeRadius / shortPx) * shortMil;
        const double holeWidthMil = isSlot
            ? ((2.0 * pg.holeRadius + 2.0 * pg.slotHalfSpan) / shortPx) * shortMil
            : holeHeightMil;
        const double ringDeltaMil = pg.metalRing
            ? (2.0 * (pg.ringOuterRadius - pg.holeRadius) / shortPx) * shortMil
            : 0.0;
        const double outerHeightMil = holeHeightMil + ringDeltaMil;
        const double outerWidthMil = holeWidthMil + ringDeltaMil;

        QJsonObject holeObj;
        holeObj[QStringLiteral("holeType")] = isSlot ? QStringLiteral("SLOT") : QStringLiteral("ROUND");
        holeObj[QStringLiteral("width")] = std::round(holeWidthMil * 1000.0) / 1000.0;
        holeObj[QStringLiteral("height")] = std::round(holeHeightMil * 1000.0) / 1000.0;

        QJsonObject defPad;
        defPad[QStringLiteral("padType")] = isSlot ? QStringLiteral("OVAL") : QStringLiteral("ELLIPSE");
        defPad[QStringLiteral("width")] = std::round(outerWidthMil * 1000.0) / 1000.0;
        defPad[QStringLiteral("height")] = std::round(outerHeightMil * 1000.0) / 1000.0;

        QJsonObject pad;
        pad[QStringLiteral("partitionId")] = QString();
        pad[QStringLiteral("groupId")] = 0;
        pad[QStringLiteral("layerId")] = 12;
        pad[QStringLiteral("locked")] = false;
        pad[QStringLiteral("zIndex")] = -1;
        pad[QStringLiteral("netName")] = QString();
        pad[QStringLiteral("num")] = QStringLiteral("H1");
        pad[QStringLiteral("centerX")] = std::round(cxMil * 1000.0) / 1000.0;
        pad[QStringLiteral("centerY")] = std::round(cyMil * 1000.0) / 1000.0;
        pad[QStringLiteral("padAngle")] = (isSlot && pg.slotVertical) ? 90 : 0;
        pad[QStringLiteral("hole")] = holeObj;
        pad[QStringLiteral("defaultPad")] = defPad;
        pad[QStringLiteral("specialPad")] = QJsonArray();
        pad[QStringLiteral("padOffsetX")] = 0;
        pad[QStringLiteral("padOffsetY")] = 0;
        pad[QStringLiteral("relativeAngle")] = 0;
        pad[QStringLiteral("plated")] = pg.metalRing;
        pad[QStringLiteral("padType")] = QStringLiteral("NORMAL");
        pad[QStringLiteral("topSolderExpansion")] = QJsonValue::Null;
        pad[QStringLiteral("bottomSolderExpansion")] = QJsonValue::Null;
        pad[QStringLiteral("topPasteExpansion")] = -1000;
        pad[QStringLiteral("bottomPasteExpansion")] = -1000;
        pad[QStringLiteral("connectMode")] = QJsonValue::Null;
        pad[QStringLiteral("spokeSpace")] = QJsonValue::Null;
        pad[QStringLiteral("spokeWidth")] = QJsonValue::Null;
        pad[QStringLiteral("spokeAngle")] = QJsonValue::Null;
        pad[QStringLiteral("padLen")] = 0;
        out.append(makeRecordObj(QStringLiteral("PAD"), ticket, randomHex16(), pad));
    }

    // 2.7 透光模式灯条位置参考线（写入 Document 文档层 13，不干扰制造层）
    if (!input.doubleSided && !input.ledStrips.isEmpty()
        && pg.width > 0 && pg.height > 0) {
        const double sx = W / double(pg.width);
        const double sy = H / double(pg.height);
        for (const LEDStrip& s : input.ledStrips) {
            const double x1 = (double(s.start.x()) + double(pg.padLeft)) * sx;
            const double y1 = H - (double(s.start.y()) + double(pg.padTop)) * sy;
            const double x2 = (double(s.end.x()) + double(pg.padLeft)) * sx;
            const double y2 = H - (double(s.end.y()) + double(pg.padTop)) * sy;
            QByteArray ledJson;
            ledJson.append("{\"partitionId\":\"\",\"groupId\":0,\"netName\":\"\",\"layerId\":13,\"width\":15,\"path\":[");
            ledJson.append(fmtNum(x1, 3));
            ledJson.append(',');
            ledJson.append(fmtNum(y1, 3));
            ledJson.append(",\"L\",");
            ledJson.append(fmtNum(x2, 3));
            ledJson.append(',');
            ledJson.append(fmtNum(y2, 3));
            ledJson.append("],\"locked\":false,\"zIndex\":-1,\"polyType\":\"NORMAL\"}");
            out.append(makeRecord(QStringLiteral("POLY"), ticket, randomHex16(), ledJson));
        }
    }

    // 2.8 若包含彩色丝印 PNG，在文件末尾附加标准 BLOB 文档段
    if (!blobs.isEmpty()) {
        int blobTicket = 0;
        QJsonObject blobHead;
        blobHead[QStringLiteral("docType")] = QStringLiteral("BLOB");
        blobHead[QStringLiteral("client")] = clientId;
        blobHead[QStringLiteral("uuid")] = QStringLiteral("BLOB");
        blobHead[QStringLiteral("updateTime")] = double(nowMs);
        blobHead[QStringLiteral("version")] = QString::number(nowMs);
        blobHead[QStringLiteral("editVersion")] = QStringLiteral("4.1.126");
        blobHead[QStringLiteral("user")] = QJsonObject{{QStringLiteral("uuid"), QStringLiteral("BLOB")}};
        out.append(makeRecordObj(QStringLiteral("DOCHEAD"), blobTicket, QString(), blobHead));

        for (const BlobEntry& b : blobs) {
            QByteArray blobPayload;
            blobPayload.reserve(b.dataUri.size() + 64);
            blobPayload.append("{\"filename\":");
            QJsonObject fnTmp;
            fnTmp.insert(QStringLiteral("f"), b.fileName);
            const QByteArray fnEnc = QJsonDocument(fnTmp).toJson(QJsonDocument::Compact);
            blobPayload.append(fnEnc.mid(5, fnEnc.size() - 6));
            blobPayload.append(",\"content\":\"");
            blobPayload.append(b.dataUri);
            blobPayload.append("\"}");
            out.append(makeRecord(QStringLiteral("BLOB"), blobTicket, b.hash, blobPayload));
        }
    }

    // F15：记录旧 PCB 内容，若随后清单提交失败则恢复旧 PCB，
    // 避免留下“新 PCB + 旧清单”的不一致工程。
    QByteArray previousPcbBytes;
    bool hadPreviousPcb = false;
    {
        QFile oldPcb(epcb2Path);
        if (oldPcb.open(QIODevice::ReadOnly)) {
            previousPcbBytes = oldPcb.readAll();
            hadPreviousPcb = true;
        }
    }
    auto restorePreviousPcb = [&]() -> bool {
        // 测试用故障注入（仅当显式设置 PCBLG_TEST_FAIL_RESTORE_PCB 时生效）：模拟恢复写不进去，
        // 用于验证「恢复失败时必须保留 .prev 与事务日志」这一约束。
        if (qEnvironmentVariableIsSet("PCBLG_TEST_FAIL_RESTORE_PCB")) return false;
        if (hadPreviousPcb) {
            QSaveFile rb(epcb2Path);
            if (!rb.open(QIODevice::WriteOnly)) return false;
            if (rb.write(previousPcbBytes) != previousPcbBytes.size()) return false;
            return rb.commit();
        }
        return QFile::remove(epcb2Path) || !QFile::exists(epcb2Path);
    };

    // F15：先备份旧 PCB 为 .prev，再写事务日志（记录本次新 PCB/清单摘要），
    // 随后才动正式文件。进程在两次提交之间被杀时，recoverInterruptedExport 可据摘要
    // 判定“已完成 / 需回滚 / 无需回滚”，从而不留下“新 PCB + 旧清单”。
    const QString prevPath = epcb2Path + QStringLiteral(".prev");
    // 备份必须完整：磁盘将满时 write 可能返回短写，留下被截断的 .prev。
    // 一旦恢复时把它 rename 回去，用户的 PCBlg 就被换成坏文件——所以这里要求
    // 「写入字节数相符且 commit 成功」，否则视为没有可用备份并记入日志摘要校验。
    QString prevPcbSha;
    if (hadPreviousPcb) {
        QFile::remove(prevPath);
        QFile prev(prevPath);
        bool backupOk = false;
        if (prev.open(QIODevice::WriteOnly)) {
            backupOk = (prev.write(previousPcbBytes) == previousPcbBytes.size());
            if (backupOk) backupOk = prev.flush();
            prev.close();
        }
        if (backupOk && QFileInfo(prevPath).size() == previousPcbBytes.size()) {
            prevPcbSha = QString::fromLatin1(
                QCryptographicHash::hash(previousPcbBytes, QCryptographicHash::Sha256).toHex());
        } else {
            // 备份不可用：删掉半成品，日志里不记 prevPcbSha256，恢复时就不会据此回滚。
            QFile::remove(prevPath);
        }
    }
    const QByteArray manifestBytes = QJsonDocument(manifest).toJson(QJsonDocument::Indented);
    const QString newPcbSha = QString::fromLatin1(
        QCryptographicHash::hash(out, QCryptographicHash::Sha256).toHex());
    const QString newManifestSha = QString::fromLatin1(
        QCryptographicHash::hash(manifestBytes, QCryptographicHash::Sha256).toHex());
    {
        QJsonObject journal;
        journal[QStringLiteral("version")] = 2;
        journal[QStringLiteral("epcb2")] = QFileInfo(epcb2Path).fileName();
        journal[QStringLiteral("newPcbSha256")] = newPcbSha;
        journal[QStringLiteral("newManifestSha256")] = newManifestSha;
        journal[QStringLiteral("prevPcbSha256")] = prevPcbSha;
        QSaveFile jf(journalPath);
        bool journalOk = false;
        if (jf.open(QIODevice::WriteOnly)) {
            const QByteArray bytes = QJsonDocument(journal).toJson(QJsonDocument::Compact);
            if (jf.write(bytes) == bytes.size()) journalOk = jf.commit();
        }
        if (!journalOk) {
            // 事务日志与清单写在同一目录：这里写不出来，多半磁盘满或权限不足，
            // 清单随后也很可能失败。**不能**继续导出——否则崩溃原子性会静默失效
            // （进程在 PCB 提交后被杀时，将没有任何线索能发现「新 PCB + 旧清单」）。
            jf.cancelWriting();
            QFile::remove(journalPath);
            QFile::remove(prevPath);
            result.errorMessage = QStringLiteral(
                "无法写入导出事务日志（可能磁盘空间不足或目录无写权限）：%1\n"
                "为避免导出中断后留下不一致的工程，已中止本次导出，磁盘上的旧工程未被改动。").arg(journalPath);
            return result;
        }
    }

    {
        QSaveFile pf(epcb2Path);
        if (!pf.open(QIODevice::WriteOnly)) {
            result.errorMessage = QStringLiteral("无法写入 PCB 文件：%1").arg(epcb2Path);
            QFile::remove(prevPath);
            QFile::remove(journalPath);
            return result;
        }
        if (pf.write(out) != out.size()) {
            result.errorMessage = QStringLiteral("写入 PCB 文件不完整：%1").arg(epcb2Path);
            QFile::remove(prevPath);
            QFile::remove(journalPath);
            return result;
        }
        if (!pf.commit()) {
            result.errorMessage = QStringLiteral("提交 PCB 文件失败：%1").arg(epcb2Path);
            QFile::remove(prevPath);
            QFile::remove(journalPath);
            return result;
        }
    }

    // 清单最后提交：它是整个工程的入口/提交标记。PCB 写入或提交失败时旧清单保持不变，
    // 不会出现“新清单 + 旧 PCB”的 UUID/内容不一致状态。
    {
        QSaveFile mf(eprj3Path);
        auto failManifest = [&](const QString &what) {
            const bool restored = restorePreviousPcb();
            if (restored) {
                QFile::remove(prevPath);
                QFile::remove(journalPath);
            }
            // 恢复失败时**保留 .prev 与日志**：此时磁盘上是「新 PCB + 旧清单」，
            // 它们是唯一能回滚到一致状态的依据；删掉等于永久丢失旧 PCB 且再无自愈线索（EPRJ-3 同类）。
            // 下一次 exportProject 开头会再次 recoverInterruptedExport，空间/权限解决后可回滚。
            result.errorMessage = what + (restored ? QStringLiteral("（已恢复原 PCB 文件）")
                                                   : QStringLiteral("（恢复原 PCB 文件失败，已保留备份与日志；请先解决磁盘/权限后重新导出）"));
        };
        if (!mf.open(QIODevice::WriteOnly)) {
            failManifest(QStringLiteral("无法写入工程清单：%1").arg(eprj3Path));
            return result;
        }
        if (mf.write(manifestBytes) != manifestBytes.size()) {
            mf.cancelWriting();
            failManifest(QStringLiteral("写入工程清单不完整：%1").arg(eprj3Path));
            return result;
        }
        if (!mf.commit()) {
            failManifest(QStringLiteral("提交工程清单失败：%1").arg(eprj3Path));
            return result;
        }
    }

    // 清单与 PCB 都已提交：事务完成，删除日志。删不掉也只是留下一个“会被下次打开时忽略”的残留。
    QFile::remove(journalPath);
    QFile::remove(prevPath);

    result.ok = true;
    result.projectDir = QDir::cleanPath(projectDir);
    result.eprj3FilePath = QDir::cleanPath(eprj3Path);
    result.epcb2FilePath = QDir::cleanPath(epcb2Path);
    return result;
}
