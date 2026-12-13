#include "regionselection.h"
#include "applang.h"
#include <QElapsedTimer>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace Regions {
SelectionJob::SelectionJob(const Snapshot& before, const QSize& size, Operation op, QObject* parent)
    : QObject(parent), m_before(before), m_size(size), m_operation(op) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() { step(); });
}
void SelectionJob::startGeometry(const QPainterPath& path) {
    m_mask = QImage(m_size, QImage::Format_Mono);
    if (m_mask.isNull()) { if (failed) failed(AppLang::tr("无法分配选区内存。", "Unable to allocate selection memory.")); deleteLater(); return; }
    m_mask.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
    m_mask.fill(0);
    QPainter painter(&m_mask);
    painter.fillPath(path, Qt::white);
    painter.end();
    m_timer.start(0);
}
void SelectionJob::startWand(const QImage& image, const QPoint& seed, int tolerance, bool global) {
    m_wand = true; m_global = global; m_image = image.convertToFormat(QImage::Format_ARGB32);
    m_seed = m_image.pixel(seed); m_limit = 3.0 * 255 * 255 * std::pow(qBound(0, tolerance, 100) / 100.0, 2);
    m_flags = QByteArray(m_size.width() * m_size.height(), 0);
    m_stage = Search;
    if (!global) enqueue(seed.y() * m_size.width() + seed.x());
    m_timer.start(0);
}
void SelectionJob::startSmartLasso(const QImage& image, const QPainterPath& path, int threshold) {
    m_mask = QImage(m_size, QImage::Format_Mono);
    if (m_mask.isNull()) { if (failed) failed(AppLang::tr("无法分配选区内存。", "Unable to allocate selection memory.")); deleteLater(); return; }
    m_mask.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
    m_mask.fill(0);
    QPainter painter(&m_mask);
    painter.fillPath(path, Qt::white);
    painter.end();

    const int width = m_size.width(), height = m_size.height();
    // 消除光栅化锐角处仅对角相连的 8 连通像素，确保手动套索区域自身严格 4 连通。
    for (int y = 0; y + 1 < height; ++y) {
        for (int x = 0; x + 1 < width; ++x) {
            const bool a = m_mask.pixelIndex(x, y) != 0;
            const bool b = m_mask.pixelIndex(x + 1, y) != 0;
            const bool c = m_mask.pixelIndex(x, y + 1) != 0;
            const bool d = m_mask.pixelIndex(x + 1, y + 1) != 0;
            if (a && d && !b && !c) m_mask.setPixel(x + 1, y, 1);
            else if (b && c && !a && !d) m_mask.setPixel(x, y, 1);
        }
    }

    m_image = image.convertToFormat(QImage::Format_ARGB32);
    // 取套索内出现最多的量化颜色作为种子色，再像魔棒一样扩散到整个连通区域。
    QVector<int> counts(4096, 0);
    QVector<qint64> sumR(4096, 0), sumG(4096, 0), sumB(4096, 0);
    for (int y = 0; y < height; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(m_image.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            if (m_mask.pixelIndex(x, y) == 0) continue;
            const QRgb c = row[x];
            if (!qAlpha(c)) continue;
            const int bin = ((qRed(c) >> 4) << 8) | ((qGreen(c) >> 4) << 4) | (qBlue(c) >> 4);
            ++counts[bin]; sumR[bin] += qRed(c); sumG[bin] += qGreen(c); sumB[bin] += qBlue(c);
        }
    }
    int best = 0;
    for (int i = 1; i < 4096; ++i) if (counts[i] > counts[best]) best = i;
    if (counts[best] <= 0) { if (failed) failed(AppLang::tr("套索内没有可纳入的像素。", "No valid pixels inside lasso.")); deleteLater(); return; }
    m_seed = qRgb(int(sumR[best] / counts[best]), int(sumG[best] / counts[best]), int(sumB[best] / counts[best]));
    m_limit = 3.0 * 255 * 255 * std::pow(qBound(0, threshold, 100) / 100.0, 2);
    m_wand = true; m_global = false; m_fillHoles = true;
    m_flags = QByteArray(width * height, 0);
    m_pending.clear();
    m_seedPixels.clear();
    int seeds = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (m_mask.pixelIndex(x, y) == 0) continue;
            const int p = y * width + x;
            if (m_flags.at(p)) continue;
            if (matches(p)) {
                m_flags[p] = 1;
                m_pending.push_back(p);
                m_seedPixels.push_back(p);
                ++seeds;
            }
        }
    }
    // 保留 m_mask 直到 Search 结束：套索手动圈中的区域必须全部被包含（即使内部有异色细节）。
    if (seeds == 0) {
        fillInternalHoles();
        m_stage = Scan;
        m_timer.start(0);
        return;
    }
    m_stage = Search;
    m_timer.start(0);
}
void SelectionJob::cancel() { m_timer.stop(); completed = nullptr; failed = nullptr; deleteLater(); }
bool SelectionJob::matches(int pixel) const {
    const QRgb color = reinterpret_cast<const QRgb*>(m_image.constScanLine(pixel / m_size.width()))[pixel % m_size.width()];
    if (!qAlpha(m_seed)) return !qAlpha(color);
    if (!qAlpha(color)) return false;
    const int r = qRed(color) - qRed(m_seed), g = qGreen(color) - qGreen(m_seed), b = qBlue(color) - qBlue(m_seed);
    return double(r * r + g * g + b * b) <= m_limit;
}
void SelectionJob::enqueue(int pixel) {
    if (m_flags.at(pixel)) return;
    if (matches(pixel)) { m_flags[pixel] = 1; m_pending.push_back(pixel); }
    else m_flags[pixel] = 2;
}
void SelectionJob::fillInternalHoles() {
    if (!m_fillHoles) return;
    const int width = m_size.width(), height = m_size.height();
    const int count = width * height;
    if (width <= 0 || height <= 0 || m_flags.size() != count) return;

    // 1) 手动套索圈中的所有像素必须全部被包含（并集进选区）。
    std::vector<quint8> isManual(size_t(count), 0);
    bool hasManual = false;
    if (!m_mask.isNull() && m_mask.size() == m_size) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                if (m_mask.pixelIndex(x, y) != 0) {
                    const int idx = y * width + x;
                    m_flags[idx] = 1;
                    isManual[size_t(idx)] = 1;
                    hasManual = true;
                }
            }
        }
    }

    // 2) 从四条图边所有未选中像素做 4 连通漫水标记外部背景；
    //    不可达的未选中像素即为完全被智能套索选区围住的内部孔洞，统一纳入选区。
    std::vector<int> extQueue;
    extQueue.reserve(size_t(width + height) * 2);
    auto pushExt = [&](int idx) {
        if (m_flags.at(idx) != 1 && m_flags.at(idx) != 3) {
            m_flags[idx] = 3;
            extQueue.push_back(idx);
        }
    };
    for (int x = 0; x < width; ++x) {
        pushExt(x);
        if (height > 1) pushExt((height - 1) * width + x);
    }
    for (int y = 1; y + 1 < height; ++y) {
        pushExt(y * width);
        if (width > 1) pushExt(y * width + (width - 1));
    }
    for (size_t head = 0; head < extQueue.size(); ++head) {
        const int idx = extQueue[head];
        const int x = idx % width;
        const int y = idx / width;
        if (x > 0) pushExt(idx - 1);
        if (x + 1 < width) pushExt(idx + 1);
        if (y > 0) pushExt(idx - width);
        if (y + 1 < height) pushExt(idx + width);
    }
    for (int i = 0; i < count; ++i) {
        if (m_flags.at(i) != 3) m_flags[i] = 1;
    }

    // 3) 确保整体为单个 4 连通主区域；若手动套索包含跨边多块，全部含手动像素的块必须保留，
    //    仅舍弃不含手动套索像素的离散外部碎片。
    std::vector<quint8> isSeed(size_t(count), 0);
    for (int p : m_seedPixels) {
        if (p >= 0 && p < count) isSeed[size_t(p)] = 1;
    }
    m_seedPixels.clear();
    m_seedPixels.shrink_to_fit();

    std::vector<int> visitedComp(size_t(count), 0);
    std::vector<int> compStack;
    std::vector<int> bestComp;
    std::vector<int> curComp;
    std::vector<int> manualKeep;
    compStack.reserve(4096);
    int bestSeeds = -1;
    int bestArea = -1;

    for (int start = 0; start < count; ++start) {
        if (m_flags.at(start) != 1 || visitedComp[size_t(start)]) continue;
        curComp.clear();
        compStack.clear();
        compStack.push_back(start);
        visitedComp[size_t(start)] = 1;
        int seedHits = 0;
        bool touchesManual = false;
        while (!compStack.empty()) {
            const int idx = compStack.back();
            compStack.pop_back();
            curComp.push_back(idx);
            if (isSeed[size_t(idx)]) ++seedHits;
            if (isManual[size_t(idx)]) touchesManual = true;
            const int x = idx % width;
            const int y = idx / width;
            if (x > 0) {
                const int n = idx - 1;
                if (m_flags.at(n) == 1 && !visitedComp[size_t(n)]) { visitedComp[size_t(n)] = 1; compStack.push_back(n); }
            }
            if (x + 1 < width) {
                const int n = idx + 1;
                if (m_flags.at(n) == 1 && !visitedComp[size_t(n)]) { visitedComp[size_t(n)] = 1; compStack.push_back(n); }
            }
            if (y > 0) {
                const int n = idx - width;
                if (m_flags.at(n) == 1 && !visitedComp[size_t(n)]) { visitedComp[size_t(n)] = 1; compStack.push_back(n); }
            }
            if (y + 1 < height) {
                const int n = idx + width;
                if (m_flags.at(n) == 1 && !visitedComp[size_t(n)]) { visitedComp[size_t(n)] = 1; compStack.push_back(n); }
            }
        }
        if (touchesManual) {
            manualKeep.insert(manualKeep.end(), curComp.begin(), curComp.end());
        }
        const int curArea = int(curComp.size());
        if (seedHits > bestSeeds || (seedHits == bestSeeds && curArea > bestArea)) {
            bestSeeds = seedHits;
            bestArea = curArea;
            bestComp.swap(curComp);
        }
    }

    m_flags.fill(0);
    if (hasManual && !manualKeep.empty()) {
        for (int idx : manualKeep) m_flags[idx] = 1;
    } else {
        for (int idx : bestComp) m_flags[idx] = 1;
    }
}
void SelectionJob::step() {
    QElapsedTimer clock; clock.start();
    const int width = m_size.width(), count = width * m_size.height();
    int work = 0;
    // 每批最多占用约 8ms，扫描和归属合并都允许界面取消。
    while (clock.elapsed() < 8) {
        if (m_stage == Search) {
            if (m_global) {
                if (m_cursor == count) { fillInternalHoles(); m_stage = Scan; m_cursor = 0; continue; }
                m_flags[m_cursor] = matches(m_cursor) ? 1 : 2; ++m_cursor;
            } else {
                if (m_pending.empty()) { fillInternalHoles(); m_stage = Scan; m_cursor = 0; continue; }
                const int p = m_pending.front(); m_pending.pop_front();
                const int x = p % width, y = p / width;
                if (x) enqueue(p - 1);
                if (x + 1 < width) enqueue(p + 1);
                if (y) enqueue(p - width);
                if (y + 1 < m_size.height()) enqueue(p + width);
            }
        } else if (m_stage == Scan) {
            if (m_cursor == count) { m_stage = Prepare; m_flags.clear(); m_image = QImage(); continue; }
            const int x = m_cursor % width, y = m_cursor / width;
            const bool active = m_wand ? m_flags.at(m_cursor) == 1 : m_mask.pixelIndex(x, y) != 0;
            if (active && m_run < 0) m_run = x;
            if ((!active || x == width - 1) && m_run >= 0) {
                m_candidate[y].append(Span(y, m_run, active ? x + 1 : x)); m_run = -1;
            }
            ++m_cursor;
        } else if (m_stage == Prepare) {
            if (m_region == m_before.items.size()) { m_stage = Merge; continue; }
            const Region& region = m_before.items.at(m_region);
            if (m_span == region.spans.size()) { ++m_region; m_span = 0; continue; }
            const Span span = region.spans.at(m_span++);
            if (m_operation != Operation::New && region.id == m_before.selected) m_target[span.y].append(span);
            else m_occupied[span.y].append(span);
        } else {
            if (m_row == m_size.height()) {
                m_timer.stop();
                if (m_fillHoles && m_operation == Operation::New && !m_result.isEmpty()) {
                    // 若已有其他区域横穿切分了新智能套索区域，仍只保留面积最大的单个 4 连通块。
                    const int w = m_size.width(), h = m_size.height(), total = w * h;
                    std::vector<quint8> resMask(size_t(total), 0);
                    for (const Span& s : m_result) {
                        std::fill(resMask.data() + size_t(s.y) * w + s.begin, resMask.data() + size_t(s.y) * w + s.end, 1);
                    }
                    std::vector<quint8> vis(size_t(total), 0);
                    std::vector<int> st, cur, best, keepManual;
                    const bool hasManualMask = !m_mask.isNull() && m_mask.size() == m_size;
                    for (int i = 0; i < total; ++i) {
                        if (!resMask[size_t(i)] || vis[size_t(i)]) continue;
                        cur.clear(); st.clear(); st.push_back(i); vis[size_t(i)] = 1;
                        bool touchesManual = false;
                        while (!st.empty()) {
                            const int u = st.back(); st.pop_back(); cur.push_back(u);
                            const int ux = u % w, uy = u / w;
                            if (hasManualMask && m_mask.pixelIndex(ux, uy) != 0) touchesManual = true;
                            if (ux > 0 && resMask[size_t(u - 1)] && !vis[size_t(u - 1)]) { vis[size_t(u - 1)] = 1; st.push_back(u - 1); }
                            if (ux + 1 < w && resMask[size_t(u + 1)] && !vis[size_t(u + 1)]) { vis[size_t(u + 1)] = 1; st.push_back(u + 1); }
                            if (uy > 0 && resMask[size_t(u - w)] && !vis[size_t(u - w)]) { vis[size_t(u - w)] = 1; st.push_back(u - w); }
                            if (uy + 1 < h && resMask[size_t(u + w)] && !vis[size_t(u + w)]) { vis[size_t(u + w)] = 1; st.push_back(u + w); }
                        }
                        if (touchesManual) keepManual.insert(keepManual.end(), cur.begin(), cur.end());
                        if (cur.size() > best.size()) best.swap(cur);
                    }
                    const std::vector<int>& chosen = (hasManualMask && !keepManual.empty()) ? keepManual : best;
                    if (chosen.size() < size_t(total)) {
                        std::fill(resMask.begin(), resMask.end(), 0);
                        for (int u : chosen) resMask[size_t(u)] = 1;
                        m_result.clear();
                        for (int y = 0; y < h; ++y) {
                            const quint8* row = resMask.data() + size_t(y) * w;
                            int x = 0;
                            while (x < w) {
                                if (!row[x]) { ++x; continue; }
                                const int begin = x;
                                while (x < w && row[x]) ++x;
                                m_result.append(Span(y, begin, x));
                            }
                        }
                    }
                }
                m_mask = QImage();
                if (completed) completed(m_result);
                deleteLater(); return;
            }
            QVector<Span> other = m_occupied.take(m_row);
            std::sort(other.begin(), other.end(), [](const Span& a, const Span& b) { return a.begin < b.begin; });
            const QVector<Span> candidate = m_candidate.take(m_row), target = m_target.take(m_row);
            const QVector<Span> row = m_operation == Operation::Subtract ? subtract(target, candidate) :
                (m_operation == Operation::Add ? unite(target, subtract(candidate, other)) : subtract(candidate, other));
            m_result += row; ++m_row;
        }
        // 高频像素循环按小批次读时钟，避免逐像素计时开销。
        if (++work < 256 && (m_stage == Search || m_stage == Scan)) continue;
        work = 0;
    }
    m_timer.start(0);
}

AutoSegmentJob::AutoSegmentJob(const QImage& image, const QByteArray& blocked, int tolerance, int minAreaPct, int holePct, QObject* parent)
    : QObject(parent), m_image(image.convertToFormat(QImage::Format_ARGB32)), m_blocked(blocked) {
    m_size = m_image.size();
    m_limit = 3.0 * 255 * 255 * std::pow(qBound(0, tolerance, 100) / 100.0, 2);
    m_minArea = qMax(4, int(qint64(m_size.width()) * m_size.height() * qBound(0, minAreaPct, 100) / 100));
    m_holePct = qBound(0, holePct, 100);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() { step(); });
}
void AutoSegmentJob::start() {
    if (m_image.isNull() || m_size.isEmpty()) { if (failed) failed(AppLang::tr("无法读取图片。", "Unable to read image.")); deleteLater(); return; }
    const int count = m_size.width() * m_size.height();
    m_labels.fill(0, count);
    m_visited = QByteArray(count, 0);
    if (m_blocked.size() != count) m_blocked = QByteArray(count, 0);
    m_stack.clear(); m_component.clear(); m_queue.clear(); m_blobs.clear();
    m_cursor = 0; m_nextId = 1; m_stage = Flood; m_blobIndex = 0; m_spanRow = 0;
    m_timer.start(0);
}
void AutoSegmentJob::cancel() { m_timer.stop(); completed = nullptr; failed = nullptr; deleteLater(); }
bool AutoSegmentJob::matches(int pixel) const {
    const QRgb color = reinterpret_cast<const QRgb*>(m_image.constScanLine(pixel / m_size.width()))[pixel % m_size.width()];
    if (!qAlpha(m_seed)) return !qAlpha(color);
    if (!qAlpha(color)) return false;
    const int r = qRed(color) - qRed(m_seed), g = qGreen(color) - qGreen(m_seed), b = qBlue(color) - qBlue(m_seed);
    return double(r * r + g * g + b * b) <= m_limit;
}
bool AutoSegmentJob::floodStep(int budgetMs) {
    QElapsedTimer clock; clock.start();
    const int width = m_size.width(), height = m_size.height(), count = width * height;
    while (clock.elapsed() < budgetMs) {
        if (m_stack.isEmpty()) {
            if (!m_component.isEmpty()) {
                if (m_component.size() >= m_minArea) {
                    const quint32 id = m_nextId++;
                    Blob blob{id, int(m_component.size()), width, height, -1, -1};
                    for (int p : m_component) {
                        m_labels[p] = id;
                        const int x = p % width, y = p / width;
                        blob.minX = qMin(blob.minX, x); blob.maxX = qMax(blob.maxX, x);
                        blob.minY = qMin(blob.minY, y); blob.maxY = qMax(blob.maxY, y);
                    }
                    m_blobs.append(blob);
                }
                m_component.clear();
            }
            while (m_cursor < count && (m_visited.at(m_cursor) || m_blocked.at(m_cursor))) ++m_cursor;
            if (m_cursor >= count) return false;
            const int seed = m_cursor;
            m_visited[seed] = 1;
            m_seed = reinterpret_cast<const QRgb*>(m_image.constScanLine(seed / width))[seed % width];
            m_stack.append(seed); m_component.append(seed);
        } else {
            const int p = m_stack.takeLast();
            const int x = p % width, y = p / width;
            auto visit = [&](int q) {
                if (m_visited.at(q)) return;
                if (m_blocked.at(q)) { m_visited[q] = 1; return; }
                if (matches(q)) { m_visited[q] = 1; m_stack.append(q); m_component.append(q); }
                // 不匹配像素保持未访问，留给扫描阶段作为自己区域的种子；只在相邻扩散时重复检查。
            };
            if (x > 0) visit(p - 1);
            if (x + 1 < width) visit(p + 1);
            if (y > 0) visit(p - width);
            if (y + 1 < height) visit(p + width);
        }
    }
    return true;
}
void AutoSegmentJob::holeStep() {
    if (m_blobIndex >= m_blobs.size()) { m_stage = Build; return; }
    Blob& blob = m_blobs[m_blobIndex];
    const int width = m_size.width();
    const int bw = blob.maxX - blob.minX + 1, bh = blob.maxY - blob.minY + 1;
    if (bw <= 0 || bh <= 0) { ++m_blobIndex; return; }
    // 外围再加一圈虚拟边框，从边框向内泛洪：本区域像素是墙，其余都可通行。
    // 这样能区分“本区域围出来的孔”和“别的区域内部的孔”。
    const int gw = bw + 2, gh = bh + 2;
    m_reach.fill(0, gw * gh);
    m_queue.clear();
    auto local = [&](int x, int y) { return (y - blob.minY + 1) * gw + (x - blob.minX + 1); };
    auto inside = [&](int x, int y) { return x >= blob.minX && x <= blob.maxX && y >= blob.minY && y <= blob.maxY; };
    auto passable = [&](int x, int y) {
        if (x < blob.minX - 1 || x > blob.maxX + 1 || y < blob.minY - 1 || y > blob.maxY + 1) return;
        const int li = local(x, y);
        if (m_reach[li]) return;
        if (inside(x, y) && (m_labels[y * width + x] == blob.id || m_blocked[y * width + x])) return;
        m_reach[li] = 1; m_queue.append(li);
    };
    for (int x = blob.minX - 1; x <= blob.maxX + 1; ++x) { passable(x, blob.minY - 1); passable(x, blob.maxY + 1); }
    for (int y = blob.minY; y <= blob.maxY; ++y) { passable(blob.minX - 1, y); passable(blob.maxX + 1, y); }
    while (!m_queue.isEmpty()) {
        const int li = m_queue.takeLast();
        const int x = li % gw - 1 + blob.minX, y = li / gw - 1 + blob.minY;
        passable(x - 1, y); passable(x + 1, y); passable(x, y - 1); passable(x, y + 1);
    }
    struct Hole { QVector<int> pixels; int area = 0; bool touchesOther = false; };
    QVector<Hole> holes;
    qint64 totalHole = 0;
    for (int y = blob.minY; y <= blob.maxY; ++y) {
        for (int x = blob.minX; x <= blob.maxX; ++x) {
            const int li = local(x, y);
            const int p = y * width + x;
            if (m_labels[p] != 0 || m_reach[li] || m_blocked[p]) continue;
            Hole hole;
            m_queue.clear(); m_queue.append(li); m_reach[li] = 2;
            while (!m_queue.isEmpty()) {
                const int q = m_queue.takeLast();
                const int qx = q % gw - 1 + blob.minX, qy = q / gw - 1 + blob.minY;
                hole.pixels.append(qy * width + qx); ++hole.area;
                auto add = [&](int nx, int ny) {
                    if (!inside(nx, ny)) return;
                    const int l = local(nx, ny);
                    if (m_reach[l] || m_labels[ny * width + nx] != 0 || m_blocked[ny * width + nx]) return;
                    m_reach[l] = 2; m_queue.append(l);
                };
                add(qx - 1, qy); add(qx + 1, qy); add(qx, qy - 1); add(qx, qy + 1);
                // 孔壁只要碰到别的区域，就说明这个孔其实在别的区域内部，不能算本区域的孔。
                const int nbs[4][2] = {{qx - 1, qy}, {qx + 1, qy}, {qx, qy - 1}, {qx, qy + 1}};
                for (const auto& nb : nbs) {
                    if (!inside(nb[0], nb[1])) continue;
                    const quint32 nl = m_labels[nb[1] * width + nb[0]];
                    if (nl != 0 && nl != blob.id) hole.touchesOther = true;
                    if (m_blocked[nb[1] * width + nb[0]]) hole.touchesOther = true;
                }
            }
            totalHole += hole.area;
            holes.append(hole);
        }
    }
    // 以“外边缘围成的总面积”（区域 + 所有孔）为基准，过滤掉比例过小的孔。
    const qint64 outer = blob.area + totalHole;
    for (const Hole& hole : holes) {
        if (!hole.touchesOther && hole.area * 100 <= outer * m_holePct) {
            for (int p : hole.pixels) m_labels[p] = blob.id;
            blob.area += hole.area;
        }
    }
    ++m_blobIndex;
}
void AutoSegmentJob::buildSpans() {
    const int width = m_size.width(), height = m_size.height();
    m_result.clear(); m_result.resize(m_nextId);
    for (int y = 0; y < height; ++y) {
        const quint32* row = m_labels.constData() + y * width;
        int x = 0;
        while (x < width) {
            const quint32 id = row[x];
            if (!id) { ++x; continue; }
            const int begin = x;
            while (x < width && row[x] == id) ++x;
            if (id < quint32(m_result.size())) m_result[id].append(Span(y, begin, x));
        }
    }
    m_labels.clear(); m_visited.clear(); m_reach.clear(); m_queue.clear(); m_stack.clear(); m_component.clear();
    QVector<QVector<Span>> result = m_result.mid(1);
    if (completed) completed(result);
    deleteLater();
}
void AutoSegmentJob::step() {
    if (m_stage == Flood) {
        if (!floodStep(8)) { m_stage = Holes; m_blobIndex = 0; m_stack.clear(); m_component.clear(); }
    } else if (m_stage == Holes) {
        holeStep();
    } else {
        buildSpans();
        return;
    }
    m_timer.start(0);
}
}
