#include "speckfilter.h"

#include <QHash>
#include <algorithm>
#include <vector>

int SpeckFilter::lutIndexForState(quint8 st) {
    // 两套位序互为反序，这里把 4 位翻转；详见头文件注释。
    return int(((st & 0x1u) << 3) | ((st & 0x2u) << 1) | ((st & 0x4u) >> 1) | ((st & 0x8u) >> 3));
}

namespace {

int thresholdFor(quint32 owner, const SpeckFilter::Options& options)
{
    if (!options.regions || owner == 0) return options.globalMinArea;
    const QMap<quint32, Regions::Parameters>& parameters = options.regions->parameters;
    auto it = parameters.constFind(owner);
    if (it != parameters.constEnd()) return it.value()[Regions::Speck];
    return options.globalMinArea;
}

quint32 majorityOwner(const std::vector<int>& component, const QVector<quint32>& owners)
{
    if (owners.isEmpty()) return 0;
    QHash<quint32, int> votes;
    for (int index : component) {
        if (index < 0 || index >= owners.size()) continue;
        ++votes[owners.at(index)];
    }
    quint32 best = 0;
    int bestCount = -1;
    for (auto it = votes.constBegin(); it != votes.constEnd(); ++it) {
        if (it.value() > bestCount) { bestCount = it.value(); best = it.key(); }
    }
    return best;
}

int cleanBinaryLayer(QImage& layer, int width, int height, const SpeckFilter::Options& options, const QVector<quint32>& owners)
{
    const int lw = qMin(width, layer.width());
    const int lh = qMin(height, layer.height());
    if (lw <= 0 || lh <= 0) return 0;

    const int total = lw * lh;
    std::vector<quint8> mask(static_cast<size_t>(total), 0);
    for (int y = 0; y < lh; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(layer.constScanLine(y));
        quint8* dst = mask.data() + static_cast<size_t>(y) * lw;
        for (int x = 0; x < lw; ++x) {
            dst[x] = qGray(line[x]) > 128 ? 1 : 0;
        }
    }

    std::vector<quint8> visited(static_cast<size_t>(total), 0);
    std::vector<int> stack;
    std::vector<int> component;
    stack.reserve(1024);
    component.reserve(1024);
    int changed = 0;

    // 先清除面积小于阈值的白色孤立小块（1 -> 0），再填充面积小于阈值的黑色小孔洞（0 -> 1）。
    // 两趟都不对碎块做邻域加权扩张，保证阈值拉大只会单调消除更多细碎结构，不会把密集小点糊成大块。
    for (int pass = 0; pass < 2; ++pass) {
        const quint8 targetVal = (pass == 0) ? 1 : 0;
        const quint8 fillVal = (pass == 0) ? 0 : 1;
        std::fill(visited.begin(), visited.end(), 0);
        for (int start = 0; start < total; ++start) {
            if (visited[start] || mask[start] != targetVal) continue;
            component.clear();
            stack.clear();
            stack.push_back(start);
            visited[start] = 1;
            while (!stack.empty()) {
                const int idx = stack.back();
                stack.pop_back();
                component.push_back(idx);
                const int px = idx % lw;
                const int py = idx / lw;
                if (px > 0) {
                    const int n = idx - 1;
                    if (!visited[n] && mask[n] == targetVal) { visited[n] = 1; stack.push_back(n); }
                }
                if (px + 1 < lw) {
                    const int n = idx + 1;
                    if (!visited[n] && mask[n] == targetVal) { visited[n] = 1; stack.push_back(n); }
                }
                if (py > 0) {
                    const int n = idx - lw;
                    if (!visited[n] && mask[n] == targetVal) { visited[n] = 1; stack.push_back(n); }
                }
                if (py + 1 < lh) {
                    const int n = idx + lw;
                    if (!visited[n] && mask[n] == targetVal) { visited[n] = 1; stack.push_back(n); }
                }
            }
            const quint32 owner = majorityOwner(component, owners);
            const int threshold = thresholdFor(owner, options);
            if (threshold <= 0 || static_cast<int>(component.size()) >= threshold) continue;
            for (int idx : component) mask[idx] = fillVal;
            changed += static_cast<int>(component.size());
        }
    }

    if (changed > 0) {
        for (int y = 0; y < lh; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(layer.scanLine(y));
            const quint8* src = mask.data() + static_cast<size_t>(y) * lw;
            for (int x = 0; x < lw; ++x) {
                line[x] = src[x] ? 0xFFFFFFFFu : 0xFF000000u;
            }
        }
    }
    return changed;
}
}

int SpeckFilter::apply(const QVector<QImage*>& layers, QImage* composite, const Options& options,
                         const QRgb* lut16)
{
    if (layers.isEmpty()) return 0;
    int width = 0;
    int height = 0;
    for (QImage* layer : layers) {
        if (layer && !layer->isNull()) { width = layer->width(); height = layer->height(); break; }
    }
    if (width <= 0 || height <= 0) return 0;

    const int total = width * height;
    const QVector<quint32> emptyOwners;
    const QVector<quint32>& owners = options.regions ? options.regions->owners : emptyOwners;
    const int topCount = qMin(3, static_cast<int>(layers.size()));

    std::vector<quint8> beforeState(static_cast<size_t>(total), 0);
    auto readTopStates = [&](std::vector<quint8>& out) {
        std::fill(out.begin(), out.end(), 0);
        for (int li = 0; li < topCount; ++li) {
            const QImage* layer = layers.at(li);
            if (!layer || layer->isNull()) continue;
            const int lw = qMin(width, layer->width());
            const int lh = qMin(height, layer->height());
            const quint8 bit = static_cast<quint8>(1u << li);
            for (int y = 0; y < lh; ++y) {
                const QRgb* line = reinterpret_cast<const QRgb*>(layer->constScanLine(y));
                quint8* dst = out.data() + static_cast<size_t>(y) * width;
                for (int x = 0; x < lw; ++x) {
                    if (qGray(line[x]) > 128) dst[x] |= bit;
                }
            }
        }
    };

    readTopStates(beforeState);

    // 1) 按顶层材料组合状态 (copper, mask, silk) 清理孤立小块/小孔：
    //    解决跨层边界小点（如紧贴敷铜的金属小点、丝印内的阻焊小点）单层无法判小的问题。
    int removed = 0;
    if (topCount >= 2) {
        std::vector<quint8> visited(static_cast<size_t>(total), 0);
        std::vector<quint8> isSpeck(static_cast<size_t>(total), 0);
        std::vector<int> stack;
        std::vector<int> component;
        stack.reserve(1024);
        component.reserve(1024);

        for (int start = 0; start < total; ++start) {
            if (visited[start]) continue;
            const quint8 targetState = beforeState[start];
            component.clear();
            stack.clear();
            stack.push_back(start);
            visited[start] = 1;
            while (!stack.empty()) {
                const int idx = stack.back();
                stack.pop_back();
                component.push_back(idx);
                const int px = idx % width;
                const int py = idx / width;
                if (px > 0) {
                    const int n = idx - 1;
                    if (!visited[n] && beforeState[n] == targetState) { visited[n] = 1; stack.push_back(n); }
                }
                if (px + 1 < width) {
                    const int n = idx + 1;
                    if (!visited[n] && beforeState[n] == targetState) { visited[n] = 1; stack.push_back(n); }
                }
                if (py > 0) {
                    const int n = idx - width;
                    if (!visited[n] && beforeState[n] == targetState) { visited[n] = 1; stack.push_back(n); }
                }
                if (py + 1 < height) {
                    const int n = idx + width;
                    if (!visited[n] && beforeState[n] == targetState) { visited[n] = 1; stack.push_back(n); }
                }
            }
            const quint32 owner = majorityOwner(component, owners);
            const int threshold = thresholdFor(owner, options);
            if (threshold <= 0 || static_cast<int>(component.size()) >= threshold) continue;
            for (int idx : component) isSpeck[idx] = 1;
            removed += static_cast<int>(component.size());
        }

        if (removed > 0) {
            // 多源 BFS：只从非小点（>= 阈值）向外扩散，保证密集小点只被附近大色块吸收，绝不互相融合。
            std::vector<quint8> resolvedState = beforeState;
            std::vector<int> bfsQueue;
            bfsQueue.reserve(static_cast<size_t>(removed));
            for (int idx = 0; idx < total; ++idx) {
                if (!isSpeck[idx]) continue;
                const int px = idx % width;
                const int py = idx / width;
                const int ns[4] = {
                    px > 0 ? idx - 1 : -1,
                    px + 1 < width ? idx + 1 : -1,
                    py > 0 ? idx - width : -1,
                    py + 1 < height ? idx + width : -1
                };
                int votes[8] = {0};
                int bestState = -1;
                int bestVotes = 0;
                for (int n : ns) {
                    if (n < 0 || isSpeck[n]) continue;
                    const quint8 s = beforeState[n];
                    if (++votes[s] > bestVotes) { bestVotes = votes[s]; bestState = s; }
                }
                if (bestState >= 0) {
                    resolvedState[idx] = static_cast<quint8>(bestState);
                    isSpeck[idx] = 2; // 已确定，可作为下一层扩展源
                    bfsQueue.push_back(idx);
                }
            }
            for (size_t head = 0; head < bfsQueue.size(); ++head) {
                const int idx = bfsQueue[head];
                const quint8 s = resolvedState[idx];
                const int px = idx % width;
                const int py = idx / width;
                const int ns[4] = {
                    px > 0 ? idx - 1 : -1,
                    px + 1 < width ? idx + 1 : -1,
                    py > 0 ? idx - width : -1,
                    py + 1 < height ? idx + width : -1
                };
                for (int n : ns) {
                    if (n >= 0 && isSpeck[n] == 1) {
                        resolvedState[n] = s;
                        isSpeck[n] = 2;
                        bfsQueue.push_back(n);
                    }
                }
            }

            for (int li = 0; li < topCount; ++li) {
                QImage* layer = layers.at(li);
                if (!layer || layer->isNull()) continue;
                const int lw = qMin(width, layer->width());
                const int lh = qMin(height, layer->height());
                const quint8 bit = static_cast<quint8>(1u << li);
                for (int y = 0; y < lh; ++y) {
                    QRgb* line = reinterpret_cast<QRgb*>(layer->scanLine(y));
                    const quint8* src = resolvedState.data() + static_cast<size_t>(y) * width;
                    for (int x = 0; x < lw; ++x) {
                        line[x] = (src[x] & bit) ? 0xFFFFFFFFu : 0xFF000000u;
                    }
                }
            }
        }
    }

    // 2) 各二值层独立扫尾（包含底层透光层，同时消除残余小白点与小黑洞）。
    for (QImage* layer : layers) {
        if (!layer || layer->isNull()) continue;
        removed += cleanBinaryLayer(*layer, width, height, options, owners);
    }

    // 2.5) 物理状态兜底 + 金属线完全围住的非金属“封闭孤岛”清理：
    //      即便内部混合了多种非金属层状态（如丝印+阻焊+铜下阻焊），只要整体被金属线封闭且总面积小于阈值，
    //      就整块回填为周围金属状态（铜=1, 阻焊开窗=1, 丝印=0）。
    if (topCount >= 3 && layers[0] && !layers[0]->isNull()
        && layers[1] && !layers[1]->isNull() && layers[2] && !layers[2]->isNull()) {
        std::vector<quint8> enclosedState(static_cast<size_t>(total), 0);
        readTopStates(enclosedState);

        bool fixedOverlap = false;
        for (int i = 0; i < total; ++i) {
            if (enclosedState[i] == 7u) {
                enclosedState[i] = 3u;
                fixedOverlap = true;
            }
        }
        if (fixedOverlap) {
            for (int y = 0; y < height; ++y) {
                QRgb* lineS = reinterpret_cast<QRgb*>(layers[2]->scanLine(y));
                const quint8* row = enclosedState.data() + static_cast<size_t>(y) * width;
                for (int x = 0; x < width; ++x) {
                    if ((row[x] & 4u) == 0u && qGray(lineS[x]) > 128) lineS[x] = 0xFF000000u;
                }
            }
        }

        std::vector<quint8> visitedEnc(static_cast<size_t>(total), 0);
        std::vector<int> encStack;
        std::vector<int> encComp;
        encStack.reserve(1024);
        encComp.reserve(1024);
        int enclosedFilled = 0;

        for (int start = 0; start < total; ++start) {
            const bool isMetalStart = (enclosedState[start] & 3u) == 3u;
            if (visitedEnc[start] || isMetalStart) continue;
            encComp.clear();
            encStack.clear();
            encStack.push_back(start);
            visitedEnc[start] = 1;
            bool touchesBorder = false;
            while (!encStack.empty()) {
                const int idx = encStack.back();
                encStack.pop_back();
                encComp.push_back(idx);
                const int px = idx % width;
                const int py = idx / width;
                if (px == 0 || py == 0 || px + 1 == width || py + 1 == height) touchesBorder = true;
                if (px > 0) {
                    const int n = idx - 1;
                    if (!visitedEnc[n] && (enclosedState[n] & 3u) != 3u) { visitedEnc[n] = 1; encStack.push_back(n); }
                }
                if (px + 1 < width) {
                    const int n = idx + 1;
                    if (!visitedEnc[n] && (enclosedState[n] & 3u) != 3u) { visitedEnc[n] = 1; encStack.push_back(n); }
                }
                if (py > 0) {
                    const int n = idx - width;
                    if (!visitedEnc[n] && (enclosedState[n] & 3u) != 3u) { visitedEnc[n] = 1; encStack.push_back(n); }
                }
                if (py + 1 < height) {
                    const int n = idx + width;
                    if (!visitedEnc[n] && (enclosedState[n] & 3u) != 3u) { visitedEnc[n] = 1; encStack.push_back(n); }
                }
            }
            if (touchesBorder) continue;
            const quint32 owner = majorityOwner(encComp, owners);
            const int threshold = thresholdFor(owner, options);
            if (threshold <= 0 || static_cast<int>(encComp.size()) >= threshold) continue;
            for (int idx : encComp) enclosedState[idx] = 3u;
            enclosedFilled += static_cast<int>(encComp.size());
        }

        if (enclosedFilled > 0) {
            removed += enclosedFilled;
            for (int li = 0; li < 3; ++li) {
                QImage* layer = layers.at(li);
                const int lw = qMin(width, layer->width());
                const int lh = qMin(height, layer->height());
                const quint8 bit = static_cast<quint8>(1u << li);
                for (int y = 0; y < lh; ++y) {
                    QRgb* line = reinterpret_cast<QRgb*>(layer->scanLine(y));
                    const quint8* src = enclosedState.data() + static_cast<size_t>(y) * width;
                    for (int x = 0; x < lw; ++x) {
                        line[x] = (src[x] & bit) ? 0xFFFFFFFFu : 0xFF000000u;
                    }
                }
            }
        }
    }

    // 3) 统计顶层变化并在合成预览上用无限半径 BFS + 状态调色板回填。
    std::vector<quint8> afterState(static_cast<size_t>(total), 0);
    readTopStates(afterState);
    int topChanged = 0;
    for (int i = 0; i < total; ++i) {
        if (afterState[i] != beforeState[i]) ++topChanged;
    }

    if (composite && !composite->isNull() && topChanged > 0) {
        const int cw = qMin(width, composite->width());
        const int ch = qMin(height, composite->height());
        std::vector<QRgb> origComp(static_cast<size_t>(total), 0);
        QRgb palette[8] = {0};
        bool hasPalette[8] = {false};

        for (int y = 0; y < ch; ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(composite->constScanLine(y));
            const int row = y * width;
            for (int x = 0; x < cw; ++x) {
                const int idx = row + x;
                const QRgb c = line[x];
                origComp[idx] = c;
                if (afterState[idx] == beforeState[idx]) {
                    const quint8 st = afterState[idx];
                    if (!hasPalette[st]) {
                        palette[st] = c;
                        hasPalette[st] = true;
                    }
                }
            }
        }

        // 从未变化的相邻像素向所有已清除区域做多源 BFS，彻底消除任意直径小点的中心残留。
        std::vector<int> nearestSrc(static_cast<size_t>(total), -1);
        std::vector<int> bfsQueue;
        bfsQueue.reserve(static_cast<size_t>(topChanged));
        for (int idx = 0; idx < total; ++idx) {
            if (afterState[idx] == beforeState[idx]) continue;
            const int px = idx % width;
            const int py = idx / width;
            if (px >= cw || py >= ch) continue;
            const int ns[4] = {
                px > 0 ? idx - 1 : -1,
                px + 1 < cw ? idx + 1 : -1,
                py > 0 ? idx - width : -1,
                py + 1 < ch ? idx + width : -1
            };
            for (int n : ns) {
                if (n >= 0 && afterState[n] == beforeState[n]) {
                    nearestSrc[idx] = n;
                    bfsQueue.push_back(idx);
                    break;
                }
            }
        }
        for (size_t head = 0; head < bfsQueue.size(); ++head) {
            const int idx = bfsQueue[head];
            const int src = nearestSrc[idx];
            const int px = idx % width;
            const int py = idx / width;
            const int ns[4] = {
                px > 0 ? idx - 1 : -1,
                px + 1 < cw ? idx + 1 : -1,
                py > 0 ? idx - width : -1,
                py + 1 < ch ? idx + width : -1
            };
            for (int n : ns) {
                if (n >= 0 && afterState[n] != beforeState[n] && nearestSrc[n] < 0) {
                    nearestSrc[n] = src;
                    bfsQueue.push_back(n);
                }
            }
        }

        for (int y = 0; y < ch; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(composite->scanLine(y));
            const int row = y * width;
            for (int x = 0; x < cw; ++x) {
                const int idx = row + x;
                if (afterState[idx] == beforeState[idx]) continue;
                const int src = nearestSrc[idx];
                const quint8 st = afterState[idx];
                if (src >= 0 && afterState[src] == st) {
                    // 邻元新状态与自身一致：直接沿用它的原色，保持局部色调。
                    line[x] = origComp[src];
                } else if (hasPalette[st]) {
                    line[x] = palette[st];
                } else if (lut16) {
                    // CORE-14：此时既没有同状态邻元、也没有从原图采样到该状态的调色板。
                    // 旧实现会「借用不同材质邻元的颜色」或干脆把像素留成旧色——合成图与图层
                    // 从此不一致。改用权威合成色表；注意下标位序与本文件的 state 互为反序，
                    // 必须经 lutIndexFromState 转换（见该函数注释）。
                    line[x] = lut16[SpeckFilter::lutIndexForState(st)];
                } else if (src >= 0) {
                    // 未提供色表的纯 API 调用：退化为借用邻元颜色（旧行为，仅为兼容保留）。
                    line[x] = origComp[src];
                }
            }
        }
    }

    return qMax(removed, topChanged);
}
