#ifndef REGIONSELECTION_H
#define REGIONSELECTION_H
#include "regionmodel.h"
#include <QObject>
#include <QTimer>
#include <QImage>
#include <QPainterPath>
#include <deque>
#include <functional>
#include <vector>

namespace Regions {
class SelectionJob : public QObject {
public:
    SelectionJob(const Snapshot& before, const QSize& size, Operation operation, QObject* parent = nullptr);
    void startGeometry(const QPainterPath& path);
    void startWand(const QImage& image, const QPoint& seed, int tolerance, bool global);
    void startSmartLasso(const QImage& image, const QPainterPath& path, int threshold);
    void cancel();
    std::function<void(const QVector<Span>&)> completed;
    std::function<void(const QString&)> failed;
private:
    enum Stage { Search, Scan, Prepare, Merge };
    void step();
    bool matches(int pixel) const;
    void enqueue(int pixel);
    void fillInternalHoles();
    QTimer m_timer;
    Snapshot m_before;
    QSize m_size;
    Operation m_operation;
    Stage m_stage = Scan;
    bool m_global = false, m_wand = false, m_fillHoles = false;
    QImage m_image, m_mask;
    QRgb m_seed = 0;
    double m_limit = 0;
    QByteArray m_flags;
    std::deque<int> m_pending;
    std::vector<int> m_seedPixels;
    int m_cursor = 0, m_run = -1, m_region = 0, m_span = 0, m_row = 0;
    QMap<int, QVector<Span>> m_candidate, m_target, m_occupied;
    QVector<Span> m_result;
};
// 自动一键分区：按魔棒容差扫描全图连通域，过滤小面积，再填充区域内部的小封闭孔。
class AutoSegmentJob : public QObject {
public:
    AutoSegmentJob(const QImage& image, const QByteArray& blocked, int tolerance, int minAreaPct, int holePct, QObject* parent = nullptr);
    void start();
    void cancel();
    std::function<void(const QVector<QVector<Span>>&)> completed;
    std::function<void(const QString&)> failed;
private:
    enum Stage { Flood, Holes, Build };
    void step();
    bool floodStep(int budgetMs);
    void holeStep();
    void buildSpans();
    bool matches(int pixel) const;
    QTimer m_timer;
    QSize m_size;
    QImage m_image;
    QRgb m_seed = 0;
    double m_limit = 0;
    QVector<quint32> m_labels;
    QByteArray m_visited;
    QByteArray m_blocked;
    QVector<int> m_stack, m_component, m_queue;
    int m_cursor = 0;
    quint32 m_nextId = 1;
    int m_minArea = 0, m_holePct = 0;
    Stage m_stage = Flood;
    struct Blob { quint32 id; int area; int minX, minY, maxX, maxY; };
    QVector<Blob> m_blobs;
    int m_blobIndex = 0, m_spanRow = 0;
    QVector<quint8> m_reach;
    QVector<QVector<Span>> m_result;
};

}
#endif
