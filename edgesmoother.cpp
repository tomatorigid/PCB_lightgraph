#include "edgesmoother.h"

#include <QVector>
#include <algorithm>
#include <cmath>
#include <QThread>
#include <thread>
#include <vector>

namespace {
// 两趟倒角距离变换（1, 1.414 近似），输入为前景掩码，输出为到最近背景的距离。
// 数据放在带有 1 像素哨兵边框的缓冲里（边框恒为 inf，不参与更新），
// 内循环因此没有越界判断，也不需要每像素的除法取坐标。
void distanceTransformPadded(const quint8* mask, float* dist, int stride, int rows, bool toBackground)
{
    const float inf = 1e9f;
    const int n = stride * rows;
    std::fill(dist, dist + n, inf);
    for (int y = 1; y + 1 < rows; ++y) {
        const quint8* maskRow = mask + size_t(y) * stride;
        float* row = dist + size_t(y) * stride;
        for (int x = 1; x + 1 < stride; ++x) {
            const bool inside = maskRow[x] != 0;
            row[x] = (toBackground ? !inside : inside) ? 0.0f : inf;
        }
    }
    const float diagonal = 1.41421356f;
    for (int y = 1; y + 1 < rows; ++y) {
        float* row = dist + size_t(y) * stride;
        const float* prev = row - stride;
        for (int x = 1; x + 1 < stride; ++x) {
            float best = row[x];
            best = qMin(best, row[x - 1] + 1.0f);
            best = qMin(best, prev[x] + 1.0f);
            best = qMin(best, prev[x - 1] + diagonal);
            best = qMin(best, prev[x + 1] + diagonal);
            row[x] = best;
        }
    }
    for (int y = rows - 2; y >= 1; --y) {
        float* row = dist + size_t(y) * stride;
        const float* next = row + stride;
        for (int x = stride - 2; x >= 1; --x) {
            float best = row[x];
            best = qMin(best, row[x + 1] + 1.0f);
            best = qMin(best, next[x] + 1.0f);
            best = qMin(best, next[x + 1] + diagonal);
            best = qMin(best, next[x - 1] + diagonal);
            row[x] = best;
        }
    }
}

// 可分离盒式模糊，两趟累加避免 O(N·r)。
void boxBlur(float* data, int width, int height, int radius)
{
    if (radius <= 0) return;
    const float inv = 1.0f / float(radius * 2 + 1);
    std::vector<float> line(size_t(qMax(width, height)));
    for (int y = 0; y < height; ++y) {
        float* row = data + size_t(y) * width;
        float sum = 0;
        for (int x = -radius; x <= radius; ++x) sum += row[qBound(0, x, width - 1)];
        for (int x = 0; x < width; ++x) {
            line[x] = sum * inv;
            sum -= row[qBound(0, x - radius, width - 1)];
            sum += row[qBound(0, x + radius + 1, width - 1)];
        }
        for (int x = 0; x < width; ++x) row[x] = line[x];
    }
    for (int x = 0; x < width; ++x) {
        float sum = 0;
        for (int y = -radius; y <= radius; ++y) sum += data[size_t(qBound(0, y, height - 1)) * width + x];
        for (int y = 0; y < height; ++y) {
            line[y] = sum * inv;
            sum -= data[size_t(qBound(0, y - radius, height - 1)) * width + x];
            sum += data[size_t(qBound(0, y + radius + 1, height - 1)) * width + x];
        }
        for (int y = 0; y < height; ++y) data[size_t(y) * width + x] = line[y];
    }
}

// 单层平滑：输入二值掩码，输出平滑后的二值掩码。
void smoothMask(const quint8* mask, quint8* out, int width, int height, int radius)
{
    const int n = width * height;
    // 带 1 像素哨兵边框的缓冲：距离变换与连通域扫描都不必做越界/换行判断。
    const int stride = width + 2;
    const int rows = height + 2;
    const int paddedSize = stride * rows;
    std::vector<quint8> paddedMask(static_cast<size_t>(paddedSize), 0);
    for (int y = 0; y < height; ++y) {
        const quint8* src = mask + size_t(y) * width;
        quint8* dst = paddedMask.data() + size_t(y + 1) * stride + 1;
        std::copy(src, src + width, dst);
    }
    // CORE-11：两次距离变换共用同一 float 缓冲（原先各占一份 48MB/线程）。
    // 先算“到前景的距离”填背景像素，再在同一缓冲上算“到背景的距离”填前景像素；
    // 结束时该缓冲正好保存背景距离，与下方 pbg 的用途一致。两次 DT 都先整块覆写，无跨调用状态。
    std::vector<float> distBuf(static_cast<size_t>(paddedSize));
    const float clampDist = float(radius * 2);
    std::vector<float> field(static_cast<size_t>(n));
    distanceTransformPadded(paddedMask.data(), distBuf.data(), stride, rows, false);
    for (int y = 0; y < height; ++y) {
        const quint8* mrow = paddedMask.data() + size_t(y + 1) * stride + 1;
        const float* fgRow = distBuf.data() + size_t(y + 1) * stride + 1;
        float* frow = field.data() + size_t(y) * width;
        for (int x = 0; x < width; ++x)
            frow[x] = mrow[x] ? 0.0f : -qMin(fgRow[x], clampDist);
    }
    distanceTransformPadded(paddedMask.data(), distBuf.data(), stride, rows, true);
    for (int y = 0; y < height; ++y) {
        const quint8* mrow = paddedMask.data() + size_t(y + 1) * stride + 1;
        const float* bgRow = distBuf.data() + size_t(y + 1) * stride + 1;
        float* frow = field.data() + size_t(y) * width;
        for (int x = 0; x < width; ++x)
            if (mrow[x]) frow[x] = qMin(bgRow[x], clampDist);
    }
    boxBlur(field.data(), width, height, radius);

    // 细长结构（走线）不能被平滑吃掉：先按平滑结果重画，再把原图里“细但成片”的组件补回去。
    // 破碎的小碎片（面积小）不补，正是要让它们并进大色块。
    // CORE-11：直接用 out 记录“必须保留”的像素（原实现另存一份 keep，多占 12MB/线程）。
    for (int i = 0; i < n; ++i) out[i] = field[size_t(i)] > 0.0f ? 1 : 0;
    {
        const int pn = paddedSize;
        std::vector<quint8> visited(static_cast<size_t>(pn), 0);
        std::vector<int> stack;
        std::vector<int> members;
        stack.reserve(size_t(n) / 8 + 16);
        members.reserve(size_t(n) / 8 + 16);
        const quint8* pmask = paddedMask.data();
        const float* pbg = distBuf.data();
        for (int y = 1; y + 1 < rows; ++y) {
            for (int x = 1; x + 1 < stride; ++x) {
                const int start = y * stride + x;
                if (visited[start] || !pmask[start]) continue;
                stack.clear();
                members.clear();
                stack.push_back(start);
                visited[start] = 1;
                // 组件的“厚度”用最大倒角距离衡量：细走线的中心距离小（2~3px），
                // 成片色块的中心距离随尺寸增长。判据不能只用布尔阈值，否则 3~5px 走线也会被判成厚体，
                // 半径 4 的模糊会把它们整条抹掉（实测 3px 线会 100% 消失）。
                // 采用与平滑半径相关的阈值：最大距离超过 radius 的组件才允许被平滑，
                // 细线（厚度 <= radius）仍整块补回。
                float maxDist = 0.0f;
                while (!stack.empty()) {
                    const int i = stack.back();
                    stack.pop_back();
                    members.push_back(i);
                    if (pbg[i] > maxDist) maxDist = pbg[i];
                    // 边框恒为 0，因此四邻域直接取不用判断换行。
                    const int j1 = i - 1;
                    if (!visited[j1] && pmask[j1]) { visited[j1] = 1; stack.push_back(j1); }
                    const int j2 = i + 1;
                    if (!visited[j2] && pmask[j2]) { visited[j2] = 1; stack.push_back(j2); }
                    const int j3 = i - stride;
                    if (!visited[j3] && pmask[j3]) { visited[j3] = 1; stack.push_back(j3); }
                    const int j4 = i + stride;
                    if (!visited[j4] && pmask[j4]) { visited[j4] = 1; stack.push_back(j4); }
                }
                // radius<=0 时本函数不会被调用；这里仍做保护，避免除零/负数比较。
                const float thinLimit = qMax(1.0f, float(radius));
                if (maxDist <= thinLimit && members.size() >= 40) {
                    for (int i : members) {
                        const int mx = i % stride - 1;
                        const int my = i / stride - 1;
                        out[size_t(my) * width + mx] = 1;
                    }
                }
            }
        }
    }
}
}

static int applyImpl(const QVector<QImage*>& layers, QImage* composite, int radius, const quint8* allow,
                     const QRgb* lut16)
{
    if (radius <= 0 || layers.isEmpty()) return 0;
    QVector<QImage*> valid;
    for (QImage* layer : layers)
        if (layer && !layer->isNull()) valid.append(layer);
    if (valid.isEmpty()) return 0;
    const int width = valid.first()->width();
    const int height = valid.first()->height();
    if (width <= 0 || height <= 0) return 0;
    for (QImage* layer : valid)
        if (layer->width() != width || layer->height() != height) return 0;
    // CORE-09：合成分成图也参与后续写回，尺寸与图层不一致时 scanLine(y)/line[x] 会越界。
    // 图层尺寸已在上方统一校验，这里对 composite 做同样的拒绝而不是崩溃。
    if (composite && !composite->isNull()
        && (composite->width() != width || composite->height() != height)) {
        return 0;
    }

    const int layerCount = valid.size();
    const int n = width * height;

    // 1) 读入二值掩码（一次遍历，四层并行）。
    std::vector<std::vector<quint8>> before(static_cast<size_t>(layerCount));
    for (int i = 0; i < layerCount; ++i) before[size_t(i)].resize(size_t(n));
    {
        std::vector<std::thread> workers;
        const int threads = qBound(1, qMin(layerCount, QThread::idealThreadCount()), 8);
        if (threads <= 1) {
            for (int i = 0; i < layerCount; ++i) {
                const QImage& image = *valid[i];
                for (int y = 0; y < height; ++y) {
                    const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                    quint8* dst = before[size_t(i)].data() + size_t(y) * width;
                    for (int x = 0; x < width; ++x) dst[x] = qGray(line[x]) > 128 ? 1 : 0;
                }
            }
        } else {
            workers.reserve(size_t(threads));
            for (int t = 0; t < threads; ++t) {
                workers.emplace_back([&, t]() {
                    for (int i = t; i < layerCount; i += threads) {
                        const QImage& image = *valid[i];
                        for (int y = 0; y < height; ++y) {
                            const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                            quint8* dst = before[size_t(i)].data() + size_t(y) * width;
                            for (int x = 0; x < width; ++x) dst[x] = qGray(line[x]) > 128 ? 1 : 0;
                        }
                    }
                });
            }
            for (std::thread& worker : workers) worker.join();
        }
    }

    // 2) 每层各自做距离场平滑（层间独立，按层并行）。
    std::vector<std::vector<quint8>> after(static_cast<size_t>(layerCount));
    for (int i = 0; i < layerCount; ++i) after[size_t(i)].resize(size_t(n));
    {
        std::vector<std::thread> workers;
        const int threads = qBound(1, qMin(layerCount, QThread::idealThreadCount()), 8);
        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([&, t]() {
                for (int i = t; i < layerCount; i += threads)
                    smoothMask(before[size_t(i)].data(), after[size_t(i)].data(), width, height, radius);
            });
        }
        for (std::thread& worker : workers) worker.join();
    }

    // 防止各层独立平滑导致铜/阻焊开窗/丝印三者同时为 1（物理上裸露金属上不能有丝印）：
    // 原属裸露金属的保留金属并清除渗入的丝印；否则保留丝印并清除渗入的铜。
    if (layerCount >= 3) {
        for (int i = 0; i < n; ++i) {
            if (allow && !allow[i]) continue;
            if (after[0][size_t(i)] && after[1][size_t(i)] && after[2][size_t(i)]) {
                if (before[0][size_t(i)] && before[1][size_t(i)]) {
                    after[2][size_t(i)] = 0;
                } else {
                    after[0][size_t(i)] = 0;
                }
            }
        }
    }

    int changed = 0;
    for (int i = 0; i < layerCount; ++i) {
        QImage& target = *valid[i];
        bool layerChanged = false;
        for (int y = 0; y < height; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(target.scanLine(y));
            const quint8* src = after[size_t(i)].data() + size_t(y) * width;
            const quint8* selected = allow ? allow + size_t(y) * width : nullptr;
            for (int x = 0; x < width; ++x) {
                if (selected && !selected[x]) continue;
                const QRgb value = src[x] ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
                if (line[x] != value) { line[x] = value; layerChanged = true; }
            }
        }
        if (layerChanged) ++changed;
    }
    if (changed == 0) return 0;

    // 3) 从原合成图为每种图层组合取一个代表色，仅重画图层组合发生变化的像素。
    //    同一组合可能有不同预览色，不对未变化的像素重着色。查表耗时不随半径增长。
    if (composite && !composite->isNull()) {
        const QImage source = *composite;
        std::vector<QRgb> palette(1u << layerCount, 0);
        std::vector<quint8> hasColor(1u << layerCount, 0);
        for (int y = 0; y < height; ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(source.constScanLine(y));
            for (int x = 0; x < width; ++x) {
                quint32 tuple = 0;
                for (int i = 0; i < layerCount; ++i)
                    tuple = (tuple << 1) | before[size_t(i)][size_t(y) * width + x];
                if (!hasColor[tuple]) { hasColor[tuple] = 1; palette[tuple] = line[x]; }
            }
        }
        for (int y = 0; y < height; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(composite->scanLine(y));
            for (int x = 0; x < width; ++x) {
                const size_t index = size_t(y) * width + x;
                if (allow && !allow[index]) continue;
                quint32 oldTuple = 0, newTuple = 0;
                for (int i = 0; i < layerCount; ++i) {
                    oldTuple = (oldTuple << 1) | before[size_t(i)][index];
                    newTuple = (newTuple << 1) | after[size_t(i)][index];
                }
                if (newTuple == oldTuple) continue;
                if (hasColor[newTuple]) line[x] = palette[newTuple];
                // 平滑造出的新组合：用权威表取色，避免图层已变而合成图保留旧色。
                // 仅 4 层布局与表定义一致时才可用。
                else if (lut16 && layerCount == 4) line[x] = lut16[newTuple];
            }
        }
    }
    return changed;
}

int EdgeSmoother::apply(const QVector<QImage*>& layers, QImage* composite, int radius, const QRgb* lut16)
{
    return applyImpl(layers, composite, radius, nullptr, lut16);
}

int EdgeSmoother::applyMasked(const QVector<QImage*>& layers, QImage* composite, int radius, const QVector<quint8>& allow,
                              const QRgb* lut16)
{
    if (layers.isEmpty() || !layers.first() || allow.size() != qint64(layers.first()->width()) * layers.first()->height()) return 0;
    return applyImpl(layers, composite, radius, allow.constData(), lut16);
}
