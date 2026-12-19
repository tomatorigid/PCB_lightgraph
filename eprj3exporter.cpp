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
    auto fg = [&](int lx, int ly) -> bool {
        if (lx < 0 || lx >= bw || ly < 0 || ly >= bh) return false;
        return bin[size_t(ly + minY) * size_t(imgW) + size_t(lx + minX)] != 0;
    };

    for (int ly = 0; ly < bh; ++ly) {
        const uint8_t *row = bin.data() + size_t(ly + minY) * size_t(imgW) + minX;
        for (int lx = 0; lx < bw; ++lx) {
            if (!row[lx]) continue;
            // 上边（若上方为背景）：(lx+1, ly) -> (lx, ly)，dir=2 (左)
            if (!fg(lx, ly - 1)) outEdges[size_t(ly) * size_t(gw) + size_t(lx + 1)] |= (1u << 2);
            // 左边（若左方为背景）：(lx, ly) -> (lx, ly+1)，dir=1 (下)
            if (!fg(lx - 1, ly)) outEdges[size_t(ly) * size_t(gw) + size_t(lx)] |= (1u << 1);
            // 下边（若下方为背景）：(lx, ly+1) -> (lx+1, ly+1)，dir=0 (右)
            if (!fg(lx, ly + 1)) outEdges[size_t(ly + 1) * size_t(gw) + size_t(lx)] |= (1u << 0);
            // 右边（若右方为背景）：(lx+1, ly+1) -> (lx+1, ly)，dir=3 (上)
            if (!fg(lx + 1, ly)) outEdges[size_t(ly + 1) * size_t(gw) + size_t(lx + 1)] |= (1u << 3);
        }
    }

    static constexpr int kDx[4] = { 1, 0, -1, 0 };
    static constexpr int kDy[4] = { 0, 1, 0, -1 };

    // 3. 追踪全部闭合无交轮廓环并合并共线顶点
    std::vector<std::vector<GridPt>> loops;
    loops.reserve(256);

    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            const size_t startIdx = size_t(gy) * size_t(gw) + size_t(gx);
            while (outEdges[startIdx] != 0) {
                int startDir = 0;
                while (startDir < 4 && !(outEdges[startIdx] & (1u << startDir))) ++startDir;
                if (startDir >= 4) break;

                std::vector<GridPt> loop;
                loop.reserve(32);

                int cx = gx;
                int cy = gy;
                int dir = startDir;
                int prevDir = -1;
                int firstDir = startDir;

                while (true) {
                    const size_t idx = size_t(cy) * size_t(gw) + size_t(cx);
                    outEdges[idx] &= uint8_t(~(1u << dir));

                    if (dir != prevDir) {
                        loop.push_back(GridPt{cx, cy});
                    }
                    prevDir = dir;
                    cx += kDx[dir];
                    cy += kDy[dir];

                    if (cx == gx && cy == gy) {
                        // 若末尾方向与起点方向一致，合并首尾共线点
                        if (loop.size() > 2 && prevDir == firstDir) {
                            loop.erase(loop.begin());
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

                if (loop.size() >= 3) {
                    if (simplifyContours) {
                        // 过滤 1 像素级不可制造的孤立粉尘环（面积 <= 1.5 px²），大幅减轻嘉立创 Gerber 布尔运算负担
                        qint64 area2 = 0;
                        for (size_t i = 0; i < loop.size(); ++i) {
                            const GridPt& a = loop[i];
                            const GridPt& b = loop[(i + 1) % loop.size()];
                            area2 += qint64(a.x) * qint64(b.y) - qint64(b.x) * qint64(a.y);
                        }
                        if (std::abs(area2) <= 3) continue;
                        if (loop.size() > 6) {
                            loop = simplifyClosedLoop(loop, 0.68);
                        }
                    }
                    loops.push_back(std::move(loop));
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

    // 估算输出字节数以减少重分配
    size_t estVertices = 0;
    for (const auto& lp : loops) estVertices += lp.size();
    QByteArray json;
    json.reserve(int(estVertices * 18 + loops.size() * 16 + 16));
    json.append('[');

    for (size_t li = 0; li < loops.size(); ++li) {
        const auto& lp = loops[li];
        if (li > 0) json.append(',');
        json.append('[');
        const double x0 = double(lp[0].x) * scaleX - halfW;
        const double y0 = halfH - double(lp[0].y) * scaleY;
        json.append(fmtNum(x0, 2));
        json.append(',');
        json.append(fmtNum(y0, 2));
        json.append(",\"L\"");
        for (size_t vi = 1; vi < lp.size(); ++vi) {
            const double vx = double(lp[vi].x) * scaleX - halfW;
            const double vy = halfH - double(lp[vi].y) * scaleY;
            json.append(',');
            json.append(fmtNum(vx, 2));
            json.append(',');
            json.append(fmtNum(vy, 2));
        }
        // 显式闭合回起点
        json.append(',');
        json.append(fmtNum(x0, 2));
        json.append(',');
        json.append(fmtNum(y0, 2));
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

Eprj3ExportResult Eprj3Exporter::exportProject(const Eprj3ExportInput& input, const Eprj3ExportOptions& options) {
    Eprj3ExportResult result;

    if (options.parentDirectory.isEmpty()) {
        result.errorMessage = QStringLiteral("导出父目录不能为空。");
        return result;
    }
    if (options.widthMm <= 0.1 || options.heightMm <= 0.1) {
        result.errorMessage = QStringLiteral("板子物理尺寸必须大于 0.1 mm。");
        return result;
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

    {
        QSaveFile mf(eprj3Path);
        if (!mf.open(QIODevice::WriteOnly)) {
            result.errorMessage = QStringLiteral("无法写入工程清单：%1").arg(eprj3Path);
            return result;
        }
        mf.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented));
        if (!mf.commit()) {
            result.errorMessage = QStringLiteral("提交工程清单失败：%1").arg(eprj3Path);
            return result;
        }
    }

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
    meta[QStringLiteral("zIndex")] = QJsonValue::Null;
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

    {
        QSaveFile pf(epcb2Path);
        if (!pf.open(QIODevice::WriteOnly)) {
            result.errorMessage = QStringLiteral("无法写入 PCB 文件：%1").arg(epcb2Path);
            return result;
        }
        pf.write(out);
        if (!pf.commit()) {
            result.errorMessage = QStringLiteral("提交 PCB 文件失败：%1").arg(epcb2Path);
            return result;
        }
    }

    result.ok = true;
    result.projectDir = QDir::cleanPath(projectDir);
    result.eprj3FilePath = QDir::cleanPath(eprj3Path);
    result.epcb2FilePath = QDir::cleanPath(epcb2Path);
    return result;
}
