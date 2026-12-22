#ifndef GPURENDERBACKEND_H
#define GPURENDERBACKEND_H

#include <QImage>
#include <QString>
#include <QRgb>

namespace Regions { struct RenderContext; struct Mesh; }

// 跨厂商 GPU 计算后端：用 OpenGL 4.3 计算着色器（NVIDIA / AMD / Intel 通用）一次性完成
// 基础层的逐像素判定（金属/丝印/敷铜/基材/网点）与合成，输出 4 张二值层 + 合成底图。
// 任何一步失败都返回 false，由调用方回退到 CPU 路径（输出与 CPU 一致）。
class GpuRenderBackend {
public:
    static GpuRenderBackend &instance();
    // 探测一次：当前机器能否创建 OpenGL 4.3 上下文并编译计算着色器。
    static bool supported();
    static QString deviceName();
    // 最近一次初始化失败的原因（成功时为空）。
    static QString lastError();
    // 释放 GPU 端输入/输出缓冲并重置上传缓存；之后再次渲染会按需重新分配。
    // 用于切回 CPU 后端或载入小图后回收显存，避免大图缓冲长期驻留。
    void releaseCaches();

    bool render(int w, int h, qint64 srcKey, const QRgb *src,
                const QString &finishType,
                int goldThresh, int silkThresh, int transThresh, int copperThresh,
                bool isWhiteMask, bool enableBareSubstrate, bool bareGrayBinding,
                int bareMin, int bareMax, int similarity,
                const QRgb *compositeLut,
                const Regions::RenderContext *regions,
                const Regions::Mesh *globalMesh,
                QImage &outCopper, QImage &outMask, QImage &outSilk, QImage &outBottom, QImage &outComposite);

private:
    GpuRenderBackend();
    ~GpuRenderBackend();
    GpuRenderBackend(const GpuRenderBackend &) = delete;
    GpuRenderBackend &operator=(const GpuRenderBackend &) = delete;

    struct Impl;
    Impl *d = nullptr;
};

#endif // GPURENDERBACKEND_H
