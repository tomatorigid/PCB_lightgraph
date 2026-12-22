#ifndef SPECKFILTER_H
#define SPECKFILTER_H

#include <QImage>
#include <QVector>
#include "regionmodel.h"

/**
 * @brief 细碎小点清除
 *
 * 对顶层组合状态（铜/阻焊/丝印）及各二值层（铜/阻焊/丝印/底层）做 4 连通域扫描：
 * 清除面积小于阈值的孤立小块与孤立孔洞，并按最近邻有效区域回填，
 * 同步更新合成预览（无半径限制，避免大一点的小点残留中心）。
 * 阈值支持全局值与区域覆盖（区域按连通块多数像素的归属区域取值）。
 */
namespace SpeckFilter {
struct Options {
    int globalMinArea = 0;                       // 全局面积阈值（像素），0 表示不处理
    const Regions::RenderContext* regions = nullptr; // 可选区域上下文，提供每区域覆盖值
};

// 把本文件的「层状态」换算成 ImageProcessor::buildSmootherLut 的 16 项色表下标。
//
// 两套位序是**互为反序**的，这是 CORE-14 修复中实际踩过的坑：
//   · 本文件 readTopStates：bit = 1 << li，li 依次 copper/mask/silk/bottom
//     ⇒ copper=bit0、mask=bit1、silk=bit2、bottom=bit3
//   · buildSmootherLut：copper<<3 | mask<<2 | silk<<1 | bottom
//     ⇒ copper=bit3、mask=bit2、silk=bit1、bottom=bit0
// 直接拿 state 当色表下标会取到「铜当底层、底层当铜」的材质色。
// 该函数是纯函数，单独暴露以便被直接测试（管线级用例很难稳定触发回填分支）。
int lutIndexForState(quint8 state);

// 返回被清除的小点像素数；layers 为四个二值层，composite 可为空。
//
// lut16（可选）：16 项权威合成色表，下标 = copper<<3|mask<<2|silk<<1|bottom，
// 由 ImageProcessor::buildSmootherLut 生成（位序与本文件 readTopStates 完全一致）。
// 提供后，凡「状态发生变化但既找不到同状态邻元、也没有从原图采样到调色板」的像素，
// 一律用该表取色，避免静默保留旧颜色（CORE-14）。
int apply(const QVector<QImage*>& layers, QImage* composite, const Options& options,
          const QRgb* lut16 = nullptr);
}
#endif
