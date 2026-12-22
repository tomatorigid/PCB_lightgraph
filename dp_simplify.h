#ifndef DP_SIMPLIFY_H
#define DP_SIMPLIFY_H

#include <QImage>
#include <QVector>
#include <QPoint>

// Extract connected components (8-neighbor) from an 8-bit grayscale mask image.
QVector<QVector<QPoint>> extractConnectedComponents(const QImage& mask);

// Simplify a polyline using Douglas-Peucker algorithm.
//
// 注意（CORE-05）：输入必须是**沿曲线有序**的点列。Douglas-Peucker 用首尾连线的
// 垂直距离递归切分，输入无序时输出只会在原始点之间乱跳，几何上毫无意义。
// `extractConnectedComponents` 返回的是 DFS 访问顺序的像素集合（不是轮廓顺序），
// **不能**直接喂给本函数；若要简化轮廓，必须先按边界跟踪得到有序点列
// （仓库内已有实现：eprj3exporter.cpp 的环追踪 + simplifyClosedLoop）。
void douglasPeuckerSimplify(const QVector<QPoint>& pts, double eps, QVector<QPoint>& out);

#endif // DP_SIMPLIFY_H
