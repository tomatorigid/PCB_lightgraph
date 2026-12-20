#ifndef EDGESMOOTHER_H
#define EDGESMOOTHER_H

#include <QImage>
#include <QVector>

/**
 * @brief 曲线边缘：把锯齿状/破碎的颜色交界修成平滑曲线
 *
 * 二值层用「有符号距离场 → 均值模糊 → 零等值面重采样」的方式重画边界：
 * 阶梯状的 45° 锯齿会被抹平成连续曲线，而 L 形这种宏观直角只会在半径范围内
 * 轻微圆角，不会被削成 C 形。半径越大越平滑。
 *
 * 合成预览没有几何语义，用圆形中值滤波抑制锯齿与孤立碎点，保持色块形状。
 */
namespace EdgeSmoother {
// 二值层平滑 + 合成预览按平滑后的分层重着色。radius 为像素半径，<=0 时不做任何修改。
// lut16 可选：指向 16 项权威合成色表（下标 = copper<<3|mask<<2|silk<<1|bottom）。
//          平滑可能造出平滑前不存在的材质组合，此时用该表取色；为空则保持原像素色。
// 返回发生变化的层数量。
int apply(const QVector<QImage*>& layers, QImage* composite, int radius, const QRgb* lut16 = nullptr);

// 同上，但只写回 allow 中标记为 1 的像素（区域级曲线边缘）。
int applyMasked(const QVector<QImage*>& layers, QImage* composite, int radius, const QVector<quint8>& allow,
                const QRgb* lut16 = nullptr);
}
#endif
