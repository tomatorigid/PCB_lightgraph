#include "boardimportdialog.h"
#include "applang.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
constexpr double kFreeFabLimitMm = 100.0;
constexpr double kBankCardWidthMm = 85.60;
constexpr double kBankCardHeightMm = 54.00;
constexpr double kBankCardCornerMm = 3.18;

// 把 DXF / SVG 矢量板框的物理宽高按同一比例放入 [5,500] mm，避免宽高各自钳制造成板形拉伸。
// 极端长宽比（>100:1）无法同时满足两端限制时，保持比例优先：长边允许超过 500mm，
// 由调用方 setValue 前的范围决定最终上限（宁可超出，也不要为凑上限把板形拉错）。
static QSizeF fitVectorOutlineDimensionsPreservingAspect(double w, double h)
{
    w = qMax(1e-6, w);
    h = qMax(1e-6, h);
    double s = 1.0;
    const double mx = qMax(w, h);
    if (mx > 500.0) s = 500.0 / mx;
    const double mn = qMin(w, h) * s;
    if (mn < 5.0) {
        // 短边抬到 5mm：长边随之等比放大，可能超过 500mm。
        s = 5.0 / qMin(w, h);
    }
    return QSizeF(w * s, h * s);
}

// 在真正解码前按像素上限等比缩小，避免 3000 万像素等大图先整幅解码再裁剪造成内存峰值。
static QImage readImageWithPixelLimit(QImageReader &reader, qint64 maxPixels)
{
    const QSize src = reader.size();
    if (maxPixels > 0 && src.isValid() && !src.isEmpty()
        && qint64(src.width()) * qint64(src.height()) > maxPixels) {
        const double s = std::sqrt(double(maxPixels) / double(qint64(src.width()) * qint64(src.height())));
        QSize target(qMax(1, int(std::floor(src.width() * s))), qMax(1, int(std::floor(src.height() * s))));
        while (qint64(target.width()) * qint64(target.height()) > maxPixels)
            target.setWidth(qMax(1, target.width() - 1));
        reader.setScaledSize(target);
    }
    return reader.read();
}

// 严格约束裁剪变换：确保图片矩形 100% 覆盖板框蒙版外接矩形，杜绝边框包含“虚无”
void clampCropTransform(const QSize& imgSize, double boardW, double boardH,
                        double& zoom, QPointF& panNorm)
{
    zoom = qBound(1.0, zoom, 8.0);
    if (imgSize.width() <= 0 || imgSize.height() <= 0 || boardW <= 1e-4 || boardH <= 1e-4) {
        panNorm = QPointF(0.0, 0.0);
        return;
    }
    const double imgAspect = double(imgSize.width()) / double(imgSize.height());
    const double maskAspect = boardW / boardH;
    const double baseW = (imgAspect > maskAspect) ? (imgAspect / maskAspect) : 1.0;
    const double baseH = (imgAspect > maskAspect) ? 1.0 : (maskAspect / imgAspect);
    const double dwNorm = baseW * zoom;
    const double dhNorm = baseH * zoom;
    const double maxPanX = qMax(0.0, (dwNorm - 1.0) * 0.5);
    const double maxPanY = qMax(0.0, (dhNorm - 1.0) * 0.5);
    panNorm.setX(qBound(-maxPanX, panNorm.x(), maxPanX));
    panNorm.setY(qBound(-maxPanY, panNorm.y(), maxPanY));
}

bool imageHasAnyTransparentPixel(const QImage& img)
{
    if (img.isNull() || !img.hasAlphaChannel()) return false;
    const QImage argb = (img.format() == QImage::Format_ARGB32) ? img : img.convertToFormat(QImage::Format_ARGB32);
    const int w = argb.width();
    const int h = argb.height();
    for (int y = 0; y < h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(argb.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(row[x]) < 250) return true;
        }
    }
    return false;
}

QString extractValidDroppedVectorOutlinePath(const QMimeData* mime)
{
    if (!mime || !mime->hasUrls()) return QString();
    const QList<QUrl> urls = mime->urls();
    if (urls.size() != 1 || !urls.first().isLocalFile()) return QString();
    const QString path = urls.first().toLocalFile();
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.size() <= 0) return QString();
    const QString ext = fi.suffix().toLower();
    if (ext == QStringLiteral("dxf") || ext == QStringLiteral("svg")) {
        return fi.absoluteFilePath();
    }
    return QString();
}

QString extractValidDroppedImagePath(const QMimeData* mime)
{
    if (!mime || !mime->hasUrls()) return QString();
    const QList<QUrl> urls = mime->urls();
    if (urls.size() != 1 || !urls.first().isLocalFile()) return QString();
    const QString path = urls.first().toLocalFile();
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.size() <= 0) return QString();
    if (fi.suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
        return QString();
    }
    if (!QImageReader::imageFormat(path).isEmpty()) {
        QImageReader reader(path);
        if (reader.canRead()) return fi.absoluteFilePath();
    }
    return QString();
}

void setButtonAccent(QPushButton* btn, bool accent)
{
    if (!btn) return;
    if (btn->property("accent").toBool() == accent) return;
    btn->setProperty("accent", accent);
    if (btn->style()) {
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    }
    btn->update();
}
} // namespace

// ============================================================================
// 交互式裁剪蒙版画布：实时展示图片 + 外部暗色半透明蒙版 + 板框轮廓 + 多孤岛点击选主体 + 拖拽缩放
// ============================================================================
class CropMaskCanvas : public QWidget {
public:
    explicit CropMaskCanvas(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setMinimumSize(420, 380);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
        setAcceptDrops(true);
        setCursor(Qt::OpenHandCursor);
    }

    std::function<void(const QString&)> onImageFileDropped;
    std::function<void(const QString&)> onVectorOutlineDropped;

    void setDisplayData(const QImage& img,
                        double boardW,
                        double boardH,
                        double cornerMm,
                        const QVector<QPointF>& customPolyNorm,
                        bool mirrorPolyX,
                        double zoom,
                        const QPointF& panNorm,
                        const QString& badgeText,
                        const QVector<BoardShape::AlphaIsland>& candidateIslands = {},
                        int selectedIslandIdx = -1,
                        bool allowUnderCover = false,
                        const QImage& invalidOverlay = QImage(),
                        bool isBackSide = false)
    {
        m_image = img;
        m_boardW = qMax(1.0, boardW);
        m_boardH = qMax(1.0, boardH);
        m_cornerMm = qMax(0.0, cornerMm);
        m_customPoly = customPolyNorm;
        m_mirrorPolyX = mirrorPolyX;
        m_allowUnderCover = allowUnderCover;
        m_zoom = m_allowUnderCover ? qBound(0.15, zoom, 8.0) : qBound(1.0, zoom, 8.0);
        m_panNorm = panNorm;
        if (!m_allowUnderCover && !m_image.isNull()) {
            clampCropTransform(m_image.size(), m_boardW, m_boardH, m_zoom, m_panNorm);
        }
        m_badgeText = badgeText;
        m_candidateIslands = candidateIslands;
        m_selectedIslandIdx = selectedIslandIdx;
        m_invalidOverlay = invalidOverlay;
        m_isBackSide = isBackSide;
        setCursor(m_image.isNull() ? Qt::ArrowCursor : Qt::OpenHandCursor);
        update();
    }

    std::function<void(const QPointF& newPanNorm)> onPanChanged;
    std::function<void(double newZoom, const QPointF& clampedPanNorm)> onZoomChanged;
    std::function<void(int islandIndex)> onIslandClicked;
    std::function<void()> onEmptyBrowseClicked;

protected:
    QRectF computeMaskRect() const
    {
        const qreal padX = 28.0;
        const qreal padTop = 34.0;
        const qreal padBot = 24.0;
        const qreal availW = qMax<qreal>(40.0, width() - 2.0 * padX);
        const qreal availH = qMax<qreal>(40.0, height() - padTop - padBot);
        const qreal aspect = m_boardW / m_boardH;
        qreal mw = availW;
        qreal mh = mw / aspect;
        if (mh > availH) {
            mh = availH;
            mw = mh * aspect;
        }
        const qreal mx = (width() - mw) * 0.5;
        const qreal my = padTop + (availH - mh) * 0.5;
        return QRectF(mx, my, mw, mh);
    }

    QPainterPath buildMaskPath(const QRectF& mr) const
    {
        QPainterPath path;
        if (m_customPoly.size() >= 3) {
            QPolygonF poly;
            poly.reserve(m_customPoly.size());
            for (const QPointF& p : m_customPoly) {
                const qreal nx = m_mirrorPolyX ? (1.0 - p.x()) : p.x();
                poly.append(QPointF(mr.left() + nx * mr.width(), mr.top() + p.y() * mr.height()));
            }
            path.addPolygon(poly);
            path.closeSubpath();
            return path;
        }
        const qreal shortMm = qMin(m_boardW, m_boardH);
        const qreal rRatio = qBound(0.0, m_cornerMm / qMax(1e-4, shortMm), 0.5);
        const qreal rPx = rRatio * qMin(mr.width(), mr.height());
        if (rPx > 0.5) {
            path.addRoundedRect(mr, rPx, rPx);
        } else {
            path.addRect(mr);
        }
        return path;
    }

    QRectF computeImageDrawRect(const QRectF& mr) const
    {
        if (m_image.isNull() || m_image.width() <= 0 || m_image.height() <= 0) return QRectF();
        const qreal imgAspect = qreal(m_image.width()) / qreal(m_image.height());
        const qreal maskAspect = mr.width() / mr.height();
        qreal baseW = mr.width();
        qreal baseH = mr.height();
        if (imgAspect > maskAspect) {
            baseH = mr.height();
            baseW = baseH * imgAspect;
        } else {
            baseW = mr.width();
            baseH = baseW / imgAspect;
        }
        const qreal dw = baseW * m_zoom;
        const qreal dh = baseH * m_zoom;
        const qreal cx = mr.center().x() + m_panNorm.x() * mr.width();
        const qreal cy = mr.center().y() + m_panNorm.y() * mr.height();
        return QRectF(cx - dw * 0.5, cy - dh * 0.5, dw, dh);
    }

    QPainterPath buildIslandCanvasPath(const BoardShape::AlphaIsland& isl, const QRectF& imgRect) const
    {
        QPainterPath path;
        if (isl.outlineInImageNorm.size() < 3 || imgRect.isEmpty()) return path;
        QPolygonF poly;
        poly.reserve(isl.outlineInImageNorm.size());
        for (const QPointF& p : isl.outlineInImageNorm) {
            poly.append(QPointF(imgRect.left() + p.x() * imgRect.width(),
                                imgRect.top()  + p.y() * imgRect.height()));
        }
        path.addPolygon(poly);
        path.closeSubpath();
        return path;
    }

    int hitTestCandidateIsland(const QPointF& pos) const
    {
        if (m_candidateIslands.size() < 2 || m_image.isNull()) return -1;
        const QRectF mr = computeMaskRect();
        const QRectF imgRect = computeImageDrawRect(mr);
        // 优先命中未选中的孤岛，方便点击切换；其次命中已选中孤岛
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < m_candidateIslands.size(); ++i) {
                if (pass == 0 && i == m_selectedIslandIdx) continue;
                if (pass == 1 && i != m_selectedIslandIdx) continue;
                const QPainterPath p = buildIslandCanvasPath(m_candidateIslands[i], imgRect);
                if (p.contains(pos)) return i;
            }
        }
        return -1;
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        p.fillRect(rect(), QColor(24, 24, 24));
        const QRectF mr = computeMaskRect();
        const QPainterPath maskPath = buildMaskPath(mr);

        // 棋盘格底纹（覆盖整张图区域与蒙版内，方便直观分辨透明 PNG 背景）
        p.save();
        p.setClipPath(maskPath);
        const int tile = 12;
        for (int y = int(mr.top()) - tile; y < int(mr.bottom()) + tile; y += tile) {
            for (int x = int(mr.left()) - tile; x < int(mr.right()) + tile; x += tile) {
                const bool alt = (((x - int(mr.left())) / tile) + ((y - int(mr.top())) / tile)) & 1;
                p.fillRect(QRect(x, y, tile, tile), alt ? QColor(36, 36, 36) : QColor(46, 46, 46));
            }
        }
        p.restore();

        QRectF imgRect;
        m_emptyBrowseRect = QRectF();
        if (!m_image.isNull()) {
            imgRect = computeImageDrawRect(mr);
            p.drawImage(imgRect, m_image);

            // 若边框内检测到透明或空白像素，直接在蒙版内叠加半透明红色警示高亮
            if (!m_invalidOverlay.isNull()) {
                p.save();
                p.setClipPath(maskPath);
                p.drawImage(mr, m_invalidOverlay);
                p.restore();
            }
        }

        // 外部半透明暗色蒙版（透明 PNG 多孤岛模式下适当调低不透明度，方便看清并点击外部候选孤岛）
        QPainterPath scrim;
        scrim.setFillRule(Qt::OddEvenFill);
        scrim.addRect(rect());
        scrim.addPath(maskPath);
        const int scrimAlpha = (m_candidateIslands.size() >= 2) ? 145 : 185;
        p.fillPath(scrim, QColor(14, 14, 14, scrimAlpha));

        // 若有多个孤岛，绘制未选中候选孤岛的虚线轮廓与编号徽章，提示可直接点击选择！
        if (m_candidateIslands.size() >= 2 && !imgRect.isEmpty()) {
            QFont bf = font();
            bf.setPixelSize(11);
            bf.setBold(true);
            p.setFont(bf);
            for (int i = 0; i < m_candidateIslands.size(); ++i) {
                if (i == m_selectedIslandIdx) continue;
                const QPainterPath ip = buildIslandCanvasPath(m_candidateIslands[i], imgRect);
                const bool hovered = (i == m_hoveredIslandIdx);
                if (hovered) {
                    p.fillPath(ip, QColor(92, 200, 255, 42));
                }
                p.setPen(QPen(hovered ? QColor(120, 222, 255, 245) : QColor(92, 196, 255, 185),
                              hovered ? 2.0 : 1.4, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawPath(ip);

                const QPointF center = ip.boundingRect().center();
                const QString tag = QStringLiteral("#%1").arg(i + 1);
                const QRectF pill(center.x() - 14.0, center.y() - 10.0, 28.0, 20.0);
                p.setPen(QPen(QColor(92, 196, 255, 220), 1.0));
                p.setBrush(hovered ? QColor(36, 92, 128, 235) : QColor(28, 36, 44, 215));
                p.drawRoundedRect(pill, 4.0, 4.0);
                p.setPen(QColor(232, 246, 255));
                p.drawText(pill, Qt::AlignCenter, tag);
            }
        }

        // 蒙版内轻微三分构图参考线
        if (!m_image.isNull()) {
            p.save();
            p.setClipPath(maskPath);
            p.setPen(QPen(QColor(255, 255, 255, 34), 1.0, Qt::DashLine));
            p.drawLine(QPointF(mr.left() + mr.width() / 3.0, mr.top()), QPointF(mr.left() + mr.width() / 3.0, mr.bottom()));
            p.drawLine(QPointF(mr.left() + mr.width() * 2.0 / 3.0, mr.top()), QPointF(mr.left() + mr.width() * 2.0 / 3.0, mr.bottom()));
            p.drawLine(QPointF(mr.left(), mr.top() + mr.height() / 3.0), QPointF(mr.right(), mr.top() + mr.height() / 3.0));
            p.drawLine(QPointF(mr.left(), mr.top() + mr.height() * 2.0 / 3.0), QPointF(mr.right(), mr.top() + mr.height() * 2.0 / 3.0));
            p.restore();
        }

        // 当前板框轮廓描边（合法时品红，含透明/空白像素时高亮警示红）
        const bool hasInvalid = !m_invalidOverlay.isNull();
        p.setPen(QPen(hasInvalid ? QColor(255, 82, 82, 245) : QColor(235, 90, 215, 240), hasInvalid ? 2.5 : 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(maskPath);

        // 未选图时：绘制在蒙版与暗层之上，确保任何板框比例下“点击浏览”引导卡片都清晰高亮
        if (m_image.isNull()) {
            const qreal cardW = qMin<qreal>(320.0, qMax<qreal>(230.0, width() - 48.0));
            const qreal cardH = 126.0;
            const QRectF cardRect(mr.center().x() - cardW * 0.5, mr.center().y() - cardH * 0.5, cardW, cardH);
            p.setPen(QPen(m_dropHighlight ? QColor(61, 169, 252) : QColor(82, 82, 82), m_dropHighlight ? 2.0 : 1.0, Qt::DashLine));
            p.setBrush(m_dropHighlight ? QColor(42, 50, 62, 245) : QColor(34, 34, 34, 242));
            p.drawRoundedRect(cardRect, 10.0, 10.0);

            QFont tf = font();
            tf.setPixelSize(13);
            tf.setBold(true);
            p.setFont(tf);
            p.setPen(QColor(238, 238, 238));
            const QString title = m_isBackSide
                ? AppLang::tr("尚未选择背面图片", "No Back Image Selected")
                : AppLang::tr("尚未选择正面图片", "No Front Image Selected");
            p.drawText(QRectF(cardRect.left() + 12.0, cardRect.top() + 14.0, cardRect.width() - 24.0, 22.0),
                       Qt::AlignCenter, title);

            QFont sf = font();
            sf.setPixelSize(11);
            p.setFont(sf);
            p.setPen(QColor(180, 180, 180));
            const QString sub = AppLang::tr("点击右侧「浏览...」或直接将图片拖入此处",
                                            "Click 'Browse...' on the right or drag an image here");
            p.drawText(QRectF(cardRect.left() + 12.0, cardRect.top() + 40.0, cardRect.width() - 24.0, 20.0),
                       Qt::AlignCenter, sub);

            const qreal btnW = 166.0;
            const qreal btnH = 34.0;
            m_emptyBrowseRect = QRectF(cardRect.center().x() - btnW * 0.5, cardRect.bottom() - btnH - 16.0, btnW, btnH);
            p.setPen(Qt::NoPen);
            p.setBrush(m_hoverEmptyBrowse ? QColor(115, 214, 255) : QColor(76, 194, 255));
            p.drawRoundedRect(m_emptyBrowseRect, 6.0, 6.0);
            QFont bf = font();
            bf.setPixelSize(13);
            bf.setBold(true);
            p.setFont(bf);
            p.setPen(QColor(15, 20, 26));
            p.drawText(m_emptyBrowseRect, Qt::AlignCenter, AppLang::tr("点击浏览选择图片...", "Browse Image..."));
        }

        // 顶部尺寸与形状角标
        if (!m_badgeText.isEmpty()) {
            QFont f = font();
            f.setPixelSize(12);
            p.setFont(f);
            const QFontMetrics fm(f);
            const int bw = fm.horizontalAdvance(m_badgeText) + 18;
            const int bh = 22;
            const QRectF pill((width() - bw) * 0.5, 6.0, bw, bh);
            p.setPen(QPen(QColor(72, 72, 72), 1.0));
            p.setBrush(QColor(34, 34, 34, 230));
            p.drawRoundedRect(pill, 4.0, 4.0);
            p.setPen(QColor(232, 232, 232));
            p.drawText(pill, Qt::AlignCenter, m_badgeText);
        }

        p.setPen(QPen(m_dropHighlight ? QColor(61, 169, 252) : QColor(58, 58, 58), m_dropHighlight ? 2.5 : 1.0, m_dropHighlight ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

    void dragEnterEvent(QDragEnterEvent* ev) override
    {
        if (!extractValidDroppedImagePath(ev->mimeData()).isEmpty()
            || !extractValidDroppedVectorOutlinePath(ev->mimeData()).isEmpty()) {
            m_dropHighlight = true;
            update();
            ev->acceptProposedAction();
        } else {
            m_dropHighlight = false;
            update();
            ev->ignore();
        }
    }

    void dragMoveEvent(QDragMoveEvent* ev) override
    {
        if (!extractValidDroppedImagePath(ev->mimeData()).isEmpty()
            || !extractValidDroppedVectorOutlinePath(ev->mimeData()).isEmpty()) {
            ev->acceptProposedAction();
        } else {
            ev->ignore();
        }
    }

    void dragLeaveEvent(QDragLeaveEvent* ev) override
    {
        m_dropHighlight = false;
        update();
        ev->accept();
    }

    void dropEvent(QDropEvent* ev) override
    {
        m_dropHighlight = false;
        update();
        const QString vecPath = extractValidDroppedVectorOutlinePath(ev->mimeData());
        if (!vecPath.isEmpty()) {
            ev->acceptProposedAction();
            if (onVectorOutlineDropped) {
                onVectorOutlineDropped(vecPath);
            }
            return;
        }
        const QString path = extractValidDroppedImagePath(ev->mimeData());
        if (path.isEmpty()) {
            ev->ignore();
            return;
        }
        ev->acceptProposedAction();
        if (onImageFileDropped) {
            onImageFileDropped(path);
        }
    }

    void mousePressEvent(QMouseEvent* ev) override
    {
        if (ev->button() == Qt::LeftButton && m_image.isNull()) {
            if (m_emptyBrowseRect.contains(ev->position()) && onEmptyBrowseClicked) {
                onEmptyBrowseClicked();
                ev->accept();
                return;
            }
        }
        if (ev->button() == Qt::LeftButton && !m_image.isNull()) {
            m_dragging = true;
            m_movedBeyondClick = false;
            m_pressPos = ev->position();
            m_lastPos = ev->position();
            setCursor(Qt::ClosedHandCursor);
            ev->accept();
            return;
        }
        QWidget::mousePressEvent(ev);
    }

    void mouseMoveEvent(QMouseEvent* ev) override
    {
        if (m_image.isNull()) {
            const bool hover = m_emptyBrowseRect.contains(ev->position());
            if (hover != m_hoverEmptyBrowse) {
                m_hoverEmptyBrowse = hover;
                setCursor(hover ? Qt::PointingHandCursor : Qt::ArrowCursor);
                update();
            }
            QWidget::mouseMoveEvent(ev);
            return;
        }
        if (m_dragging) {
            const QPointF cur = ev->position();
            if (!m_movedBeyondClick && std::hypot(cur.x() - m_pressPos.x(), cur.y() - m_pressPos.y()) >= 5.0) {
                m_movedBeyondClick = true;
            }
            const QRectF mr = computeMaskRect();
            const QPointF delta = cur - m_lastPos;
            m_lastPos = cur;
            if (m_movedBeyondClick && mr.width() > 1.0 && mr.height() > 1.0) {
                m_panNorm.rx() = m_panNorm.x() + delta.x() / mr.width();
                m_panNorm.ry() = m_panNorm.y() + delta.y() / mr.height();
                if (!m_allowUnderCover) {
                    clampCropTransform(m_image.size(), m_boardW, m_boardH, m_zoom, m_panNorm);
                } else {
                    m_panNorm.rx() = qBound(-3.5, m_panNorm.x(), 3.5);
                    m_panNorm.ry() = qBound(-3.5, m_panNorm.y(), 3.5);
                }
                if (onPanChanged) onPanChanged(m_panNorm);
                update();
            }
            ev->accept();
            return;
        }
        if (m_candidateIslands.size() >= 2) {
            const int hit = hitTestCandidateIsland(ev->position());
            if (hit != m_hoveredIslandIdx) {
                m_hoveredIslandIdx = hit;
                setCursor((hit >= 0 && (m_allowUnderCover || hit != m_selectedIslandIdx)) ? Qt::PointingHandCursor : Qt::OpenHandCursor);
                update();
            }
        }
        QWidget::mouseMoveEvent(ev);
    }

    void mouseReleaseEvent(QMouseEvent* ev) override
    {
        if (ev->button() == Qt::LeftButton && m_dragging) {
            m_dragging = false;
            const bool wasClick = !m_movedBeyondClick;
            setCursor(Qt::OpenHandCursor);
            if (wasClick && m_candidateIslands.size() >= 2) {
                const int hit = hitTestCandidateIsland(ev->position());
                if (hit >= 0 && (m_allowUnderCover || hit != m_selectedIslandIdx) && onIslandClicked) {
                    onIslandClicked(hit);
                }
            }
            ev->accept();
            return;
        }
        QWidget::mouseReleaseEvent(ev);
    }

    void wheelEvent(QWheelEvent* ev) override
    {
        if (!m_image.isNull() && ev->angleDelta().y() != 0) {
            const double factor = (ev->angleDelta().y() > 0) ? 1.08 : (1.0 / 1.08);
            if (!m_allowUnderCover) {
                m_zoom = qBound(1.0, m_zoom * factor, 8.0);
                clampCropTransform(m_image.size(), m_boardW, m_boardH, m_zoom, m_panNorm);
            } else {
                m_zoom = qBound(0.15, m_zoom * factor, 8.0);
            }
            if (onZoomChanged) onZoomChanged(m_zoom, m_panNorm);
            update();
            ev->accept();
            return;
        }
        QWidget::wheelEvent(ev);
    }

private:
    QImage m_image;
    QImage m_invalidOverlay;
    double m_boardW = 100.0;
    double m_boardH = 100.0;
    double m_cornerMm = 0.0;
    QVector<QPointF> m_customPoly;
    bool m_mirrorPolyX = false;
    bool m_allowUnderCover = false;
    bool m_isBackSide = false;
    double m_zoom = 1.0;
    QPointF m_panNorm{0.0, 0.0};
    QString m_badgeText;
    QVector<BoardShape::AlphaIsland> m_candidateIslands;
    int m_selectedIslandIdx = -1;
    int m_hoveredIslandIdx = -1;
    QRectF m_emptyBrowseRect;
    bool m_hoverEmptyBrowse = false;
    bool m_dropHighlight = false;
    bool m_dragging = false;
    bool m_movedBeyondClick = false;
    QPointF m_pressPos;
    QPointF m_lastPos;
};

// ============================================================================
// BoardImportDialog
// ============================================================================
BoardImportDialog::BoardImportDialog(const InitialState& init, QWidget* parent)
    : QDialog(parent)
    , m_init(init)
{
    setObjectName(QStringLiteral("boardImportDialog"));
    setWindowTitle(AppLang::tr("导入图纸与板框尺寸裁剪", "Import Artwork & Board Mask Crop"));
    setModal(true);
    setAcceptDrops(true);
    resize(1040, 740);
    setMinimumSize(860, 600);

    auto* outerLay = new QVBoxLayout(this);
    outerLay->setContentsMargins(14, 14, 14, 14);
    outerLay->setSpacing(10);

    auto* mainSplit = new QHBoxLayout;
    mainSplit->setSpacing(14);

    // -------------------- 左侧：实时可视化裁剪蒙版画布 --------------------
    auto* leftCol = new QVBoxLayout;
    leftCol->setSpacing(8);

    m_sideTabBar = new QWidget(this);
    auto* tabLay = new QHBoxLayout(m_sideTabBar);
    tabLay->setContentsMargins(0, 0, 0, 0);
    tabLay->setSpacing(6);
    m_btnTabFront = new QPushButton(AppLang::tr("正面裁剪预览（基准面）", "Front Mask Crop (Master)"), m_sideTabBar);
    m_btnTabFront->setCheckable(true);
    m_btnTabFront->setChecked(true);
    m_btnTabBack = new QPushButton(AppLang::tr("背面裁剪预览（匹配正面比例）", "Back Mask Crop (Matches Front)"), m_sideTabBar);
    m_btnTabBack->setCheckable(true);
    tabLay->addWidget(m_btnTabFront);
    tabLay->addWidget(m_btnTabBack);
    tabLay->addStretch();
    leftCol->addWidget(m_sideTabBar);

    m_canvas = new CropMaskCanvas(this);
    m_canvas->onImageFileDropped = [this](const QString& path) {
        if (m_activeSide == 1 && m_radioDouble && m_radioDouble->isChecked()) {
            setBackImagePath(path);
        } else {
            setFrontImagePath(path);
        }
    };
    m_canvas->onVectorOutlineDropped = [this](const QString& vecPath) {
        QString err;
        if (!loadDxfOutlinePath(vecPath, &err)) {
            QMessageBox::warning(this, AppLang::tr("板框轮廓解析失败", "Outline Parse Failed"), err);
        }
    };
    leftCol->addWidget(m_canvas, 1);

    auto* canvasCtrl = new QHBoxLayout;
    canvasCtrl->setSpacing(8);
    canvasCtrl->addWidget(new QLabel(AppLang::tr("图片缩放:", "Zoom:"), this));
    m_zoomSlider = new QSlider(Qt::Horizontal, this);
    m_zoomSlider->setRange(100, 600);
    m_zoomSlider->setValue(100);
    canvasCtrl->addWidget(m_zoomSlider, 1);
    m_zoomValLabel = new QLabel(QStringLiteral("100%"), this);
    m_zoomValLabel->setMinimumWidth(44);
    canvasCtrl->addWidget(m_zoomValLabel);

    m_btnFitCover = new QPushButton(AppLang::tr("重置满框 (100%)", "Reset Fill (100%)"), this);
    canvasCtrl->addWidget(m_btnFitCover);
    leftCol->addLayout(canvasCtrl);

    auto* dragHint = new QLabel(
        AppLang::tr("提示：左键拖拽移动图片、滚轮缩放（自动锁定不超出图边，确保边框内无空白/透明）；透明 PNG 若含多个孤岛，可左键单击青色虚线轮廓切换主体。",
                    "Tip: Left-drag to pan, scroll to zoom (locked inside image bounds so no void/transparent pixels enter the frame); click cyan dashed contours to pick islands."),
        this);
    dragHint->setStyleSheet(QStringLiteral("QLabel { color: #9c9c9c; font-size: 11px; }"));
    dragHint->setWordWrap(true);
    leftCol->addWidget(dragHint);

    mainSplit->addLayout(leftCol, 3);

    // -------------------- 右侧：导入参数与尺寸/形状控制面板 --------------------
    auto* rightScroll = new QScrollArea(this);
    rightScroll->setWidgetResizable(true);
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setMinimumWidth(385);
    rightScroll->setMaximumWidth(435);

    auto* rightContent = new QWidget(rightScroll);
    auto* rightLay = new QVBoxLayout(rightContent);
    rightLay->setContentsMargins(2, 0, 6, 0);
    rightLay->setSpacing(9);

    // 1. 类型与工艺
    auto* modeGroup = new QGroupBox(AppLang::tr("1. 艺术画与丝印工艺", "1. Artwork & Silkscreen Mode"), rightContent);
    auto* modeLay = new QVBoxLayout(modeGroup);
    modeLay->setSpacing(6);

    auto* artRow = new QHBoxLayout;
    auto* artBtnGrp = new QButtonGroup(this);
    m_radioBacklit = new QRadioButton(AppLang::tr("透光艺术画", "Backlit Art"), modeGroup);
    m_radioDouble  = new QRadioButton(AppLang::tr("双面艺术画", "Double-Sided Art"), modeGroup);
    artBtnGrp->addButton(m_radioBacklit);
    artBtnGrp->addButton(m_radioDouble);
    m_radioDouble->setChecked(m_init.isDoubleSided && !m_init.starterLocked);
    m_radioBacklit->setChecked(!m_radioDouble->isChecked());
    artRow->addWidget(m_radioBacklit);
    artRow->addWidget(m_radioDouble);
    artRow->addStretch();
    modeLay->addLayout(artRow);

    auto* silkRow = new QHBoxLayout;
    auto* silkBtnGrp = new QButtonGroup(this);
    m_radioNormalSilk = new QRadioButton(AppLang::tr("普通丝印", "Normal Silk"), modeGroup);
    m_radioColorSilk  = new QRadioButton(AppLang::tr("彩色丝印（原图+沉金）", "Color Silk (Original+ENIG)"), modeGroup);
    silkBtnGrp->addButton(m_radioNormalSilk);
    silkBtnGrp->addButton(m_radioColorSilk);
    m_radioColorSilk->setChecked(m_init.isColorSilk && !m_init.starterLocked);
    m_radioNormalSilk->setChecked(!m_radioColorSilk->isChecked());
    silkRow->addWidget(m_radioNormalSilk);
    silkRow->addWidget(m_radioColorSilk);
    silkRow->addStretch();
    modeLay->addLayout(silkRow);

    if (m_init.starterLocked) {
        m_radioDouble->setEnabled(false);
        m_radioColorSilk->setEnabled(false);
        auto* lockHint = new QLabel(
            AppLang::tr("首次新手教程已锁定「透光艺术画 + 普通丝印」，完成或跳过后即可解锁。",
                        "First-run tutorial locks mode to Backlit + Normal Silkscreen until completed or skipped."),
            modeGroup);
        lockHint->setWordWrap(true);
        lockHint->setStyleSheet(QStringLiteral("QLabel { color: #e2c67d; font-size: 11px; }"));
        modeLay->addWidget(lockHint);
    }
    rightLay->addWidget(modeGroup);

    // 2. 图片文件
    auto* fileGroup = new QGroupBox(AppLang::tr("2. 选择图片（以正面为匹配标准）", "2. Source Images (Matched to Front)"), rightContent);
    auto* fileLay = new QVBoxLayout(fileGroup);
    fileLay->setSpacing(6);

    auto* frontRow = new QHBoxLayout;
    m_frontEdit = new QLineEdit(fileGroup);
    m_frontEdit->setPlaceholderText(AppLang::tr("请点击右侧「浏览...」选择正面图片...", "Click 'Browse...' on the right to choose Front image..."));
    m_btnFrontBrowse = new QPushButton(AppLang::tr("浏览...", "Browse..."), fileGroup);
    m_btnFrontBrowse->setObjectName(QStringLiteral("btnFrontBrowse"));
    m_btnFrontBrowse->setCursor(Qt::PointingHandCursor);
    m_btnFrontBrowse->setToolTip(AppLang::tr("点击浏览并选择正面原图（支持透明 PNG 自动抠边框）", "Browse and choose Front artwork"));
    frontRow->addWidget(new QLabel(AppLang::tr("正面:", "Front:"), fileGroup));
    frontRow->addWidget(m_frontEdit, 1);
    frontRow->addWidget(m_btnFrontBrowse);
    fileLay->addLayout(frontRow);

    m_frontInfo = new QLabel(fileGroup);
    m_frontInfo->setWordWrap(true);
    m_frontInfo->setStyleSheet(QStringLiteral("QLabel { color: #a0a0a0; font-size: 11px; }"));
    fileLay->addWidget(m_frontInfo);

    m_backRowWidget = new QWidget(fileGroup);
    auto* backCol = new QVBoxLayout(m_backRowWidget);
    backCol->setContentsMargins(0, 2, 0, 0);
    backCol->setSpacing(4);
    auto* backRow = new QHBoxLayout;
    m_backEdit = new QLineEdit(m_backRowWidget);
    m_backEdit->setPlaceholderText(AppLang::tr("请点击右侧「浏览...」选择背面图片...", "Click 'Browse...' on the right to choose Back image..."));
    m_btnBackBrowse = new QPushButton(AppLang::tr("浏览...", "Browse..."), m_backRowWidget);
    m_btnBackBrowse->setObjectName(QStringLiteral("btnBackBrowse"));
    m_btnBackBrowse->setCursor(Qt::PointingHandCursor);
    m_btnBackBrowse->setToolTip(AppLang::tr("点击浏览并选择背面原图", "Browse and choose Back artwork"));
    backRow->addWidget(new QLabel(AppLang::tr("背面:", "Back:"), m_backRowWidget));
    backRow->addWidget(m_backEdit, 1);
    backRow->addWidget(m_btnBackBrowse);
    backCol->addLayout(backRow);

    m_backInfo = new QLabel(m_backRowWidget);
    m_backInfo->setWordWrap(true);
    m_backInfo->setStyleSheet(QStringLiteral("QLabel { color: #a0a0a0; font-size: 11px; }"));
    backCol->addWidget(m_backInfo);
    fileLay->addWidget(m_backRowWidget);

    // 可选 AI 预处理引导入口（在导入图片环节引导用户选择是否使用 AI 预处理）
    auto* aiRow = new QHBoxLayout;
    aiRow->setContentsMargins(0, 4, 0, 0);
    aiRow->setSpacing(6);
    m_btnAiPreprocess = new QPushButton(AppLang::tr("AI 自动预处理（可选：4色海报 / 网点渐变）...",
                                                    "AI Auto-Preprocess (Optional: 4-Color / Halftone)..."), fileGroup);
    m_btnAiPreprocess->setObjectName(QStringLiteral("btnAiPreprocess"));
    m_btnAiPreprocess->setCursor(Qt::PointingHandCursor);
    m_btnAiPreprocess->setToolTip(AppLang::tr(
        "打开豆包 / Gemini / GPT 预处理助手，按当前板子配色生成提示词，处理完成后可直接导回此处",
        "Open AI Preprocess Assistant (Doubao / Gemini / GPT) with prompts tailored to your current PCB palette"));
    connect(m_btnAiPreprocess, &QPushButton::clicked, this, [this]() {
        const QImage& curImg = m_sides[m_activeSide].rawImage;
        emit aiPreprocessRequested(curImg, m_activeSide);
    });
    // 本版本暂隐藏 AI 预处理按钮入口（保留完整实现代码，后续改为 true 即可一键恢复）
    m_btnAiPreprocess->setVisible(false);
    aiRow->addWidget(m_btnAiPreprocess, 1);
    fileLay->addLayout(aiRow);
    rightLay->addWidget(fileGroup);

    // 3. 板框外形（矩形/圆形/透明PNG抠边/DXF·SVG矢量板框）与预设尺寸
    auto* shapeGroup = new QGroupBox(AppLang::tr("3. 板框边缘形状与预设尺寸", "3. Board Outline & Presets"), rightContent);
    auto* shapeLay = new QVBoxLayout(shapeGroup);
    shapeLay->setSpacing(7);

    auto* shapeGrid = new QGridLayout;
    shapeGrid->setHorizontalSpacing(10);
    shapeGrid->setVerticalSpacing(4);
    auto* shapeBtnGrp = new QButtonGroup(this);
    m_radioShapeRect   = new QRadioButton(AppLang::tr("矩形/圆角", "Rect / Rounded"), shapeGroup);
    m_radioShapeCircle = new QRadioButton(AppLang::tr("圆形/椭圆", "Circle / Oval"), shapeGroup);
    m_radioShapeAlpha  = new QRadioButton(AppLang::tr("透明PNG自动抠边", "Alpha PNG Auto-Outline"), shapeGroup);
    m_radioShapeAlpha->setObjectName(QStringLiteral("radioShapeAlpha"));
    m_radioShapeDxf    = new QRadioButton(AppLang::tr("DXF / SVG 边缘", "DXF / SVG Outline"), shapeGroup);
    shapeBtnGrp->addButton(m_radioShapeRect);
    shapeBtnGrp->addButton(m_radioShapeCircle);
    shapeBtnGrp->addButton(m_radioShapeAlpha);
    shapeBtnGrp->addButton(m_radioShapeDxf);
    m_radioShapeRect->setChecked(true);
    shapeGrid->addWidget(m_radioShapeRect,   0, 0);
    shapeGrid->addWidget(m_radioShapeCircle, 0, 1);
    shapeGrid->addWidget(m_radioShapeAlpha,  1, 0);
    shapeGrid->addWidget(m_radioShapeDxf,    1, 1);
    shapeLay->addLayout(shapeGrid);

    // 透明 PNG 自动抠边专属微调面板（仅选中透明PNG抠边时显示）
    m_alphaPanel = new QWidget(shapeGroup);
    m_alphaPanel->setObjectName(QStringLiteral("alphaOutlinePanel"));
    auto* alphaLay = new QVBoxLayout(m_alphaPanel);
    alphaLay->setContentsMargins(8, 6, 8, 6);
    alphaLay->setSpacing(6);
    m_alphaPanel->setStyleSheet(QStringLiteral(
        "QWidget#alphaOutlinePanel { background: #232323; border: 1px solid #3c3c3c; border-radius: 6px; }"));

    m_alphaStatusLabel = new QLabel(m_alphaPanel);
    m_alphaStatusLabel->setWordWrap(true);
    m_alphaStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: #a8d4b0; font-size: 11px; background: transparent; border: none; }"));
    alphaLay->addWidget(m_alphaStatusLabel);

    auto* islandRow = new QHBoxLayout;
    islandRow->setSpacing(6);
    auto* islandLbl = new QLabel(AppLang::tr("目标主体:", "Subject:"), m_alphaPanel);
    islandLbl->setStyleSheet(QStringLiteral("QLabel { background: transparent; border: none; }"));
    m_comboAlphaIsland = new QComboBox(m_alphaPanel);
    m_comboAlphaIsland->setObjectName(QStringLiteral("comboAlphaIsland"));
    m_comboAlphaIsland->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboAlphaIsland->setMinimumContentsLength(12);
    islandRow->addWidget(islandLbl);
    islandRow->addWidget(m_comboAlphaIsland, 1);
    alphaLay->addLayout(islandRow);

    auto* islandBtnRow = new QHBoxLayout;
    islandBtnRow->setSpacing(6);
    auto* btnShowAllIslands = new QPushButton(AppLang::tr("全图选主体", "Show All Islands"), m_alphaPanel);
    btnShowAllIslands->setObjectName(QStringLiteral("btnShowAllIslands"));
    btnShowAllIslands->setToolTip(AppLang::tr("缩放到完整画布以查看全部孤岛，直接左键单击任意虚线轮廓即可切换目标主体",
                                              "Zoom out to view all islands at once and click any dashed outline to pick your subject"));
    m_btnAlphaFitSubject = new QPushButton(AppLang::tr("贴合选中主体", "Snap to Subject"), m_alphaPanel);
    islandBtnRow->addWidget(btnShowAllIslands, 1);
    islandBtnRow->addWidget(m_btnAlphaFitSubject, 1);
    alphaLay->addLayout(islandBtnRow);

    auto* alphaParamGrid = new QGridLayout;
    alphaParamGrid->setHorizontalSpacing(6);
    alphaParamGrid->setVerticalSpacing(4);
    auto* expLbl = new QLabel(AppLang::tr("轮廓外扩:", "Margin:"), m_alphaPanel);
    expLbl->setStyleSheet(QStringLiteral("QLabel { background: transparent; border: none; }"));
    m_spinAlphaExpandMm = new QDoubleSpinBox(m_alphaPanel);
    m_spinAlphaExpandMm->setObjectName(QStringLiteral("spinAlphaExpandMm"));
    m_spinAlphaExpandMm->setRange(0.0, 10.0);
    m_spinAlphaExpandMm->setDecimals(1);
    m_spinAlphaExpandMm->setSingleStep(0.5);
    m_spinAlphaExpandMm->setSuffix(QStringLiteral(" mm"));
    m_spinAlphaExpandMm->setValue(0.0);
    m_spinAlphaExpandMm->setToolTip(AppLang::tr("0 mm = 严丝合缝贴合非透明像素边缘（推荐，无透明留边）；调大可添加外扩白边",
                                                "0 mm = tight edge hugging opaque pixels (recommended, no transparent margin); increase to add a border"));

    auto* smLbl = new QLabel(AppLang::tr("边缘平滑:", "Smooth:"), m_alphaPanel);
    smLbl->setStyleSheet(QStringLiteral("QLabel { background: transparent; border: none; }"));
    m_sliderAlphaSmooth = new QSlider(Qt::Horizontal, m_alphaPanel);
    m_sliderAlphaSmooth->setRange(0, 10);
    m_sliderAlphaSmooth->setValue(4);
    m_alphaSmoothValLabel = new QLabel(QStringLiteral("4"), m_alphaPanel);
    m_alphaSmoothValLabel->setMinimumWidth(20);
    m_alphaSmoothValLabel->setStyleSheet(QStringLiteral("QLabel { background: transparent; border: none; }"));

    alphaParamGrid->addWidget(expLbl, 0, 0);
    alphaParamGrid->addWidget(m_spinAlphaExpandMm, 0, 1, 1, 2);
    alphaParamGrid->addWidget(smLbl, 1, 0);
    alphaParamGrid->addWidget(m_sliderAlphaSmooth, 1, 1);
    alphaParamGrid->addWidget(m_alphaSmoothValLabel, 1, 2);
    alphaLay->addLayout(alphaParamGrid);

    auto* alphaSrcRow = new QHBoxLayout;
    alphaSrcRow->setSpacing(6);
    m_btnAlphaPickExternal = new QPushButton(AppLang::tr("另选透明PNG仅作边框...", "Pick Other PNG Mask..."), m_alphaPanel);
    m_btnAlphaUseFront = new QPushButton(AppLang::tr("改回用正面图", "Use Front PNG"), m_alphaPanel);
    m_btnAlphaUseFront->hide();
    alphaSrcRow->addWidget(m_btnAlphaPickExternal, 1);
    alphaSrcRow->addWidget(m_btnAlphaUseFront);
    alphaLay->addLayout(alphaSrcRow);

    m_alphaPanel->hide();
    shapeLay->addWidget(m_alphaPanel);

    auto* dxfRow = new QHBoxLayout;
    m_btnLoadDxf = new QPushButton(AppLang::tr("导入 DXF / SVG 轮廓...", "Import DXF / SVG Outline..."), shapeGroup);
    m_dxfInfoLabel = new QLabel(shapeGroup);
    m_dxfInfoLabel->setWordWrap(true);
    m_dxfInfoLabel->setStyleSheet(QStringLiteral("QLabel { color: #a8d4b0; font-size: 11px; }"));
    dxfRow->addWidget(m_btnLoadDxf);
    dxfRow->addWidget(m_dxfInfoLabel, 1);
    shapeLay->addLayout(dxfRow);

    // 快捷预设按钮
    auto* presetGrid = new QGridLayout;
    presetGrid->setSpacing(6);
    m_btnPresetMax100 = new QPushButton(AppLang::tr("100×100mm 内最大等比", "Max Fit in 100×100 mm"), shapeGroup);
    m_btnPresetMax100->setObjectName(QStringLiteral("btnPresetMax100"));
    m_btnPresetBankCard = new QPushButton(AppLang::tr("标准银行卡 (85.6×54mm R3.18)", "Bank Card (85.6×54mm R3.18)"), shapeGroup);
    m_btnPresetBankCard->setObjectName(QStringLiteral("btnPresetBankCard"));
    m_btnPresetBankFlip = new QPushButton(AppLang::tr("横/竖", "Flip"), shapeGroup);
    m_btnPresetBankFlip->setMaximumWidth(56);
    m_btnPresetRound80 = new QPushButton(AppLang::tr("标准圆牌 (Ø80mm)", "Round Badge (Ø80mm)"), shapeGroup);
    m_btnPresetRound80->setObjectName(QStringLiteral("btnPresetRound80"));

    presetGrid->addWidget(m_btnPresetMax100, 0, 0, 1, 2);
    presetGrid->addWidget(m_btnPresetBankCard, 1, 0);
    presetGrid->addWidget(m_btnPresetBankFlip, 1, 1);
    presetGrid->addWidget(m_btnPresetRound80, 2, 0, 1, 2);
    shapeLay->addLayout(presetGrid);

    // 真实物理尺寸 (mm)
    auto* dimGrid = new QGridLayout;
    dimGrid->setHorizontalSpacing(8);
    dimGrid->setVerticalSpacing(6);

    m_spinW = new QDoubleSpinBox(shapeGroup);
    m_spinW->setObjectName(QStringLiteral("spinBoardWidthMm"));
    // 上限放到 2000mm：DXF / SVG 极端长宽比需要长边超出 500 才能保持比例（5mm 短边 × 400:1 = 2000mm）。
    m_spinW->setRange(5.0, 2000.0);
    m_spinW->setDecimals(2);
    m_spinW->setSingleStep(1.0);
    m_spinW->setSuffix(QStringLiteral(" mm"));
    m_spinW->setValue(100.0);

    m_spinH = new QDoubleSpinBox(shapeGroup);
    m_spinH->setObjectName(QStringLiteral("spinBoardHeightMm"));
    m_spinH->setRange(5.0, 2000.0);
    m_spinH->setDecimals(2);
    m_spinH->setSingleStep(1.0);
    m_spinH->setSuffix(QStringLiteral(" mm"));
    m_spinH->setValue(100.0);

    m_chkLockAspect = new QCheckBox(AppLang::tr("锁定长宽比", "Lock Ratio"), shapeGroup);
    m_chkLockAspect->setChecked(true);

    m_cornerMmLabel = new QLabel(AppLang::tr("圆角半径:", "Corner R:"), shapeGroup);
    m_spinCornerMm = new QDoubleSpinBox(shapeGroup);
    m_spinCornerMm->setObjectName(QStringLiteral("spinCornerMm"));
    m_spinCornerMm->setRange(0.0, 250.0);
    m_spinCornerMm->setDecimals(2);
    m_spinCornerMm->setSingleStep(0.5);
    m_spinCornerMm->setSuffix(QStringLiteral(" mm"));
    m_spinCornerMm->setValue(0.0);

    dimGrid->addWidget(new QLabel(AppLang::tr("板宽 (mm):", "Width (mm):"), shapeGroup), 0, 0);
    dimGrid->addWidget(m_spinW, 0, 1);
    dimGrid->addWidget(m_chkLockAspect, 0, 2);
    dimGrid->addWidget(new QLabel(AppLang::tr("板高 (mm):", "Height (mm):"), shapeGroup), 1, 0);
    dimGrid->addWidget(m_spinH, 1, 1);
    dimGrid->addWidget(m_cornerMmLabel, 2, 0);
    dimGrid->addWidget(m_spinCornerMm, 2, 1);
    shapeLay->addLayout(dimGrid);

    m_outputSummaryLabel = new QLabel(shapeGroup);
    m_outputSummaryLabel->setWordWrap(true);
    m_outputSummaryLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #c8c8c8; background: #232323; border: 1px solid #3a3a3a; border-radius: 5px; padding: 6px 8px; font-size: 11px; }"));
    shapeLay->addWidget(m_outputSummaryLabel);

    rightLay->addWidget(shapeGroup);
    rightLay->addStretch();

    rightScroll->setWidget(rightContent);
    mainSplit->addWidget(rightScroll, 0);
    outerLay->addLayout(mainSplit, 1);

    // 边框透明/空白像素阻断警示条（发现边框内含透明/虚无区域时置顶显眼提示）
    m_coverageWarnLabel = new QLabel(this);
    m_coverageWarnLabel->setObjectName(QStringLiteral("lblCoverageWarning"));
    m_coverageWarnLabel->setWordWrap(true);
    m_coverageWarnLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #ffb3b3; background: #3a1d1d; border: 1px solid #8a3a3a; border-radius: 5px; padding: 7px 10px; font-size: 12px; font-weight: 600; }"));
    m_coverageWarnLabel->hide();
    outerLay->addWidget(m_coverageWarnLabel);

    // 超过 100×100 mm 免费打样提醒条置于底部固定区，始终醒目可见
    m_freeFabWarnLabel = new QLabel(this);
    m_freeFabWarnLabel->setObjectName(QStringLiteral("lblFreeFabWarning"));
    m_freeFabWarnLabel->setWordWrap(true);
    m_freeFabWarnLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #f0c975; background: #332a18; border: 1px solid #665229; border-radius: 5px; padding: 7px 10px; font-size: 12px; font-weight: 600; }"));
    m_freeFabWarnLabel->hide();
    outerLay->addWidget(m_freeFabWarnLabel);

    // 底部确认/取消按钮
    auto* btnBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_btnOk = btnBox->button(QDialogButtonBox::Ok);
    if (m_btnOk) {
        m_btnOk->setText(AppLang::tr("确定裁剪并导入", "Crop & Import"));
        m_btnOk->setProperty("accent", true);
    }
    if (auto* cancelBtn = btnBox->button(QDialogButtonBox::Cancel)) {
        cancelBtn->setText(AppLang::tr("取消", "Cancel"));
    }
    outerLay->addWidget(btnBox);

    // -------------------- 信号连接 --------------------
    connect(m_btnTabFront, &QPushButton::clicked, this, [this]() {
        m_activeSide = 0;
        m_btnTabFront->setChecked(true);
        m_btnTabBack->setChecked(false);
        syncCanvasState();
    });
    connect(m_btnTabBack, &QPushButton::clicked, this, [this]() {
        m_pickingIslandMode = false;
        m_activeSide = 1;
        m_btnTabFront->setChecked(false);
        m_btnTabBack->setChecked(true);
        syncCanvasState();
    });

    m_canvas->onPanChanged = [this](const QPointF& p) {
        m_sides[m_activeSide].panNorm = p;
        clampSideCrop(m_activeSide);
        syncCanvasState();
    };
    m_canvas->onZoomChanged = [this](double z, const QPointF& p) {
        m_sides[m_activeSide].zoom = z;
        m_sides[m_activeSide].panNorm = p;
        clampSideCrop(m_activeSide);
        syncCanvasState();
    };
    m_canvas->onIslandClicked = [this](int idx) {
        m_pickingIslandMode = false;
        selectAlphaIsland(idx);
    };
    m_canvas->onEmptyBrowseClicked = [this]() {
        if (m_activeSide == 1 && m_radioDouble->isChecked()) {
            if (m_btnBackBrowse) m_btnBackBrowse->click();
        } else {
            if (m_btnFrontBrowse) m_btnFrontBrowse->click();
        }
    };

    connect(m_zoomSlider, &QSlider::valueChanged, this, [this](int val) {
        m_pickingIslandMode = false;
        m_sides[m_activeSide].zoom = qMax(1.0, val / 100.0);
        clampSideCrop(m_activeSide);
        m_zoomValLabel->setText(QStringLiteral("%1%").arg(qRound(m_sides[m_activeSide].zoom * 100.0)));
        syncCanvasState();
    });
    connect(m_btnFitCover, &QPushButton::clicked, this, [this]() {
        m_pickingIslandMode = false;
        m_sides[m_activeSide].zoom = 1.0;
        m_sides[m_activeSide].panNorm = QPointF(0.0, 0.0);
        clampSideCrop(m_activeSide);
        syncCanvasState();
    });

    connect(m_radioBacklit, &QRadioButton::toggled, this, [this](bool) { refreshUiState(); });
    connect(m_radioDouble,  &QRadioButton::toggled, this, [this](bool) { refreshUiState(); });

    connect(m_btnFrontBrowse, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(
            this, AppLang::tr("选择正面图片", "Select Front Image"), "",
            "Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp)");
        if (!f.isEmpty()) setFrontImagePath(f);
    });
    connect(m_btnBackBrowse, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(
            this, AppLang::tr("选择背面图片", "Select Back Image"), "",
            "Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp)");
        if (!f.isEmpty()) setBackImagePath(f);
    });
    connect(m_frontEdit, &QLineEdit::editingFinished, this, [this]() {
        loadSideImage(0, m_frontEdit->text().trimmed());
    });
    connect(m_backEdit, &QLineEdit::editingFinished, this, [this]() {
        loadSideImage(1, m_backEdit->text().trimmed());
    });

    connect(m_radioShapeRect, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        m_pickingIslandMode = false;
        m_shapeMode = ShapeRect;
        if (m_preset == PresetRound80) m_preset = PresetCustom;
        if (m_preset == PresetMax100) applyMax100FromFrontAspect();
        m_sides[0].zoom = 1.0; m_sides[0].panNorm = QPointF(0.0, 0.0);
        refreshUiState();
    });
    connect(m_radioShapeCircle, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        m_pickingIslandMode = false;
        m_shapeMode = ShapeCircle;
        m_updatingDims = true;
        const double d = qMin(m_spinW->value(), m_spinH->value());
        m_spinW->setValue(d);
        m_spinH->setValue(d);
        m_lockedAspect = 1.0;
        m_spinCornerMm->setValue(d * 0.5);
        m_updatingDims = false;
        refreshUiState();
    });
    connect(m_radioShapeAlpha, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        m_pickingIslandMode = false;
        m_shapeMode = ShapeAlpha;
        rebuildAlphaOutline(true, true);
        refreshUiState();
    });
    connect(m_radioShapeDxf, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        m_pickingIslandMode = false;
        m_shapeMode = ShapeDxf;
        if (m_dxfOutlineNorm.size() < 3) {
            m_btnLoadDxf->click();
        } else {
            m_updatingDims = true;
            const QSizeF fitted = fitVectorOutlineDimensionsPreservingAspect(m_dxfOrigWidthMm, m_dxfOrigHeightMm);
            m_spinW->setValue(fitted.width());
            m_spinH->setValue(fitted.height());
            m_lockedAspect = m_dxfOrigWidthMm / qMax(1e-4, m_dxfOrigHeightMm);
            m_chkLockAspect->setChecked(true);
            m_updatingDims = false;
            refreshUiState();
        }
    });

    connect(m_spinAlphaExpandMm, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (m_shapeMode == ShapeAlpha) {
            rebuildAlphaOutline(true, true);
            refreshUiState();
        }
    });
    connect(m_sliderAlphaSmooth, &QSlider::valueChanged, this, [this](int val) {
        m_alphaSmoothValLabel->setText(QString::number(val));
        if (m_shapeMode == ShapeAlpha) {
            rebuildAlphaOutline(true, false);
            refreshUiState();
        }
    });
    connect(m_comboAlphaIsland, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0 && idx < m_alphaResult.islands.size() && idx != m_selectedIslandIndex) {
            selectAlphaIsland(idx);
        }
    });
    connect(m_btnAlphaFitSubject, &QPushButton::clicked, this, [this]() {
        m_pickingIslandMode = false;
        fitFrontToSelectedIsland();
        syncCanvasState();
    });
    connect(btnShowAllIslands, &QPushButton::clicked, this, [this]() {
        // 临时进入全图选主体模式，完整展示全部孤岛供点击选择；选定后自动退出并贴合主体
        const QImage& img = m_sides[0].rawImage;
        if (!img.isNull() && img.height() > 0 && m_spinH->value() > 1e-4) {
            m_pickingIslandMode = true;
            m_activeSide = 0;
            m_btnTabFront->setChecked(true);
            m_btnTabBack->setChecked(false);
            const double imgAspect = double(img.width()) / double(img.height());
            const double maskAspect = m_spinW->value() / m_spinH->value();
            const double containZoom = (imgAspect > maskAspect) ? (maskAspect / imgAspect) : (imgAspect / maskAspect);
            m_sides[0].zoom = qBound(0.20, containZoom * 0.92, 1.0);
            m_sides[0].panNorm = QPointF(0.0, 0.0);
            syncCanvasState();
        }
    });
    connect(m_btnAlphaPickExternal, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(
            this, AppLang::tr("选择带透明通道的 PNG/WebP 边框图", "Select Transparent PNG/WebP Outline Image"), "",
            "Transparent Images (*.png *.webp);;All Images (*.png *.webp *.gif)");
        if (f.isEmpty()) return;
        QString err;
        if (!loadAlphaMaskImagePath(f, &err)) {
            QMessageBox::warning(this, AppLang::tr("透明边框提取失败", "Alpha Outline Failed"), err);
        }
    });
    connect(m_btnAlphaUseFront, &QPushButton::clicked, this, [this]() {
        m_externalAlphaImage = QImage();
        m_externalAlphaPath.clear();
        rebuildAlphaOutline(true, true);
        refreshUiState();
    });

    connect(m_btnLoadDxf, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(
            this, AppLang::tr("选择 DXF / SVG 板框轮廓文件", "Select DXF / SVG Outline File"), "",
            AppLang::tr("矢量板框文件 (*.dxf *.svg);;DXF 文件 (*.dxf);;SVG 文件 (*.svg);;所有文件 (*.*)",
                        "Vector Outline Files (*.dxf *.svg);;DXF Files (*.dxf);;SVG Files (*.svg);;All Files (*.*)"));
        if (f.isEmpty()) {
            if (m_dxfOutlineNorm.size() < 3 && m_radioShapeDxf->isChecked()) {
                m_radioShapeRect->setChecked(true);
            }
            return;
        }
        QString err;
        if (!loadDxfOutlinePath(f, &err)) {
            QMessageBox::warning(this, AppLang::tr("板框轮廓解析失败", "Outline Parse Failed"), err);
            if (m_dxfOutlineNorm.size() < 3) m_radioShapeRect->setChecked(true);
        }
    });

    connect(m_btnPresetMax100, &QPushButton::clicked, this, [this]() { applyPreset(PresetMax100); });
    connect(m_btnPresetBankCard, &QPushButton::clicked, this, [this]() { applyPreset(PresetBankCard, true); });
    connect(m_btnPresetBankFlip, &QPushButton::clicked, this, [this]() {
        m_bankCardPortrait = !m_bankCardPortrait;
        applyPreset(PresetBankCard, true);
    });
    connect(m_btnPresetRound80, &QPushButton::clicked, this, [this]() { applyPreset(PresetRound80); });

    connect(m_spinW, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double w) {
        if (m_updatingDims) return;
        m_preset = PresetCustom;
        m_updatingDims = true;
        if (m_chkLockAspect->isChecked() && m_lockedAspect > 1e-4) {
            m_spinH->setValue(qBound(m_spinH->minimum(), w / m_lockedAspect, m_spinH->maximum()));
        } else {
            m_lockedAspect = w / qMax(1e-4, m_spinH->value());
        }
        const double halfShort = 0.5 * qMin(m_spinW->value(), m_spinH->value());
        m_spinCornerMm->setMaximum(halfShort);
        if (m_shapeMode == ShapeCircle) m_spinCornerMm->setValue(halfShort);
        else if (m_spinCornerMm->value() > halfShort) m_spinCornerMm->setValue(halfShort);
        m_updatingDims = false;
        refreshUiState();
    });
    connect(m_spinH, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double h) {
        if (m_updatingDims) return;
        m_preset = PresetCustom;
        m_updatingDims = true;
        if (m_chkLockAspect->isChecked() && m_lockedAspect > 1e-4) {
            m_spinW->setValue(qBound(m_spinW->minimum(), h * m_lockedAspect, m_spinW->maximum()));
        } else {
            m_lockedAspect = m_spinW->value() / qMax(1e-4, h);
        }
        const double halfShort = 0.5 * qMin(m_spinW->value(), m_spinH->value());
        m_spinCornerMm->setMaximum(halfShort);
        if (m_shapeMode == ShapeCircle) m_spinCornerMm->setValue(halfShort);
        else if (m_spinCornerMm->value() > halfShort) m_spinCornerMm->setValue(halfShort);
        m_updatingDims = false;
        refreshUiState();
    });
    connect(m_chkLockAspect, &QCheckBox::toggled, this, [this](bool on) {
        if (on && m_spinH->value() > 1e-4) {
            m_lockedAspect = m_spinW->value() / m_spinH->value();
        }
    });
    connect(m_spinCornerMm, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (m_updatingDims) return;
        syncCanvasState();
        refreshUiState();
    });

    connect(btnBox, &QDialogButtonBox::accepted, this, &BoardImportDialog::onConfirmImport);
    connect(btnBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // 预填充当前工程的原图/裁剪/板框状态（全程不锁定，正面、背面、尺寸与外形均可随时自由调整）
    auto loadInitialSide = [&](int sideIdx, const QString& path, const QImage& fallbackImg, double zoom, const QPointF& pan) {
        SideCropState& st = m_sides[sideIdx];
        QLineEdit* edit = (sideIdx == 0) ? m_frontEdit : m_backEdit;
        bool loadedFromPath = false;
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            QImageReader reader(path);
            reader.setAutoTransform(true);
            QImage img = readImageWithPixelLimit(reader, m_init.maxImportPixels);
            if (!img.isNull()) {
                st.path = path;
                st.rawImage = img.convertToFormat(QImage::Format_ARGB32);
                st.hasTransparentPixels = imageHasAnyTransparentPixel(st.rawImage);
                if (edit) edit->setText(path);
                loadedFromPath = true;
            }
        }
        if (!loadedFromPath && !fallbackImg.isNull()) {
            st.path.clear();
            st.rawImage = fallbackImg.convertToFormat(QImage::Format_ARGB32);
            st.hasTransparentPixels = imageHasAnyTransparentPixel(st.rawImage);
            if (edit) {
                edit->setPlaceholderText(sideIdx == 0
                    ? AppLang::tr("已载入当前正面图（可点右侧浏览更换或直接裁剪）", "Current Front loaded (browse to replace or pan/zoom)")
                    : AppLang::tr("已载入当前背面图（可点右侧浏览更换或直接裁剪）", "Current Back loaded (browse to replace or pan/zoom)"));
            }
        }
        if (!st.rawImage.isNull()) {
            st.zoom = qBound(1.0, zoom, 6.0);
            st.panNorm = pan;
        }
    };

    if (m_init.hasInitialBoardState) {
        loadInitialSide(0, m_init.initialFrontPath, m_init.fallbackFrontImage,
                        m_init.initialFrontZoom, m_init.initialFrontPanNorm);
        loadInitialSide(1, m_init.initialBackPath, m_init.fallbackBackImage,
                        m_init.initialBackZoom, m_init.initialBackPanNorm);

        const double initW = qBound(5.0, m_init.initialWidthMm > 1e-3 ? m_init.initialWidthMm : 100.0, 2000.0);
        const double initH = qBound(5.0, m_init.initialHeightMm > 1e-3 ? m_init.initialHeightMm : 100.0, 2000.0);
        m_preset = PresetCustom;
        m_updatingDims = true;
        m_spinW->setValue(initW);
        m_spinH->setValue(initH);
        m_lockedAspect = initW / qMax(1e-4, initH);
        m_chkLockAspect->setChecked(true);
        if (m_init.initialCustomOutlineNorm.size() >= 3) {
            m_shapeMode = ShapeDxf;
            m_dxfOutlineNorm = m_init.initialCustomOutlineNorm;
            m_dxfOrigWidthMm = initW;
            m_dxfOrigHeightMm = initH;
            m_dxfPath = m_init.initialDxfPath;
            QSignalBlocker bs(m_radioShapeDxf);
            m_radioShapeDxf->setChecked(true);
            m_dxfInfoLabel->setText(!m_dxfPath.isEmpty()
                ? AppLang::tr("%1（%2×%3 mm，%4 顶点）", "%1 (%2×%3 mm, %4 pts)")
                      .arg(QFileInfo(m_dxfPath).fileName())
                      .arg(initW, 0, 'f', 1).arg(initH, 0, 'f', 1).arg(m_dxfOutlineNorm.size())
                : AppLang::tr("当前异形板框（%1 顶点，可随时重选外形或尺寸）", "Current custom outline (%1 pts, freely editable)")
                      .arg(m_dxfOutlineNorm.size()));
        } else if (m_init.initialCornerRadiusPct >= 50 && std::abs(initW - initH) < 0.25) {
            m_shapeMode = ShapeCircle;
            QSignalBlocker bs(m_radioShapeCircle);
            m_radioShapeCircle->setChecked(true);
            m_spinCornerMm->setMaximum(0.5 * qMin(initW, initH));
            m_spinCornerMm->setValue(0.5 * qMin(initW, initH));
        } else {
            m_shapeMode = ShapeRect;
            QSignalBlocker bs(m_radioShapeRect);
            m_radioShapeRect->setChecked(true);
            const double shortMm = qMin(initW, initH);
            m_spinCornerMm->setMaximum(0.5 * shortMm);
            m_spinCornerMm->setValue(shortMm * qBound(0, m_init.initialCornerRadiusPct, 50) / 100.0);
        }
        m_updatingDims = false;
    }

    if (m_init.initialActiveSide == 1 && m_radioDouble && m_radioDouble->isChecked()) {
        m_activeSide = 1;
        m_btnTabFront->setChecked(false);
        m_btnTabBack->setChecked(true);
    } else {
        m_activeSide = 0;
        m_btnTabFront->setChecked(true);
        m_btnTabBack->setChecked(false);
    }

    refreshUiState();
    if (m_activeSide == 1 && m_btnBackBrowse && m_sides[1].rawImage.isNull()) {
        QTimer::singleShot(0, m_btnBackBrowse, qOverload<>(&QWidget::setFocus));
    } else if (m_btnFrontBrowse && m_sides[0].rawImage.isNull()) {
        QTimer::singleShot(0, m_btnFrontBrowse, qOverload<>(&QWidget::setFocus));
    }
}

BoardImportDialog::~BoardImportDialog() = default;

void BoardImportDialog::setFrontImagePath(const QString& path)
{
    m_frontEdit->setText(path);
    loadSideImage(0, path);
}

void BoardImportDialog::setBackImagePath(const QString& path)
{
    m_backEdit->setText(path);
    if (m_radioDouble && m_radioDouble->isChecked()) {
        m_pickingIslandMode = false;
        m_activeSide = 1;
        if (m_btnTabFront) m_btnTabFront->setChecked(false);
        if (m_btnTabBack) m_btnTabBack->setChecked(true);
    }
    loadSideImage(1, path);
}

void BoardImportDialog::dragEnterEvent(QDragEnterEvent* event)
{
    if (!extractValidDroppedImagePath(event->mimeData()).isEmpty()
        || !extractValidDroppedVectorOutlinePath(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void BoardImportDialog::dragMoveEvent(QDragMoveEvent* event)
{
    if (!extractValidDroppedImagePath(event->mimeData()).isEmpty()
        || !extractValidDroppedVectorOutlinePath(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void BoardImportDialog::dragLeaveEvent(QDragLeaveEvent* event)
{
    event->accept();
}

void BoardImportDialog::dropEvent(QDropEvent* event)
{
    const QString vecPath = extractValidDroppedVectorOutlinePath(event->mimeData());
    if (!vecPath.isEmpty()) {
        event->acceptProposedAction();
        QString err;
        if (!loadDxfOutlinePath(vecPath, &err)) {
            QMessageBox::warning(this, AppLang::tr("板框轮廓解析失败", "Outline Parse Failed"), err);
        }
        return;
    }
    const QString path = extractValidDroppedImagePath(event->mimeData());
    if (path.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    if (m_activeSide == 1 && m_radioDouble && m_radioDouble->isChecked()) {
        setBackImagePath(path);
    } else {
        setFrontImagePath(path);
    }
}

bool BoardImportDialog::loadDxfOutlinePath(const QString& dxfPath, QString* outError)
{
    const BoardShape::DxfOutlineResult dr = BoardShape::parseVectorOutline(dxfPath);
    if (!dr.ok) {
        if (outError) *outError = dr.error;
        return false;
    }
    m_dxfOutlineNorm = dr.outlineNorm;
    m_dxfOrigWidthMm = dr.widthMm;
    m_dxfOrigHeightMm = dr.heightMm;
    m_dxfPath = dxfPath;
    m_shapeMode = ShapeDxf;
    m_preset = PresetCustom;
    {
        QSignalBlocker b(m_radioShapeDxf);
        m_radioShapeDxf->setChecked(true);
    }
    m_updatingDims = true;
    const QSizeF fitted = fitVectorOutlineDimensionsPreservingAspect(dr.widthMm, dr.heightMm);
    m_spinW->setValue(fitted.width());
    m_spinH->setValue(fitted.height());
    m_lockedAspect = dr.widthMm / qMax(1e-4, dr.heightMm);
    m_chkLockAspect->setChecked(true);
    m_updatingDims = false;

    m_dxfInfoLabel->setText(AppLang::tr("%1（%2×%3 mm，%4 顶点）", "%1 (%2×%3 mm, %4 pts)")
        .arg(QFileInfo(dxfPath).fileName())
        .arg(dr.widthMm, 0, 'f', 1)
        .arg(dr.heightMm, 0, 'f', 1)
        .arg(dr.outlineNorm.size()));
    refreshUiState();
    return true;
}

bool BoardImportDialog::loadAlphaMaskImagePath(const QString& pngPath, QString* outError)
{
    QImageReader reader(pngPath);
    reader.setAutoTransform(true);
    QImage img = readImageWithPixelLimit(reader, m_init.maxImportPixels);
    if (img.isNull()) {
        if (outError) *outError = AppLang::tr("无法读取透明 PNG 图片：%1", "Failed to read image: %1").arg(pngPath);
        return false;
    }
    img = img.convertToFormat(QImage::Format_ARGB32);
    if (!BoardShape::hasUsableAlphaTransparency(img)) {
        if (outError) *outError = AppLang::tr("该图片未检测到透明背景（请选用带透明通道的 PNG/WebP 图片）。",
                                              "No transparent background detected in this image.");
        return false;
    }
    m_externalAlphaImage = img;
    m_externalAlphaPath = pngPath;
    m_shapeMode = ShapeAlpha;
    {
        QSignalBlocker b(m_radioShapeAlpha);
        m_radioShapeAlpha->setChecked(true);
    }
    rebuildAlphaOutline(false, true);
    refreshUiState();
    return m_alphaResult.ok;
}

void BoardImportDialog::selectAlphaIsland(int index)
{
    if (!m_alphaResult.ok || index < 0 || index >= m_alphaResult.islands.size()) return;
    m_selectedIslandIndex = index;
    m_alphaResult.selectedIndex = index;
    const auto& isl = m_alphaResult.islands[index];
    m_alphaResult.contentRectNorm = isl.contentRectNorm;
    m_alphaResult.aspectRatio = isl.aspectRatio;
    m_alphaResult.outlineNorm = isl.outlineNorm;

    if (m_comboAlphaIsland) {
        QSignalBlocker b(m_comboAlphaIsland);
        if (index < m_comboAlphaIsland->count()) m_comboAlphaIsland->setCurrentIndex(index);
    }

    // 同步新选中孤岛的物理宽高比（保持在 100×100 mm 内或当前长边缩放）
    const double curLong = qBound(10.0, qMax(m_spinW->value(), m_spinH->value()), 500.0);
    const double targetLong = (m_preset == PresetMax100) ? 100.0 : curLong;
    const double aspect = qBound(0.1, isl.aspectRatio, 10.0);
    double w = targetLong, h = targetLong;
    if (aspect >= 1.0) {
        w = targetLong;
        h = std::round((targetLong / aspect) * 100.0) / 100.0;
    } else {
        h = targetLong;
        w = std::round((targetLong * aspect) * 100.0) / 100.0;
    }
    m_updatingDims = true;
    m_spinW->setValue(qBound(5.0, w, 500.0));
    m_spinH->setValue(qBound(5.0, h, 500.0));
    m_lockedAspect = m_spinW->value() / qMax(1e-4, m_spinH->value());
    m_chkLockAspect->setChecked(true);
    m_updatingDims = false;

    if (m_externalAlphaImage.isNull()) {
        fitFrontToSelectedIsland();
    }
    refreshUiState();
}

void BoardImportDialog::fitFrontToSelectedIsland()
{
    if (m_shapeMode != ShapeAlpha || !m_alphaResult.ok) return;
    if (!m_externalAlphaImage.isNull()) return; // 外部蒙版图与正面图不是同一坐标系，保持正面手动构图
    if (m_sides[0].rawImage.isNull() || m_selectedIslandIndex < 0 || m_selectedIslandIndex >= m_alphaResult.islands.size()) return;

    const QImage& img = m_sides[0].rawImage;
    const auto& isl = m_alphaResult.islands[m_selectedIslandIndex];
    const QRectF r = isl.contentRectNorm;
    if (r.width() <= 1e-4 || r.height() <= 1e-4 || img.height() <= 0 || m_spinH->value() <= 1e-4) return;

    const double imgAspect = double(img.width()) / double(img.height());
    const double maskAspect = m_spinW->value() / m_spinH->value();
    // cover 基准下，原图宽/高相对蒙版宽/高的倍率：
    const double baseWOverMrW = (imgAspect > maskAspect) ? (imgAspect / maskAspect) : 1.0;
    const double baseHOverMrH = (imgAspect > maskAspect) ? 1.0 : (maskAspect / imgAspect);

    // 令孤岛包围盒 r 恰好严丝合缝贴合蒙版区域 [0..1]×[0..1]
    const double zoomForW = 1.0 / (r.width() * baseWOverMrW);
    const double zoomForH = 1.0 / (r.height() * baseHOverMrH);
    const double zoom = qBound(0.15, qMax(zoomForW, zoomForH), 8.0);

    const double dwOverMrW = baseWOverMrW * zoom;
    const double dhOverMrH = baseHOverMrH * zoom;
    const QPointF rc = r.center();
    const double panX = (0.5 - rc.x()) * dwOverMrW;
    const double panY = (0.5 - rc.y()) * dhOverMrH;

    m_sides[0].zoom = zoom;
    m_sides[0].panNorm = QPointF(qBound(-3.5, panX, 3.5), qBound(-3.5, panY, 3.5));
}

void BoardImportDialog::rebuildAlphaOutline(bool autoFitFrontView, bool autoUpdateDims)
{
    const QImage& srcImg = !m_externalAlphaImage.isNull() ? m_externalAlphaImage : m_sides[0].rawImage;
    m_alphaResult = BoardShape::AlphaOutlineResult();
    m_selectedIslandIndex = 0;

    if (srcImg.isNull()) {
        if (m_comboAlphaIsland) m_comboAlphaIsland->clear();
        return;
    }

    const double refLongMm = qMax(20.0, qMax(m_spinW->value(), m_spinH->value()));
    const double expandMm = m_spinAlphaExpandMm ? m_spinAlphaExpandMm->value() : 1.0;
    const double expandRatio = qBound(0.0, expandMm / refLongMm, 0.12);
    const int smoothLvl = m_sliderAlphaSmooth ? m_sliderAlphaSmooth->value() : 4;

    m_alphaResult = BoardShape::extractOutlineFromAlpha(srcImg, expandRatio, smoothLvl, 96);

    if (m_comboAlphaIsland) {
        QSignalBlocker b(m_comboAlphaIsland);
        m_comboAlphaIsland->clear();
        for (int i = 0; i < m_alphaResult.islands.size(); ++i) {
            const QString label = (i == 0)
                ? AppLang::tr("主体 #%1（最大 · %2 顶点）", "Subject #%1 (Largest · %2 pts)")
                      .arg(i + 1).arg(m_alphaResult.islands[i].outlineNorm.size())
                : AppLang::tr("主体 #%1（%2 顶点）", "Subject #%1 (%2 pts)")
                      .arg(i + 1).arg(m_alphaResult.islands[i].outlineNorm.size());
            m_comboAlphaIsland->addItem(label);
        }
        if (m_comboAlphaIsland->count() > 0) m_comboAlphaIsland->setCurrentIndex(0);
    }

    if (m_alphaResult.ok) {
        m_selectedIslandIndex = 0;
        if (autoUpdateDims) {
            const double aspect = qBound(0.1, m_alphaResult.aspectRatio, 10.0);
            const double targetLong = (m_preset == PresetMax100) ? 100.0 : qBound(10.0, qMax(m_spinW->value(), m_spinH->value()), 500.0);
            double w = targetLong, h = targetLong;
            if (aspect >= 1.0) {
                w = targetLong;
                h = std::round((targetLong / aspect) * 100.0) / 100.0;
            } else {
                h = targetLong;
                w = std::round((targetLong * aspect) * 100.0) / 100.0;
            }
            m_updatingDims = true;
            m_spinW->setValue(qBound(5.0, w, 500.0));
            m_spinH->setValue(qBound(5.0, h, 500.0));
            m_lockedAspect = m_spinW->value() / qMax(1e-4, m_spinH->value());
            m_chkLockAspect->setChecked(true);
            m_updatingDims = false;
        }
        if (autoFitFrontView && m_externalAlphaImage.isNull()) {
            fitFrontToSelectedIsland();
        }
    }
}

void BoardImportDialog::clampSideCrop(int sideIdx)
{
    if (sideIdx < 0 || sideIdx > 1) return;
    SideCropState& st = m_sides[sideIdx];
    if (st.rawImage.isNull()) return;
    if (sideIdx == 0 && m_pickingIslandMode) return;
    clampCropTransform(st.rawImage.size(), m_spinW->value(), m_spinH->value(), st.zoom, st.panNorm);
}

BoardImportDialog::CoverageCheckResult BoardImportDialog::checkSideCoverage(int sideIdx) const
{
    CoverageCheckResult res;
    if (sideIdx < 0 || sideIdx > 1) return res;
    const SideCropState& st = m_sides[sideIdx];
    if (st.rawImage.isNull()) return res;

    const double boardW = qMax(1.0, m_spinW->value());
    const double boardH = qMax(1.0, m_spinH->value());
    const double imgAspect = double(st.rawImage.width()) / double(qMax(1, st.rawImage.height()));
    const double maskAspect = boardW / boardH;
    const double baseW = (imgAspect > maskAspect) ? (imgAspect / maskAspect) : 1.0;
    const double baseH = (imgAspect > maskAspect) ? 1.0 : (maskAspect / imgAspect);
    const double dwNorm = baseW * st.zoom;
    const double dhNorm = baseH * st.zoom;
    const double maxPanX = qMax(0.0, (dwNorm - 1.0) * 0.5);
    const double maxPanY = qMax(0.0, (dhNorm - 1.0) * 0.5);
    const bool rectCoversMask = (dwNorm >= 1.0 - 1e-5) && (dhNorm >= 1.0 - 1e-5)
        && (std::abs(st.panNorm.x()) <= maxPanX + 1e-4)
        && (std::abs(st.panNorm.y()) <= maxPanY + 1e-4);

    // 不含任何透明像素且几何上完全覆盖板框时，直接判定 100% 合法（零开销）
    if (!st.hasTransparentPixels && rectCoversMask) {
        return res;
    }

    // 栅格化检查：确认板框蒙版内的每个像素都存在且不透明
    const int maxDim = 240;
    int cw = maxDim, ch = maxDim;
    if (maskAspect >= 1.0) {
        cw = maxDim;
        ch = qMax(24, int(std::round(double(cw) / maskAspect)));
    } else {
        ch = maxDim;
        cw = qMax(24, int(std::round(double(ch) * maskAspect)));
    }

    // 1. 生成当前板框蒙版二值图
    QImage maskImg(cw, ch, QImage::Format_Alpha8);
    maskImg.fill(0);
    {
        QPainter mp(&maskImg);
        mp.setRenderHint(QPainter::Antialiasing, false);
        QPainterPath path;
        QVector<QPointF> polyNorm;
        if (m_shapeMode == ShapeDxf && m_dxfOutlineNorm.size() >= 3) {
            polyNorm = m_dxfOutlineNorm;
        } else if (m_shapeMode == ShapeAlpha && m_alphaResult.ok && m_alphaResult.outlineNorm.size() >= 3) {
            polyNorm = m_alphaResult.outlineNorm;
        }
        if (polyNorm.size() >= 3) {
            QPolygonF poly;
            poly.reserve(polyNorm.size());
            const bool mirrorX = (sideIdx == 1);
            for (const QPointF& pt : polyNorm) {
                const qreal nx = mirrorX ? (1.0 - pt.x()) : pt.x();
                poly.append(QPointF(nx * cw, pt.y() * ch));
            }
            path.addPolygon(poly);
            path.closeSubpath();
        } else {
            const double cornerMm = (m_shapeMode == ShapeCircle)
                ? (0.5 * qMin(boardW, boardH))
                : m_spinCornerMm->value();
            const qreal rRatio = qBound(0.0, cornerMm / qMax(1e-4, qMin(boardW, boardH)), 0.5);
            const qreal rPx = rRatio * qMin(cw, ch);
            if (rPx > 0.5) path.addRoundedRect(QRectF(0, 0, cw, ch), rPx, rPx);
            else path.addRect(QRectF(0, 0, cw, ch));
        }
        mp.fillPath(path, Qt::white);
    }

    // 若为正面自身透明 PNG 自动抠边，多边形轮廓简化在 240px 网格边缘允许极小(2px)拟合容差；
    // 若用户显式设置了外扩毫米值，则仅放宽对应外扩环带，内部任何透明孔洞或拖偏仍严格拦截。
    int erodeRadius = 0;
    if (m_shapeMode == ShapeAlpha && sideIdx == 0 && m_externalAlphaImage.isNull() && m_alphaResult.ok) {
        const double expandMm = m_spinAlphaExpandMm ? m_spinAlphaExpandMm->value() : 0.0;
        const int expandPx = int(std::ceil((expandMm / qMax(1.0, qMax(boardW, boardH))) * double(maxDim)));
        erodeRadius = qBound(2, expandPx + 2, 32);
    }

    QImage checkMask = maskImg;
    if (erodeRadius > 0) {
        QImage eroded(cw, ch, QImage::Format_Alpha8);
        eroded.fill(0);
        const int r2 = erodeRadius * erodeRadius;
        for (int y = 0; y < ch; ++y) {
            uchar* dst = eroded.scanLine(y);
            for (int x = 0; x < cw; ++x) {
                if (maskImg.constScanLine(y)[x] < 128) continue;
                bool inside = true;
                for (int dy = -erodeRadius; dy <= erodeRadius && inside; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= ch) { inside = false; break; }
                    const uchar* mrow = maskImg.constScanLine(ny);
                    const int dxMax = int(std::sqrt(double(r2 - dy * dy)));
                    for (int dx = -dxMax; dx <= dxMax; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= cw || mrow[nx] < 128) { inside = false; break; }
                    }
                }
                if (inside) dst[x] = 255;
            }
        }
        checkMask = eroded;
    }

    // 2. 按当前缩放与平移将原图精确映射到检查网格（底色全透明）
    QImage sampleImg(cw, ch, QImage::Format_ARGB32);
    sampleImg.fill(0x00000000u);
    {
        QPainter sp(&sampleImg);
        sp.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const qreal dw = dwNorm * cw;
        const qreal dh = dhNorm * ch;
        const qreal cx = cw * 0.5 + st.panNorm.x() * cw;
        const qreal cy = ch * 0.5 + st.panNorm.y() * ch;
        sp.drawImage(QRectF(cx - dw * 0.5, cy - dh * 0.5, dw, dh), st.rawImage);
    }

    QImage overlay(cw, ch, QImage::Format_ARGB32);
    overlay.fill(0x00000000u);
    int totalMaskPx = 0;
    int invalidPx = 0;
    for (int y = 0; y < ch; ++y) {
        const uchar* mrow = checkMask.constScanLine(y);
        const QRgb* srow = reinterpret_cast<const QRgb*>(sampleImg.constScanLine(y));
        QRgb* orow = reinterpret_cast<QRgb*>(overlay.scanLine(y));
        for (int x = 0; x < cw; ++x) {
            if (mrow[x] < 128) continue;
            ++totalMaskPx;
            if (qAlpha(srow[x]) < 240) {
                ++invalidPx;
                orow[x] = qRgba(235, 58, 58, 155);
            }
        }
    }

    if (invalidPx > 0 && totalMaskPx > 0) {
        res.valid = false;
        res.transparentRatio = double(invalidPx) / double(totalMaskPx);
        res.invalidOverlay = overlay;
    }
    return res;
}

void BoardImportDialog::loadSideImage(int sideIdx, const QString& path)
{
    if (sideIdx < 0 || sideIdx > 1) return;
    SideCropState& st = m_sides[sideIdx];
    st.path = path;
    st.rawImage = QImage();
    st.hasTransparentPixels = false;
    st.zoom = 1.0;
    st.panNorm = QPointF(0.0, 0.0);
    if (sideIdx == 0) m_pickingIslandMode = false;

    if (!path.isEmpty() && QFileInfo(path).isFile()) {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        QImage img = readImageWithPixelLimit(reader, m_init.maxImportPixels);
        if (!img.isNull()) {
            // 保留完整 ARGB32 Alpha 通道，支持透明 PNG 自动抠取板框与透明像素校验
            st.rawImage = img.convertToFormat(QImage::Format_ARGB32);
            st.hasTransparentPixels = imageHasAnyTransparentPixel(st.rawImage);
        }
    }

    if (sideIdx == 0 && !st.rawImage.isNull()) {
        const bool hasAlphaBg = BoardShape::hasUsableAlphaTransparency(st.rawImage);
        if (hasAlphaBg && m_shapeMode != ShapeDxf && m_preset != PresetBankCard && m_preset != PresetRound80) {
            // 导入带透明背景的 PNG 时，自动同时使用这张图作为板面图案并自动提取其外轮廓作为板框！
            m_externalAlphaImage = QImage();
            m_externalAlphaPath.clear();
            m_shapeMode = ShapeAlpha;
            {
                QSignalBlocker b(m_radioShapeAlpha);
                m_radioShapeAlpha->setChecked(true);
            }
            rebuildAlphaOutline(true, true);
        } else if (m_shapeMode == ShapeAlpha && m_externalAlphaImage.isNull()) {
            rebuildAlphaOutline(true, true);
        } else if (m_preset == PresetMax100 && m_shapeMode != ShapeDxf) {
            applyMax100FromFrontAspect();
        }
    }
    refreshUiState();
}

void BoardImportDialog::applyMax100FromFrontAspect()
{
    double aspect = 1.0;
    if (m_shapeMode == ShapeAlpha && m_alphaResult.ok) {
        aspect = qBound(0.1, m_alphaResult.aspectRatio, 10.0);
    } else if (!m_sides[0].rawImage.isNull() && m_sides[0].rawImage.height() > 0) {
        aspect = double(m_sides[0].rawImage.width()) / double(m_sides[0].rawImage.height());
    }
    double w = 100.0;
    double h = 100.0;
    if (aspect >= 1.0) {
        w = 100.0;
        h = std::round((100.0 / aspect) * 100.0) / 100.0;
    } else {
        h = 100.0;
        w = std::round((100.0 * aspect) * 100.0) / 100.0;
    }
    m_updatingDims = true;
    m_spinW->setValue(qBound(5.0, w, 100.0));
    m_spinH->setValue(qBound(5.0, h, 100.0));
    m_lockedAspect = m_spinW->value() / qMax(1e-4, m_spinH->value());
    m_chkLockAspect->setChecked(true);
    const double halfShort = 0.5 * qMin(m_spinW->value(), m_spinH->value());
    m_spinCornerMm->setMaximum(halfShort);
    if (m_shapeMode == ShapeCircle) m_spinCornerMm->setValue(halfShort);
    else if (m_spinCornerMm->value() > halfShort) m_spinCornerMm->setValue(halfShort);
    m_updatingDims = false;
}

void BoardImportDialog::applyPreset(SizePreset preset, bool keepCardOrientation)
{
    Q_UNUSED(keepCardOrientation);
    m_preset = preset;
    if (preset == PresetMax100) {
        if (m_shapeMode == ShapeDxf) {
            m_shapeMode = ShapeRect;
            QSignalBlocker b(m_radioShapeRect);
            m_radioShapeRect->setChecked(true);
        }
        applyMax100FromFrontAspect();
        if (m_shapeMode == ShapeAlpha && m_alphaResult.ok && m_externalAlphaImage.isNull()) {
            fitFrontToSelectedIsland();
        } else {
            m_sides[0].zoom = 1.0; m_sides[0].panNorm = QPointF(0.0, 0.0);
        }
        m_sides[1].zoom = 1.0; m_sides[1].panNorm = QPointF(0.0, 0.0);
    } else if (preset == PresetBankCard) {
        m_shapeMode = ShapeRect;
        {
            QSignalBlocker b(m_radioShapeRect);
            m_radioShapeRect->setChecked(true);
        }
        const double w = m_bankCardPortrait ? kBankCardHeightMm : kBankCardWidthMm;
        const double h = m_bankCardPortrait ? kBankCardWidthMm : kBankCardHeightMm;
        m_updatingDims = true;
        m_spinW->setValue(w);
        m_spinH->setValue(h);
        m_lockedAspect = w / h;
        m_chkLockAspect->setChecked(true);
        m_spinCornerMm->setMaximum(0.5 * qMin(w, h));
        m_spinCornerMm->setValue(kBankCardCornerMm);
        m_updatingDims = false;
        m_sides[0].zoom = 1.0; m_sides[0].panNorm = QPointF(0.0, 0.0);
    } else if (preset == PresetRound80) {
        m_shapeMode = ShapeCircle;
        {
            QSignalBlocker b(m_radioShapeCircle);
            m_radioShapeCircle->setChecked(true);
        }
        m_updatingDims = true;
        m_spinW->setValue(80.0);
        m_spinH->setValue(80.0);
        m_lockedAspect = 1.0;
        m_chkLockAspect->setChecked(true);
        m_spinCornerMm->setMaximum(40.0);
        m_spinCornerMm->setValue(40.0);
        m_updatingDims = false;
        m_sides[0].zoom = 1.0; m_sides[0].panNorm = QPointF(0.0, 0.0);
    }
    refreshUiState();
}

int BoardImportDialog::computeCornerRadiusPct() const
{
    if (m_shapeMode == ShapeDxf || m_shapeMode == ShapeAlpha) return 0;
    if (m_shapeMode == ShapeCircle) return 50;
    const double shortMm = qMin(m_spinW->value(), m_spinH->value());
    if (shortMm <= 1e-4) return 0;
    return qBound(0, int(std::round((m_spinCornerMm->value() / shortMm) * 100.0)), 50);
}

QSize BoardImportDialog::computeOutputPixelSize() const
{
    const double wMm = qMax(1.0, m_spinW->value());
    const double hMm = qMax(1.0, m_spinH->value());
    const double targetAspect = wMm / hMm;

    int baseLong = 1600;
    if (!m_sides[0].rawImage.isNull()) {
        const QSize fs = m_sides[0].rawImage.size();
        const double imgAspect = double(fs.width()) / double(qMax(1, fs.height()));
        double coverW = double(fs.width());
        double coverH = double(fs.height());
        if (imgAspect > targetAspect) {
            coverH = double(fs.height());
            coverW = coverH * targetAspect;
        } else {
            coverW = double(fs.width());
            coverH = coverW / targetAspect;
        }
        // 若放大裁剪（例如从大图中抠取某个较小孤岛），按实际可见区域分辨率推算避免无谓过度放大
        const double effLong = qMax(coverW, coverH) / qMax(0.5, m_sides[0].zoom);
        baseLong = qBound(480, int(std::round(effLong)), 3200);
    }

    int outW = baseLong;
    int outH = baseLong;
    if (targetAspect >= 1.0) {
        outW = baseLong;
        outH = qMax(1, int(std::round(double(outW) / targetAspect)));
    } else {
        outH = baseLong;
        outW = qMax(1, int(std::round(double(outH) * targetAspect)));
    }

    const qint64 maxPx = qMax<qint64>(250000, m_init.maxImportPixels - 10000);
    if (qint64(outW) * qint64(outH) > maxPx) {
        const double s = std::sqrt(double(maxPx) / double(qint64(outW) * qint64(outH)));
        outW = qMax(1, int(std::floor(outW * s)));
        outH = qMax(1, int(std::floor(outH * s)));
    }
    return QSize(outW, outH);
}

QImage BoardImportDialog::renderCroppedImage(int sideIdx, const QSize& outPx) const
{
    const SideCropState& st = m_sides[sideIdx];
    if (st.rawImage.isNull() || !outPx.isValid() || outPx.isEmpty()) return QImage();

    QImage out(outPx, QImage::Format_RGB32);
    out.fill(QColor(255, 255, 255)); // 透明留边与空白处以洁净白底合成（与白油彩印/普通丝印最自然）

    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal mrW = qreal(outPx.width());
    const qreal mrH = qreal(outPx.height());
    const qreal imgAspect = qreal(st.rawImage.width()) / qreal(qMax(1, st.rawImage.height()));
    const qreal maskAspect = mrW / mrH;

    qreal baseW = mrW;
    qreal baseH = mrH;
    if (imgAspect > maskAspect) {
        baseH = mrH;
        baseW = baseH * imgAspect;
    } else {
        baseW = mrW;
        baseH = baseW / imgAspect;
    }
    const qreal dw = baseW * st.zoom;
    const qreal dh = baseH * st.zoom;
    const qreal cx = mrW * 0.5 + st.panNorm.x() * mrW;
    const qreal cy = mrH * 0.5 + st.panNorm.y() * mrH;
    p.drawImage(QRectF(cx - dw * 0.5, cy - dh * 0.5, dw, dh), st.rawImage);
    p.end();
    return out;
}

void BoardImportDialog::syncCanvasState()
{
    clampSideCrop(0);
    clampSideCrop(1);

    const SideCropState& st = m_sides[m_activeSide];
    {
        QSignalBlocker b(m_zoomSlider);
        m_zoomSlider->setValue(qBound(m_zoomSlider->minimum(), qRound(st.zoom * 100.0), m_zoomSlider->maximum()));
        m_zoomValLabel->setText(QStringLiteral("%1%").arg(qRound(st.zoom * 100.0)));
    }

    const CoverageCheckResult covFront = checkSideCoverage(0);
    const bool isDouble = m_radioDouble && m_radioDouble->isChecked();
    const CoverageCheckResult covBack = isDouble ? checkSideCoverage(1) : CoverageCheckResult();
    const CoverageCheckResult& activeCov = (m_activeSide == 1) ? covBack : covFront;

    QVector<QPointF> activePoly;
    QString badge;
    if (m_shapeMode == ShapeDxf && m_dxfOutlineNorm.size() >= 3) {
        activePoly = m_dxfOutlineNorm;
        if (m_dxfPath.isEmpty()) {
            badge = AppLang::tr("异形轮廓 · %1 × %2 mm", "Custom Outline · %1 × %2 mm")
                .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1);
        } else {
            const bool isSvg = QFileInfo(m_dxfPath).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0;
            badge = (isSvg ? AppLang::tr("SVG 轮廓 · %1 × %2 mm", "SVG Outline · %1 × %2 mm")
                           : AppLang::tr("DXF 轮廓 · %1 × %2 mm", "DXF Outline · %1 × %2 mm"))
                .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1);
        }
    } else if (m_shapeMode == ShapeAlpha && m_alphaResult.ok && m_alphaResult.outlineNorm.size() >= 3) {
        activePoly = m_alphaResult.outlineNorm;
        const int totalIsl = m_alphaResult.islands.size();
        badge = (totalIsl >= 2)
            ? AppLang::tr("透明PNG抠边 · 主体 #%1/%2 · %3 × %4 mm", "Alpha Outline · #%1/%2 · %3 × %4 mm")
                  .arg(m_selectedIslandIndex + 1).arg(totalIsl)
                  .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1)
            : AppLang::tr("透明PNG抠边 · %1 × %2 mm · 外扩 %3 mm", "Alpha Outline · %1 × %2 mm · +%3 mm")
                  .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1)
                  .arg(m_spinAlphaExpandMm->value(), 0, 'f', 1);
    } else if (m_shapeMode == ShapeCircle) {
        badge = AppLang::tr("圆形/椭圆 · %1 × %2 mm", "Circle/Oval · %1 × %2 mm")
            .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1);
    } else {
        const double r = m_spinCornerMm->value();
        badge = (r > 0.05)
            ? AppLang::tr("圆角矩形 · %1 × %2 mm · R %3 mm", "Rounded Rect · %1 × %2 mm · R %3 mm")
                  .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1).arg(r, 0, 'f', 2)
            : AppLang::tr("矩形 · %1 × %2 mm", "Rect · %1 × %2 mm")
                  .arg(m_spinW->value(), 0, 'f', 1).arg(m_spinH->value(), 0, 'f', 1);
    }

    const bool showClickableIslands = (m_shapeMode == ShapeAlpha && m_activeSide == 0
                                       && m_externalAlphaImage.isNull() && m_alphaResult.ok);
    const bool allowUnderCover = (m_activeSide == 0 && m_pickingIslandMode);
    m_canvas->setDisplayData(
        st.rawImage,
        m_spinW->value(),
        m_spinH->value(),
        m_shapeMode == ShapeCircle ? (0.5 * qMin(m_spinW->value(), m_spinH->value())) : m_spinCornerMm->value(),
        activePoly,
        (m_activeSide == 1),
        st.zoom,
        st.panNorm,
        badge,
        showClickableIslands ? m_alphaResult.islands : QVector<BoardShape::AlphaIsland>(),
        showClickableIslands ? m_selectedIslandIndex : -1,
        allowUnderCover,
        allowUnderCover ? QImage() : activeCov.invalidOverlay,
        (m_activeSide == 1));

    // 更新透明/空白区域阻断提示与确定按钮状态
    if (m_coverageWarnLabel) {
        if (m_pickingIslandMode) {
            m_coverageWarnLabel->setStyleSheet(QStringLiteral(
                "QLabel { color: #9ce0ff; background: #1d2f3a; border: 1px solid #356680; border-radius: 5px; padding: 7px 10px; font-size: 12px; font-weight: 600; }"));
            m_coverageWarnLabel->setText(AppLang::tr(
                "当前处于「全图选主体」模式：请左键点击左侧画布中任意青色虚线轮廓选定主体，选定后将自动贴合边框。",
                "Island-picking mode active: click any cyan dashed contour on the left canvas to select and snap to your subject."));
            m_coverageWarnLabel->show();
        } else if (!covFront.valid || !covBack.valid) {
            m_coverageWarnLabel->setStyleSheet(QStringLiteral(
                "QLabel { color: #ffb3b3; background: #3a1d1d; border: 1px solid #8a3a3a; border-radius: 5px; padding: 7px 10px; font-size: 12px; font-weight: 600; }"));
            const QString whichSide = (!covFront.valid && !covBack.valid)
                ? AppLang::tr("正面与背面", "Front & Back")
                : (!covFront.valid ? AppLang::tr("正面", "Front") : AppLang::tr("背面", "Back"));
            const double pct = qMax(covFront.transparentRatio, covBack.transparentRatio) * 100.0;
            m_coverageWarnLabel->setText(AppLang::tr(
                "✖ %1裁剪边框内包含透明/空白像素（约 %2%）：边框范围内的每个像素必须存在且不透明！请放大或拖动图片使实心画面完全填满边框，或切换到「透明PNG自动抠边」。",
                "✖ %1 crop border contains transparent/empty pixels (~%2%): every pixel inside the border must be opaque! Zoom/pan to fill the mask with solid artwork, or use 'Alpha PNG Auto-Outline'.")
                .arg(whichSide).arg(pct, 0, 'f', 1));
            m_coverageWarnLabel->show();
        } else {
            m_coverageWarnLabel->hide();
        }
    }

    const bool isDxf = (m_shapeMode == ShapeDxf);
    const bool isAlpha = (m_shapeMode == ShapeAlpha);
    const bool frontOk = !m_sides[0].rawImage.isNull();
    const bool backOk = !isDouble || !m_sides[1].rawImage.isNull();
    const bool dxfOk = !isDxf || m_dxfOutlineNorm.size() >= 3;
    const bool alphaOk = !isAlpha || (m_alphaResult.ok && m_alphaResult.outlineNorm.size() >= 3);
    const bool coverageOk = !m_pickingIslandMode && covFront.valid && covBack.valid;
    if (m_btnOk) m_btnOk->setEnabled(frontOk && backOk && dxfOk && alphaOk && coverageOk);
}

void BoardImportDialog::updateFreeFabWarning()
{
    const double w = m_spinW->value();
    const double h = m_spinH->value();
    const bool overLimit = (w > kFreeFabLimitMm + 0.001) || (h > kFreeFabLimitMm + 0.001);
    if (overLimit) {
        m_freeFabWarnLabel->setText(AppLang::tr(
            "⚠ 当前板尺寸为 %1 × %2 mm，已超过 100 × 100 mm，超过此尺寸将无法享受嘉立创免费打样！",
            "⚠ Current size (%1 × %2 mm) exceeds 100 × 100 mm and is NOT eligible for free PCB prototyping!")
            .arg(w, 0, 'f', 1).arg(h, 0, 'f', 1));
        m_freeFabWarnLabel->show();
    } else {
        m_freeFabWarnLabel->hide();
    }
}

void BoardImportDialog::refreshUiState()
{
    const bool isDouble = m_radioDouble->isChecked();
    m_backRowWidget->setVisible(isDouble);
    m_sideTabBar->setVisible(isDouble);
    if (!isDouble && m_activeSide != 0) {
        m_activeSide = 0;
        m_btnTabFront->setChecked(true);
        m_btnTabBack->setChecked(false);
    }

    const bool isDxf = (m_shapeMode == ShapeDxf);
    const bool isAlpha = (m_shapeMode == ShapeAlpha);
    const bool isCircle = (m_shapeMode == ShapeCircle);
    m_btnLoadDxf->setVisible(isDxf);
    m_dxfInfoLabel->setVisible(isDxf);
    m_alphaPanel->setVisible(isAlpha);
    m_cornerMmLabel->setVisible(!isDxf && !isAlpha);
    m_spinCornerMm->setVisible(!isDxf && !isAlpha);
    m_spinCornerMm->setEnabled(!isCircle && !isDxf && !isAlpha);

    if (isAlpha) {
        const bool usingExternal = !m_externalAlphaImage.isNull();
        m_btnAlphaUseFront->setVisible(usingExternal && !m_sides[0].rawImage.isNull());
        m_btnAlphaFitSubject->setVisible(!usingExternal && m_alphaResult.ok);
        if (m_alphaResult.ok) {
            const int n = m_alphaResult.islands.size();
            const QString srcDesc = usingExternal
                ? AppLang::tr("独立透明边框图：%1", "Mask PNG: %1").arg(QFileInfo(m_externalAlphaPath).fileName())
                : AppLang::tr("直接使用正面透明 PNG（既当图案又当边框）", "Using Front transparent PNG as both artwork & outline");
            if (n >= 2) {
                m_alphaStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: #8ad8ff; font-size: 11px; background: transparent; border: none; }"));
                m_alphaStatusLabel->setText(AppLang::tr(
                    "✓ %1 · 识别到 %2 个独立孤岛：可直接在左侧画布左键点击选择目标主体，或调大「轮廓外扩」融合相邻部分！",
                    "✓ %1 · %2 islands found: click any subject in the left canvas to select it, or increase Margin to merge nearby parts!")
                    .arg(srcDesc).arg(n));
            } else {
                m_alphaStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: #a8d4b0; font-size: 11px; background: transparent; border: none; }"));
                m_alphaStatusLabel->setText(AppLang::tr(
                    "✓ %1 · 已提取闭合异形边框（%2 顶点）。",
                    "✓ %1 · Extracted closed outline (%2 vertices).")
                    .arg(srcDesc).arg(m_alphaResult.outlineNorm.size()));
            }
        } else {
            m_alphaStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: #f0c975; font-size: 11px; background: transparent; border: none; }"));
            m_alphaStatusLabel->setText(m_alphaResult.error.isEmpty()
                ? AppLang::tr("请导入带透明背景的 PNG 正面图，或点下方「另选透明PNG仅作边框...」。",
                              "Load a transparent PNG Front image, or pick a separate transparent PNG mask below.")
                : m_alphaResult.error);
        }
    }

    if (!m_sides[0].rawImage.isNull()) {
        setButtonAccent(m_btnFrontBrowse, false);
        m_frontInfo->setStyleSheet(QStringLiteral("QLabel { color: #a0a0a0; font-size: 11px; }"));
        const bool hasAlpha = BoardShape::hasUsableAlphaTransparency(m_sides[0].rawImage);
        m_frontInfo->setText(hasAlpha
            ? AppLang::tr("原图：%1 × %2 px · ✓ 检测到透明背景（可直接自动提取异形边框）",
                          "Source: %1 × %2 px · ✓ Transparent background detected (auto-outline ready)")
                  .arg(m_sides[0].rawImage.width()).arg(m_sides[0].rawImage.height())
            : AppLang::tr("原图：%1 × %2 px", "Source: %1 × %2 px")
                  .arg(m_sides[0].rawImage.width()).arg(m_sides[0].rawImage.height()));
    } else {
        setButtonAccent(m_btnFrontBrowse, true);
        m_frontInfo->setStyleSheet(QStringLiteral("QLabel { color: #60CDFF; font-size: 11px; font-weight: bold; }"));
        m_frontInfo->setText(AppLang::tr("👉 请点击上方高亮的「浏览...」按钮选择正面图片",
                                         "👉 Click the highlighted 'Browse...' button above to select the Front image"));
    }

    if (isDouble && !m_sides[1].rawImage.isNull()) {
        setButtonAccent(m_btnBackBrowse, false);
        m_backInfo->setStyleSheet(QStringLiteral("QLabel { color: #a0a0a0; font-size: 11px; }"));
        m_backInfo->setText(AppLang::tr("原图：%1 × %2 px（将以正面板框与比例为标准严格对齐裁剪）",
                                        "Source: %1 × %2 px (cropped to match Front outline & aspect)")
            .arg(m_sides[1].rawImage.width()).arg(m_sides[1].rawImage.height()));
    } else if (isDouble) {
        setButtonAccent(m_btnBackBrowse, true);
        m_backInfo->setStyleSheet(QStringLiteral("QLabel { color: #60CDFF; font-size: 11px; font-weight: bold; }"));
        m_backInfo->setText(AppLang::tr("👉 请点击上方高亮的「浏览...」按钮选择背面图片",
                                        "👉 Click the highlighted 'Browse...' button above to select the Back image"));
    } else {
        setButtonAccent(m_btnBackBrowse, false);
        m_backInfo->setText(QString());
    }

    const QSize outPx = computeOutputPixelSize();
    const int rPct = computeCornerRadiusPct();
    QString extraDesc;
    if (isDxf && m_dxfOutlineNorm.size() >= 3) {
        const bool isSvg = QFileInfo(m_dxfPath).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0;
        extraDesc = isSvg ? AppLang::tr(" · 自定义 SVG 轮廓", " · Custom SVG")
                          : AppLang::tr(" · 自定义 DXF 轮廓", " · Custom DXF");
    }
    else if (isAlpha && m_alphaResult.ok) extraDesc = AppLang::tr(" · 透明PNG异形轮廓", " · Alpha PNG Outline");

    m_outputSummaryLabel->setText(AppLang::tr(
        "输出尺寸：%1 × %2 mm（裁剪图 %3 × %4 px） · 圆角占比 %5%%6",
        "Board: %1 × %2 mm (crop %3 × %4 px) · Corner %5%%6")
        .arg(m_spinW->value(), 0, 'f', 1)
        .arg(m_spinH->value(), 0, 'f', 1)
        .arg(outPx.width())
        .arg(outPx.height())
        .arg(rPct)
        .arg(extraDesc));

    updateFreeFabWarning();
    syncCanvasState();
}

void BoardImportDialog::onConfirmImport()
{
    if (m_pickingIslandMode) {
        QMessageBox::information(this, AppLang::tr("请先选定主体", "Select a Subject First"),
            AppLang::tr("当前处于「全图选主体」模式，请先点击画布中的目标主体或「贴合选中主体」。",
                        "Please select a subject island on the canvas or click 'Snap to Subject' first."));
        return;
    }

    clampSideCrop(0);
    clampSideCrop(1);
    const CoverageCheckResult covFront = checkSideCoverage(0);
    const bool isDoubleCheck = m_radioDouble->isChecked();
    const CoverageCheckResult covBack = isDoubleCheck ? checkSideCoverage(1) : CoverageCheckResult();
    if (!covFront.valid || !covBack.valid) {
        syncCanvasState();
        QMessageBox::warning(this, AppLang::tr("裁剪边框包含透明/空白区域", "Transparent or Empty Area Inside Crop Border"),
            AppLang::tr("裁剪边框范围内的每个像素必须存在且不透明，不能包含透明或空白区域。\n\n请放大或拖动图片使实心画面完全填满边框，或切换到「透明PNG自动抠边」。",
                        "Every pixel inside the crop border must exist and be non-transparent.\n\nPlease zoom/pan the image so solid artwork fills the entire border, or use 'Alpha PNG Auto-Outline'."));
        return;
    }

    const double w = m_spinW->value();
    const double h = m_spinH->value();
    if (w > kFreeFabLimitMm + 0.001 || h > kFreeFabLimitMm + 0.001) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(AppLang::tr("超出免费打样尺寸提醒", "Exceeds Free Prototyping Size"));
        box.setText(AppLang::tr(
            "当前设置的板子尺寸为 %1 × %2 mm，已超过 100 × 100 mm。\n\n"
            "超过此尺寸不能享受免费打样，确定要按当前尺寸导入吗？",
            "The selected board size (%1 × %2 mm) exceeds 100 × 100 mm.\n\n"
            "Boards larger than 100 × 100 mm are NOT eligible for free prototyping. Continue anyway?")
            .arg(w, 0, 'f', 2).arg(h, 0, 'f', 2));
        QPushButton* yesBtn = box.addButton(AppLang::tr("确定导入", "Confirm Import"), QMessageBox::AcceptRole);
        QPushButton* noBtn  = box.addButton(AppLang::tr("返回修改尺寸", "Back to Resize"), QMessageBox::RejectRole);
        box.setDefaultButton(noBtn);
        box.exec();
        if (box.clickedButton() != yesBtn) {
            return;
        }
    }

    const QSize outPx = computeOutputPixelSize();
    const bool isDouble = m_radioDouble->isChecked();
    QImage frontCrop = renderCroppedImage(0, outPx);
    if (frontCrop.isNull()) {
        QMessageBox::warning(this, AppLang::tr("导入失败", "Import Failed"),
                             AppLang::tr("正面图片无效或裁剪失败。", "Front image is invalid or failed to crop."));
        return;
    }

    QImage backCrop;
    if (isDouble) {
        backCrop = renderCroppedImage(1, outPx);
        if (backCrop.isNull()) {
            QMessageBox::warning(this, AppLang::tr("导入失败", "Import Failed"),
                                 AppLang::tr("背面图片无效或裁剪失败。", "Back image is invalid or failed to crop."));
            return;
        }
    }

    m_result = Result();
    m_result.accepted = true;
    m_result.isDoubleSided = isDouble;
    m_result.isColorSilk = m_radioColorSilk->isChecked();
    m_result.frontSourcePath = m_sides[0].path;
    m_result.backSourcePath = isDouble ? m_sides[1].path : QString();
    m_result.croppedFront = frontCrop;
    m_result.croppedBack = backCrop;
    m_result.frontZoom = m_sides[0].zoom;
    m_result.frontPanNorm = m_sides[0].panNorm;
    m_result.backZoom = isDouble ? m_sides[1].zoom : 1.0;
    m_result.backPanNorm = isDouble ? m_sides[1].panNorm : QPointF(0.0, 0.0);
    m_result.widthMm = w;
    m_result.heightMm = h;
    m_result.cornerRadiusPct = computeCornerRadiusPct();
    if (m_shapeMode == ShapeDxf && m_dxfOutlineNorm.size() >= 3) {
        m_result.customOutlineNorm = m_dxfOutlineNorm;
        m_result.dxfPath = m_dxfPath;
    } else if (m_shapeMode == ShapeAlpha && m_alphaResult.ok && m_alphaResult.outlineNorm.size() >= 3) {
        m_result.customOutlineNorm = m_alphaResult.outlineNorm;
    }
    accept();
}
