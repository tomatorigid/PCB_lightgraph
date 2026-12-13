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

// 返回被清除的小点像素数；layers 为四个二值层，composite 可为空。
int apply(const QVector<QImage*>& layers, QImage* composite, const Options& options);
}
#endif
