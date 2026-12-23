#ifndef PCB3DPREVIEWWIDGET_H
#define PCB3DPREVIEWWIDGET_H

#include <QtGlobal>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtOpenGLWidgets/QOpenGLWidget>
#else
#include <QOpenGLWidget>
#endif

#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QOpenGLVertexArrayObject>
#include <QColor>
#include <QImage>
#include <QMatrix4x4>
#include <QPoint>
#include <QVector2D>
#include <QVector3D>
#include "boardshape.h"
#include "backlightassembly.h"

class QVariantAnimation;

/**
 * @brief 3D PCB 物理仿真预览控件
 *
 * 使用单块水密 1.6mm FR4 PCB 几何体 + 真实 PCB 叠层高度场（1oz=35um 铜厚、阻焊、丝印）
 * 与切线空间微视差（防穿模、防断裂）+ Cook-Torrance GGX 金属 PBR（沉金 / OSP / 喷锡）。
 */
class Pcb3DPreviewWidget : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT

public:
    enum class SurfaceFinish {
        ENIG = 0, // 沉金（高反射镜面金）
        HASL = 1, // 喷锡（银亮微波纹）
        OSP  = 2  // OSP（暖玫瑰金丝光）
    };

    struct FaceInput {
        QImage albedo;          // 2D 合成色（彩色丝印模式下非金属区为原图色彩）
        QImage copperMask;      // 未反色：白(>128)=有铜
        QImage maskOpenMask;    // 未反色：白(>128)=阻焊开窗（无阻焊）
        QImage silkMask;        // 未反色：白(>128)=普通丝印（彩色丝印模式下忽略）
        QImage emissiveGlow;    // 可选：透光模式下由 LED 产生的自发光贴图（纯黑表示无）
        bool colorSilk = false; // true=彩色丝印（非裸露金属处为 UV 彩色油墨覆层）
        bool isBacklitBack = false; // true=透光艺术画背面（仅底阻焊 + 裸露 FR4 开窗 + LED 透光）
        bool mirrorU = false;   // true=水平镜像 U（使透光背面与正面像素一一正对）
        QSize artSize;          // 可选：原图画作区尺寸（启用外置挂耳扩边时用于精确解析板框坐标）
        bool valid = false;
    };

    struct LedStrip3D {
        QPointF startNorm; // normalized [0..1] in front image space
        QPointF endNorm;   // normalized [0..1] in front image space
        QColor color;
        bool isPoint = false;
        int filamentLengthMm = 0; // 26 / 38 / 53 (0 = free strip)
        int smdPackage = 1;       // 0=0603, 1=0805, 2=2835
    };

    struct LightingSettings {
        // --- 1. 直接光源（三点布光） ---
        int keyIntensityPct = 100;      // 0..200 主光亮度 (%)
        int fillIntensityPct = 100;     // 0..200 补光亮度 (%)
        int rimIntensityPct = 100;      // 0..200 轮廓光亮度 (%)
        int lightAzimuthDeg = 32;       // -180..180 主光水平角度 (°)
        int lightElevationDeg = 42;     // 5..85 主光俯仰高度 (°)
        int colorTempK = 5800;          // 2700..9000 主光色温 (K)

        // --- 2. 环境光与影棚 IBL ---
        int ambientIntensityPct = 100;  // 0..200 环境漫射亮度 (%)
        int envIntensityPct = 100;      // 0..200 环境反射强度 / Studio IBL (%)
        int envRotationDeg = 0;         // -180..180 影棚柔光箱旋转 (°)
        int ambientTempK = 6400;        // 3000..9000 环境光色温 (K)

        // --- 3. 各层物理材质反射率与光滑度 ---
        int metalReflectPct = 100;      // 0..200 裸露金属层（沉金/喷锡/OSP）反射率 (%)
        int metalGlossPct = 82;         // 0..100 裸露金属层光滑度 (%)
        int maskReflectPct = 100;       // 0..200 阻焊油墨层反射率 (%)
        int maskGlossPct = 72;          // 0..100 阻焊油墨层光滑度 (%)
        int silkReflectPct = 100;       // 0..200 丝印层（普通/彩色丝印）反射率 (%)
        int silkGlossPct = 55;          // 0..100 丝印层光滑度 (%)
        int bareReflectPct = 100;       // 0..200 裸露基材层（FR-4）反射率 (%)
        int bareGlossPct = 32;          // 0..100 裸露基材层光滑度 (%)

        // --- 4. 背面 LED 透光与全局渲染 ---
        int ledBacklightGainPct = 150;  // 50..300 背面 LED 透光亮度 (%)
        bool autoDimOnLed = true;       // 点亮背面 LED 时自动压暗环境光，使正面透光更醒目
        int autoDimLevelPct = 36;       // 10..90 自动压暗后保留的环境光比例 (%)
        int exposurePct = 100;          // 50..200 全局渲染曝光 (%)
        int reliefStrengthPct = 100;    // 0..200 35μm 铜厚微起伏强度 (%)
        int bgBrightnessPct = 100;      // 0..200 3D 背景亮度 (%)

        bool operator==(const LightingSettings& o) const {
            return keyIntensityPct == o.keyIntensityPct
                && fillIntensityPct == o.fillIntensityPct
                && rimIntensityPct == o.rimIntensityPct
                && lightAzimuthDeg == o.lightAzimuthDeg
                && lightElevationDeg == o.lightElevationDeg
                && colorTempK == o.colorTempK
                && ambientIntensityPct == o.ambientIntensityPct
                && envIntensityPct == o.envIntensityPct
                && envRotationDeg == o.envRotationDeg
                && ambientTempK == o.ambientTempK
                && metalReflectPct == o.metalReflectPct
                && metalGlossPct == o.metalGlossPct
                && maskReflectPct == o.maskReflectPct
                && maskGlossPct == o.maskGlossPct
                && silkReflectPct == o.silkReflectPct
                && silkGlossPct == o.silkGlossPct
                && bareReflectPct == o.bareReflectPct
                && bareGlossPct == o.bareGlossPct
                && ledBacklightGainPct == o.ledBacklightGainPct
                && autoDimOnLed == o.autoDimOnLed
                && autoDimLevelPct == o.autoDimLevelPct
                && exposurePct == o.exposurePct
                && reliefStrengthPct == o.reliefStrengthPct
                && bgBrightnessPct == o.bgBrightnessPct;
        }
        bool operator!=(const LightingSettings& o) const { return !(*this == o); }
    };

    explicit Pcb3DPreviewWidget(QWidget *parent = nullptr);
    ~Pcb3DPreviewWidget() override;

    void setBoardData(
        const FaceInput& front,
        const FaceInput& back,
        SurfaceFinish finish,
        const QColor& maskColor,
        const QColor& metalColor,
        const QColor& bareSubstrateColor,
        bool smoothSampling,
        const BoardShapeConfig& boardShape = BoardShapeConfig());

    void setBackLedStrips(const QVector<LedStrip3D>& strips);
    int backLedStripCount() const { return m_ledStrips3D.size(); }

    void setBacklightAssembly(const BacklightAssemblyConfig& cfg,
                              const QVector<QPointF>& standoffPositionsNorm);
    bool isBacklightAssemblyRendered() const { return m_assembly.enabled && m_assembly.showDriverBoardIn3D; }

    void setLightingSettings(const LightingSettings& settings);
    LightingSettings lightingSettings() const;

    void clearBoard();

signals:
    void userCameraAdjusted();
    void lightingSettingsChanged();

public:

    // 视角快捷切换（带平滑过渡动画）
    void animateToFront();
    void animateToBack();
    void resetCamera(bool animate = true);

    // 直接设置相机参数（供测试/自动化使用）
    void setCameraAngles(float yawDeg, float pitchDeg, float distance, const QVector2D& pan = QVector2D(0.0f, 0.0f));
    float yaw() const { return m_yaw; }
    float pitch() const { return m_pitch; }
    float distance() const { return m_distance; }
    bool hasBoard() const { return m_hasBoard; }

    // 允许外部设置占位提示文案（随语言切换）
    void setEmptyText(const QString& text);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    struct FaceGpuData {
        QImage albedoCpu;   // RGBA8, ready for GL upload
        QImage matCpu;      // RGBA8: R=materialClass, G=smoothedHeight(0..80um), B=hasCopper, A=emissiveStrength
        QImage emissiveCpu; // RGBA8: RGB=LED glow color
        GLuint albedoTex = 0;
        GLuint matTex = 0;
        GLuint emissiveTex = 0;
        QSize texSize;
        bool colorSilk = false;
        bool dirty = false;
    };

    void cleanupGL();
    void buildBoardGeometry();
    void buildLedStripsGeometry();
    void uploadFaceTexturesIfNeeded(FaceGpuData& face);
    void prepareFaceCpuTextures(const FaceInput& input, FaceGpuData& dst, bool isBackFace);
    void updateTextureFiltering(GLuint tex, bool smooth);
    void startCameraAnimation(float targetYaw, float targetPitch, float targetDist, const QVector2D& targetPan);

    bool m_glInitialized = false;
    bool m_glFailed = false;
    bool m_hasBoard = false;
    bool m_smoothSampling = true;
    QString m_emptyText;
    QString m_glErrorText;

    SurfaceFinish m_finish = SurfaceFinish::ENIG;
    QColor m_maskColor = QColor(0, 50, 150);
    QColor m_metalColor = QColor(240, 217, 140);
    QColor m_bareColor = QColor(153, 187, 119);

    float m_aspect = 1.0f; // width / height
    float m_halfW = 1.0f;
    float m_halfH = 1.0f;
    float m_halfT = 0.016f; // 1.6mm board relative to ~100mm long edge (2.0 world units)
    QSize m_artSize;
    BoardShapeConfig m_boardShape;

    int m_frontStart = 0;
    int m_frontCount = 0;
    int m_backStart = 0;
    int m_backCount = 0;
    int m_outerEdgeStart = 0;
    int m_outerEdgeCount = 0;
    int m_holeWallStart = 0;
    int m_holeWallCount = 0;

    FaceGpuData m_frontFace;
    FaceGpuData m_backFace;

    // Camera orbit state
    float m_yaw = 18.0f;      // degrees around Y (0=front, 180=back)
    float m_pitch = -14.0f;   // degrees around X
    float m_distance = 3.15f; // smaller = closer zoom (supports macro zoom down to 0.28!)
    QVector2D m_pan{0.0f, 0.0f};
    float m_lightAzimuth = 32.0f;
    float m_lightElevation = 42.0f;
    LightingSettings m_lighting;

    bool m_draggingOrbit = false;
    bool m_draggingPan = false;
    bool m_draggingLight = false;
    QPoint m_lastMousePos;
    QVariantAnimation *m_cameraAnim = nullptr;

    // OpenGL objects
    QOpenGLShaderProgram *m_faceProgram = nullptr;
    QOpenGLShaderProgram *m_edgeProgram = nullptr;
    QOpenGLShaderProgram *m_ledProgram = nullptr;
    QOpenGLShaderProgram *m_bgProgram = nullptr;
    QOpenGLVertexArrayObject m_vao;
    QOpenGLBuffer m_vbo{QOpenGLBuffer::VertexBuffer};
    QOpenGLVertexArrayObject m_ledVao;
    QOpenGLBuffer m_ledVbo{QOpenGLBuffer::VertexBuffer};
    int m_ledVertexCount = 0;
    QVector<LedStrip3D> m_ledStrips3D;
    BacklightAssemblyConfig m_assembly;
    QVector<QPointF> m_standoffPositionsNorm;
    QVector<QVector2D> m_cachedOuterPts2D;
    QVector<QVector2D> m_cachedFaceTris2D;
    bool m_ledGeometryDirty = false;
    QOpenGLVertexArrayObject m_bgVao;
    QOpenGLBuffer m_bgVbo{QOpenGLBuffer::VertexBuffer};
    bool m_geometryDirty = true;
};

#endif // PCB3DPREVIEWWIDGET_H
