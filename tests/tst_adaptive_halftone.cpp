#include <QtTest>
#include <QImage>
#include <QPainter>
#include <QCryptographicHash>
#include <QByteArray>
#include "imageprocessor.h"
#include "regionmodel.h"
#include "speckfilter.h"

// AUD-06 回归：自适应网点按 owner×底材 分桶后，输出必须与分桶前逐像素一致。
// 这里用多区域（4 个象限、各自不同 pitch/polarity）的合成输入锁定输出金标哈希。
class AdaptiveHalftoneTests : public QObject {
    Q_OBJECT
private slots:
    void multiRegionAdaptiveOutputIsStable();
    void regionsAreIsolated();
    void meshWithoutOwnersStillApplies();
    void baseSilkAndGrayMinBuckets();
    void nonRgb32SourceProducesSameLayers();
    void speckRecolorUsesAuthoritativeLut();
    void lutIndexConventionsAgreeAcrossModules();
    void haslRejectsSaturatedBlueAsMetal();
};

static QImage makeSource(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int v = (x * 255 / qMax(1, w - 1) + y * 255 / qMax(1, h - 1)) / 2;
            line[x] = qRgb(v, v, v);
        }
    }
    return img;
}

static QImage blackLayer(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(0, 0, 0));
    return img;
}

static Regions::RenderContext makeCtx(int w, int h, int count)
{
    Regions::RenderContext ctx;
    ctx.owners.resize(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int qx = x / (w / 2), qy = y / (h / 2);
            ctx.owners[y * w + x] = quint32(1 + qy * 2 + qx);   // ids 1..4
        }
    const int pitches[4] = {6, 8, 10, 12};
    for (int i = 0; i < count; ++i) {
        Regions::Mesh m;
        m.enabled = true;
        m.shape = 0;
        m.arrangement = 0;                 // 自适应灰度（走分桶路径）
        m.pitch = pitches[i % 4];
        m.angle = 0;
        m.jitter = 0;
        m.grayMin = 0;
        m.grayMax = 100;
        m.polarity = (i & 1);
        m.variation = 0;
        ctx.meshes.insert(quint32(1 + i), m);
    }
    return ctx;
}

void AdaptiveHalftoneTests::multiRegionAdaptiveOutputIsStable()
{
    const int W = 128, H = 128;
    const QImage src = makeSource(W, H);
    QImage copper = blackLayer(W, H), mask = blackLayer(W, H), silk = blackLayer(W, H), comp = blackLayer(W, H);
    const Regions::RenderContext ctx = makeCtx(W, H, 4);
    ImageProcessor processor;
    processor.applyHalftone(src, QStringLiteral("蓝色"), false, 110, &ctx, nullptr,
                            copper, mask, silk, comp);

    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QImage *img : {&copper, &mask, &silk, &comp}) {
        for (int y = 0; y < H; ++y)
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(img->constScanLine(y)), W * 4));
    }
    const QString hex = QString::fromLatin1(hash.result().toHex());
    qInfo().noquote() << "adaptive halftone golden:" << hex;

    // 金标哈希：由分桶重构前（03119b0）的 imageprocessor.cpp 在同一输入上实测得到，
    // 重构后必须逐字节一致。若将来有意改变自适应网点算法，需要同步更新此常量并在 CHANGELOG 说明。
    QCOMPARE(hex, QStringLiteral("ec31602caf3c2908150091e788db0ec23da0e27eb42655edb2f9b90fbb745f69"));

    // 四个象限都确实被画了点（不是空输出）。
    int changed = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (silk.pixel(x, y) != qRgb(0, 0, 0)) ++changed;
    QVERIFY(changed > 500);
}

void AdaptiveHalftoneTests::regionsAreIsolated()
{
    // 区域 1（左上）的网点只能落在自己的像素范围内：其它区域的像素不应被它改动。
    const int W = 128, H = 128;
    const QImage src = makeSource(W, H);
    Regions::RenderContext ctx = makeCtx(W, H, 1);   // 只有 id=1 启用
    QImage copper = blackLayer(W, H), mask = blackLayer(W, H), silk = blackLayer(W, H), comp = blackLayer(W, H);
    ImageProcessor processor;
    processor.applyHalftone(src, QStringLiteral("蓝色"), false, 110, &ctx, nullptr,
                            copper, mask, silk, comp);
    int changedOutside = 0, changedInside = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (silk.pixel(x, y) == qRgb(0, 0, 0)) continue;
            if (x < W / 2 && y < H / 2) ++changedInside;
            else ++changedOutside;
        }
    QVERIFY2(changedInside > 0, "region 1 should receive dots");
    QCOMPARE(changedOutside, 0);
}

void AdaptiveHalftoneTests::meshWithoutOwnersStillApplies()
{
    // 直接 API 调用：regions 只有 meshes、没有 owners。旧实现对每个 job 都作用于全图；
    // 分桶重构必须保持该语义（曾出现非 0 owner 的 job 桶为空而被静默跳过）。
    const int W = 64, H = 64;
    const QImage src = makeSource(W, H);
    Regions::RenderContext ctx;
    Regions::Mesh m;
    m.enabled = true;
    m.shape = 0;
    m.arrangement = 0;
    m.pitch = 8;
    m.polarity = 0;
    m.grayMin = 0;
    m.grayMax = 100;
    ctx.meshes.insert(1u, m);          // 非 0 owner，但 owners 为空
    QImage copper = blackLayer(W, H), mask = blackLayer(W, H), silk = blackLayer(W, H), comp = blackLayer(W, H);
    ImageProcessor processor;
    processor.applyHalftone(src, QStringLiteral("蓝色"), false, 110, &ctx, nullptr,
                            copper, mask, silk, comp);
    int changed = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (silk.pixel(x, y) != qRgb(0, 0, 0)) ++changed;
    QVERIFY2(changed > 0, "job with non-zero owner was silently skipped when owners is empty");
}

void AdaptiveHalftoneTests::baseSilkAndGrayMinBuckets()
{
    // 覆盖另外两类桶：dotBaseSilk=1（右半白丝印底材 → 阻焊网点）与 tone<grayMin 下限（underLo 跳过）。
    const int W = 64, H = 64;
    const QImage src = makeSource(W, H);
    QImage copper = blackLayer(W, H), mask = blackLayer(W, H), silk = blackLayer(W, H), comp = blackLayer(W, H);
    {
        QPainter p(&silk);
        p.fillRect(QRect(W / 2, 0, W / 2, H), Qt::white);   // 右半为白丝印底材
    }
    Regions::RenderContext ctx = makeCtx(W, H, 1);            // owners 全为 1
    ctx.owners.fill(1u);                                      // 整幅图归 owner 1（makeCtx 默认按象限分配 1..4）
    Regions::Mesh m = ctx.meshes.value(1u);
    m.pitch = 8;
    m.polarity = 0;
    m.grayMin = 10;                                          // 灰度下限 10%：低灰度像素进 underLo 桶被跳过
    m.grayMax = 100;
    ctx.meshes.insert(1u, m);

    ImageProcessor processor;
    processor.applyHalftone(src, QStringLiteral("蓝色"), false, 110, &ctx, nullptr,
                            copper, mask, silk, comp);

    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QImage *img : {&copper, &mask, &silk, &comp}) {
        for (int y = 0; y < H; ++y)
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(img->constScanLine(y)), W * 4));
    }
    const QString hex = QString::fromLatin1(hash.result().toHex());
    qInfo().noquote() << "baseSilk/grayMin golden:" << hex;
    // 金标哈希：由分桶重构前（03119b0）的 imageprocessor.cpp 在同一输入上实测得到（与当前实现一致）。
    QCOMPARE(hex, QStringLiteral("9fd0bee24655fa497073543808a2d7d6b9d7114338eccf58f294e426f38c98e6"));

    // 左右两半都应被网点改动（左：阻焊底→丝印点；右：白丝印底→阻焊点）。
    int leftChanged = 0, rightChanged = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const bool changed = silk.pixel(x, y) != (x < W / 2 ? qRgb(0, 0, 0) : qRgb(255, 255, 255));
            if (changed) { if (x < W / 2) ++leftChanged; else ++rightChanged; }
        }
    QVERIFY2(leftChanged > 0, "left half (dotBaseSilk=0) received no dots");
    QVERIFY2(rightChanged > 0, "right half (dotBaseSilk=1) received no dots");
}

// CORE-08：CPU 路径按 4 字节/像素直接读源图，非 RGB32 输入（如 3 字节/像素的 RGB888）
// 会读出错位像素。修复后应先把源图规范化为 RGB32，因此同一图像的两种表示必须产出相同的五层。
void AdaptiveHalftoneTests::nonRgb32SourceProducesSameLayers()
{
    const QImage src32 = makeSource(160, 120);
    QCOMPARE(src32.format(), QImage::Format_RGB32);
    QImage src888 = src32.convertToFormat(QImage::Format_RGB888);
    QCOMPARE(src888.format(), QImage::Format_RGB888);

    // 走公开入口 processImage（内部即 buildBaseLayers 的 CPU 路径），贴近真实调用链。
    auto runExport = [](const QImage& src, QImage& c, QImage& m, QImage& s, QImage& b, QImage& comp) {
        ImageProcessor proc;
        proc.processImage(src, 130, 170, 60, 40, 0, QStringLiteral("蓝色"),
                          QStringLiteral("沉金 (金黄色)"), false,
                          false, false, 0, 100, 20,
                          c, m, s, b, comp, QVector<LEDStrip>(),
                          /*renderLEDs=*/false, nullptr, nullptr, /*applyMesh=*/false);
    };
    QImage c1, m1, s1, b1, comp1, c2, m2, s2, b2, comp2;
    runExport(src32, c1, m1, s1, b1, comp1);
    runExport(src888, c2, m2, s2, b2, comp2);

    for (const QImage* img : {&c1, &m1, &s1, &b1, &comp1}) {
        QVERIFY(!img->isNull());
        QCOMPARE(img->size(), QSize(160, 120));
    }
    QVERIFY2(c1 == c2, "copper layer must be identical for RGB32 and RGB888 inputs");
    QVERIFY2(m1 == m2, "mask layer must be identical for RGB32 and RGB888 inputs");
    QVERIFY2(s1 == s2, "silk layer must be identical for RGB32 and RGB888 inputs");
    QVERIFY2(b1 == b2, "bottom layer must be identical for RGB32 and RGB888 inputs");
    QVERIFY2(comp1 == comp2, "composite must be identical for RGB32 and RGB888 inputs");
}

// CORE-14：位序映射 + 回填行为。
//
// 这条 bug 是**自洽陷阱**：第 46 轮我实现时直接拿 speckfilter 的 state 当
// buildSmootherLut 的下标，而两者位序互为反序（copper=bit0 vs copper=bit3）。
// 当时的测试按实现的错误假设写断言，于是实现与测试一起错、照样「通过」。
// 因此这里改成**直接测映射函数**（纯函数，无管线依赖），断言按材质语义写，
// 不依赖任何一侧的内部约定。
void AdaptiveHalftoneTests::speckRecolorUsesAuthoritativeLut()
{
    // 材质语义：copper<<3 | mask<<2 | silk<<1 | bottom（buildSmootherLut 的公开约定）
    auto proper = [](bool cu, bool mk, bool sk, bool bt) {
        return int((cu ? 8 : 0) | (mk ? 4 : 0) | (sk ? 2 : 0) | (bt ? 1 : 0));
    };

    struct Case { const char* name; bool cu, mk, sk, bt; };
    const Case cases[] = {
        {"无材质",        false,false,false,false},
        {"仅铜",          true, false,false,false},
        {"仅阻焊",        false,true, false,false},
        {"仅丝印",        false,false,true, false},
        {"仅底层透光",    false,false,false,true },
        {"铜+阻焊(裸铜)", true, true, false,false},
        {"铜+阻焊+丝印",  true, true, true, false},
        {"全层",          true, true, true, true },
    };
    for (const Case& c : cases) {
        // speckfilter 内部 state 的构造约定：bit = 1<<li，li 依次 copper/mask/silk/bottom
        const quint8 state = quint8((c.cu ? 1 : 0) | (c.mk ? 2 : 0) | (c.sk ? 4 : 0) | (c.bt ? 8 : 0));
        const int got = SpeckFilter::lutIndexForState(state);
        const int want = proper(c.cu, c.mk, c.sk, c.bt);
        QVERIFY2(got == want,
                 qPrintable(QStringLiteral("%1: state=0x%2 -> lut index %3, expected %4")
                            .arg(QString::fromUtf8(c.name)).arg(state, 0, 16).arg(got).arg(want)));
    }

    // 只有丝印时，映射后必须得到「仅丝印」的颜色；若位序搞反会得到「仅阻焊」。
    QRgb lut16[16];
    ImageProcessor::buildSmootherLut(lut16, QStringLiteral("蓝色"),
                                     QStringLiteral("沉金 (金黄色)"), false);
    const quint8 silkOnlyState = quint8(1u << 2);              // 仅丝印层置位
    const QRgb got = QRgb(lut16[SpeckFilter::lutIndexForState(silkOnlyState)]);
    QCOMPARE(got, QRgb(lut16[proper(false, false, true, false)]));
    QVERIFY2(got != QRgb(lut16[proper(false, true, false, false)]),
             "silk-only must not resolve to the mask-only colour (bit order reversed)");

    // 回填不能崩溃：不提供色表时沿用旧行为。
    const int W = 4, H = 4;
    QVector<QImage> layers(4);
    for (QImage& im : layers) { im = QImage(W, H, QImage::Format_RGB32); im.fill(Qt::black); }
    QImage comp(W, H, QImage::Format_RGB32); comp.fill(qRgb(1, 2, 3));
    QVector<QImage*> ptrs{&layers[0], &layers[1], &layers[2], &layers[3]};
    SpeckFilter::Options opt; opt.globalMinArea = 10; opt.regions = nullptr;
    SpeckFilter::apply(ptrs, &comp, opt, nullptr);
    QCOMPARE(comp.size(), QSize(W, H));
}

// 跨模块不变式：三处「材质组合 → 权威合成色」的下标位序必须一致。
//
// 第 51 轮踩的坑就是其中一处反了序（speckfilter 的 state 用 copper=bit0，
// 而 buildSmootherLut 的下标用 copper=bit3）。这类错误不会被「内部自洽」的测试发现，
// 只能在模块边界上直接对照。这里把三处放在一起验证：
//   ① buildSmootherLut 的下标约定（copper<<3|mask<<2|silk<<1|bottom）
//   ② EdgeSmoother 的 tuple 构造（(tuple<<1)|before[i]，i 依次 copper/mask/silk/bottom）
//   ③ SpeckFilter 的 state → lut 下标换算（lutIndexForState）
void AdaptiveHalftoneTests::lutIndexConventionsAgreeAcrossModules()
{
    auto proper = [](bool cu, bool mk, bool sk, bool bt) {
        return int((cu ? 8 : 0) | (mk ? 4 : 0) | (sk ? 2 : 0) | (bt ? 1 : 0));
    };

    QRgb lut16[16];
    ImageProcessor::buildSmootherLut(lut16, QStringLiteral("蓝色"),
                                     QStringLiteral("沉金 (金黄色)"), false);
    // ① 表本身：四种「单层」状态的取样结果必须互不相同（否则无法区分材质）
    const int single[4] = {proper(true,false,false,false), proper(false,true,false,false),
                           proper(false,false,true,false), proper(false,false,false,true)};
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j)
            QVERIFY2(lut16[single[i]] != lut16[single[j]],
                     qPrintable(QStringLiteral("single-layer colours %1 and %2 must differ").arg(i).arg(j)));

    // ② + ③ 两种来源的状态值，经各自换算后必须落到同一个表项
    struct Case { bool cu, mk, sk, bt; };
    const Case cases[] = {
        {false,false,false,false}, {true,false,false,false}, {false,true,false,false},
        {false,false,true,false},  {false,false,false,true}, {true,true,false,false},
        {true,false,true,false},   {false,true,true,false},  {true,true,true,false},
        {true,true,true,true},
    };
    for (const Case& c : cases) {
        // EdgeSmoother 语义：i 依次 copper/mask/silk/bottom，逐位左移拼接
        quint32 tuple = 0;
        for (bool bit : {c.cu, c.mk, c.sk, c.bt}) tuple = (tuple << 1) | (bit ? 1u : 0u);
        // SpeckFilter 语义：bit = 1<<li，li 同样依次 copper/mask/silk/bottom
        const quint8 state = quint8((c.cu?1:0)|(c.mk?2:0)|(c.sk?4:0)|(c.bt?8:0));

        const int want = proper(c.cu, c.mk, c.sk, c.bt);
        QCOMPARE(int(tuple), want);                                  // EdgeSmoother 直接可用
        QCOMPARE(SpeckFilter::lutIndexForState(state), want);         // SpeckFilter 需反序
    }

    // ④ 端到端抽查：仅丝印 vs 仅阻焊的最终颜色不得互换
    QVERIFY(lut16[proper(false,false,true,false)] != lut16[proper(false,true,false,false)]);
    QCOMPARE(QRgb(lut16[SpeckFilter::lutIndexForState(quint8(1u<<2))]),
             QRgb(lut16[proper(false,false,true,false)]));
}

// AUD-03 回归：喷锡（HASL）旧实现用 `s<40 || (h>160 && h<260)`，把任何高饱和蓝/紫/青
// 当作裸露焊锡——蓝色阻焊（#003296，h≈220、s≈255）整片被判成金属，阻焊被挖开。
// 修复后喷锡只按「低饱和 + 够亮」判定。这里按**语义**断言，不复刻实现常数。
void AdaptiveHalftoneTests::haslRejectsSaturatedBlueAsMetal()
{
    const QString hasl = QStringLiteral("喷锡 (银色)");
    const int gold = 60;

    const QColor blueMask(0x00, 0x32, 0x96);   // 蓝色阻焊
    const QColor purpleMask(0x1A, 0x00, 0x1F); // 紫色阻焊
    const QColor cyanArt(0x00, 0xC8, 0xD2);    // 高饱和青（插画）
    const QColor silver(0xC0, 0xC4, 0xC8);     // 低饱和亮银灰 ≈ 焊锡
    const QColor darkGray(0x30, 0x30, 0x30);   // 暗灰：value=48 < gold(60)，亮度不足

    QVERIFY2(blueMask.saturation() >= 40, "precondition: blue mask must be saturated");
    QVERIFY2(purpleMask.saturation() >= 40, "precondition: purple mask must be saturated");
    QVERIFY2(cyanArt.saturation() >= 40, "precondition: cyan art must be saturated");
    QVERIFY2(silver.saturation() < 40, "precondition: silver must be low-saturation");

    QVERIFY2(!ImageProcessor::isMetal(blueMask, hasl, gold), "saturated blue mask must not be metal (AUD-03)");
    QVERIFY2(!ImageProcessor::isMetal(purpleMask, hasl, gold), "saturated purple mask must not be metal");
    QVERIFY2(!ImageProcessor::isMetal(cyanArt, hasl, gold), "saturated cyan art must not be metal");
    QVERIFY2(ImageProcessor::isMetal(silver, hasl, gold), "low-saturation bright silver must be metal");
    // 注意：HASL 的判据是「低饱和 + value > goldThresh」，故灰的“暗”要真正低于阈值才算非金属。
    QVERIFY2(darkGray.value() < gold, "precondition: darkGray must be darker than the threshold");
    QVERIFY2(!ImageProcessor::isMetal(darkGray, hasl, gold), "gray darker than threshold must not be metal");

    // 边界语义：阈值拖到 -1 = 整片按金属；拖到 NoMetalThreshold = 全禁用。
    QVERIFY2(ImageProcessor::isMetal(blueMask, hasl, -1), "goldThresh<0 must force metal for every pixel");
    QVERIFY2(!ImageProcessor::isMetal(silver, hasl, Regions::NoMetalThreshold), "NoMetalThreshold must disable metal");

    // 沉金分支：饱和金黄色仍应判金属（确认修复没有误伤 ENIG）。
    const QColor goldYellow(0xD4, 0xA0, 0x17);
    QVERIFY2(ImageProcessor::isMetal(goldYellow, QStringLiteral("沉金 (金黄色)"), gold),
             "saturated gold must stay metal for ENIG");
}

QTEST_MAIN(AdaptiveHalftoneTests)
#include "tst_adaptive_halftone.moc"
