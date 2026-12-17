#include "mainwindow.h"
#include "pcb3dpreviewwidget.h"
#include "tutorialguide.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>

void MainWindow::setupTutorial()
{
    if (m_tutorial) return;

    m_tutorial = new TutorialGuideController(this, m_leftPanelWidget, m_controlScroll, this);

    connect(m_tutorial, &TutorialGuideController::closed, this, [this](bool) {
        if (m_tutorialLockBasicMode) {
            m_tutorialLockBasicMode = false;
            updateModeUIState();
        }
    });

    // 仅用于“非开关型”分组（如基础参数、板框外形、图纸操作）的安全展开
    m_tutorial->setExpandGroupCallback([this](QGroupBox* group) {
        if (!group || !m_collapsibleGroups.contains(group)) return;
        if (m_groupToggleCheckbox.contains(group)) return; // 开关型分组不自动强开，交由用户操作达标
        QWidget* content = m_collapsibleGroups.value(group);
        if (content && content->isHidden()) {
            toggleContent(content, true);
        }
    });

    // 记录用户在引导过程中的真实交互动作（供基础教程与彩色双面教程各步骤达标检测使用）
    if (m_pcb3dWidget) {
        connect(m_pcb3dWidget, &Pcb3DPreviewWidget::userCameraAdjusted, this, [this]() {
            if (!m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("preview_tools") || sid == QStringLiteral("ds_3d_preview")) {
                m_tut.visited3D = true;
                m_tut.adjusted3DCamera = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("edge_ops")) {
                const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
                const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
                if (edgeOn && metalOn) {
                    m_tut.rotated3DAfterEdge = true;
                    m_tutorial->refreshGeometryAndStatus();
                }
            } else if (sid == QStringLiteral("ds_front_edge") && m_previewSide == BoardSide::Front) {
                const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
                const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
                if (edgeOn && metalOn) {
                    m_tut.rotated3DAfterEdgeSide[0] = true;
                    m_tutorial->refreshGeometryAndStatus();
                }
            } else if (sid == QStringLiteral("ds_back_edge") && m_previewSide == BoardSide::Back) {
                const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
                const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
                if (edgeOn && metalOn) {
                    m_tut.rotated3DAfterEdgeSide[1] = true;
                    m_tutorial->refreshGeometryAndStatus();
                }
            }
        });
    }
    if (combo_maskColor) {
        connect(combo_maskColor, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            if (m_tutorial->currentStepId() == QStringLiteral("mask_finish")) {
                m_tut.changedMaskColor = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (combo_surfaceFinish) {
        connect(combo_surfaceFinish, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            if (m_tutorial->currentStepId() == QStringLiteral("mask_finish")) {
                m_tut.changedSurfaceFinish = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_gold) {
        connect(s_gold, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("basic_thresholds")) {
                m_tut.tunedGold = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_front_metal") && m_previewSide == BoardSide::Front) {
                m_tut.tunedGoldSide[0] = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_back_metal") && m_previewSide == BoardSide::Back) {
                m_tut.tunedGoldSide[1] = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_silk) {
        connect(s_silk, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            if (m_tutorial->currentStepId() == QStringLiteral("basic_thresholds")) {
                m_tut.tunedSilk = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_trans) {
        connect(s_trans, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("basic_thresholds") || sid == QStringLiteral("backlit_trans")) {
                m_tut.tunedTrans = true;
                if (m_previewSide == BoardSide::Back) {
                    m_tut.visitedBackForTrans = true;
                    m_tut.tunedTransOnBack = true;
                }
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_copperDepth) {
        connect(s_copperDepth, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("copper_depth") && m_previewSide == BoardSide::Front) {
                m_tut.tunedCopperDepth = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_front_copper") && m_previewSide == BoardSide::Front) {
                m_tut.tunedCopperDepthSide[0] = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_back_copper") && m_previewSide == BoardSide::Back) {
                m_tut.tunedCopperDepthSide[1] = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_edgeThresh) {
        connect(s_edgeThresh, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("edge_ops")) {
                m_tut.tunedEdgeStrong = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_front_edge") && m_previewSide == BoardSide::Front) {
                m_tut.tunedEdgeStrongSide[0] = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_back_edge") && m_previewSide == BoardSide::Back) {
                m_tut.tunedEdgeStrongSide[1] = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_edgeThreshMax) {
        connect(s_edgeThreshMax, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("edge_ops")) {
                m_tut.tunedEdgeWeak = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_front_edge") && m_previewSide == BoardSide::Front) {
                m_tut.tunedEdgeWeakSide[0] = true;
                m_tutorial->refreshGeometryAndStatus();
            } else if (sid == QStringLiteral("ds_back_edge") && m_previewSide == BoardSide::Back) {
                m_tut.tunedEdgeWeakSide[1] = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (s_cornerRadius) {
        connect(s_cornerRadius, &QSlider::valueChanged, this, [this](int) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            if (m_tutorial->currentStepId() == QStringLiteral("board_shape")) {
                m_tut.tunedCornerRadius = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (check_holeEnable) {
        connect(check_holeEnable, &QCheckBox::toggled, this, [this](bool) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            const QString sid = m_tutorial->currentStepId();
            if (sid == QStringLiteral("board_shape") || sid == QStringLiteral("ds_keyhole")) {
                m_tut.toggledKeyhole = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }
    if (combo_holePreset) {
        connect(combo_holePreset, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (m_isApplyingArgs || !m_tutorial || !m_tutorial->isActive()) return;
            if (m_tutorial->currentStepId() == QStringLiteral("ds_keyhole") && idx != m_tut.initialHolePreset) {
                m_tut.changedHolePreset = true;
                m_tutorial->refreshGeometryAndStatus();
            }
        });
    }

    m_tutorial->setSteps(buildBasicTutorialSteps());
}

QVector<TutorialStep> MainWindow::buildBasicTutorialSteps()
{

    auto sliderWithLabel = [](QSlider* s) -> QVector<QWidget*> {
        QVector<QWidget*> out;
        if (!s) return out;
        if (QLabel* lbl = s->property("valueLabel").value<QLabel*>()) {
            out.append(lbl);
        }
        out.append(s);
        return out;
    };

    auto enigStatusText = [this]() -> TutorialStep::LiveStatus {
        if (m_origin.isNull()) return {};
        if (!currentSurfaceFinishKey().contains(QStringLiteral("沉金"))) {
            return {
                TutorialStep::LiveStatus::Tone::Info,
                AppLang::tr("当前工艺：%1 · 阻焊：%2（非沉金工艺无 20% 面积限制）",
                            "Current finish: %1 · Mask: %2 (no 20% area cap for non-ENIG)")
                    .arg(combo_surfaceFinish ? combo_surfaceFinish->currentText() : QString(),
                         combo_maskColor ? combo_maskColor->currentText() : QString())
            };
        }
        if (m_enigTotalPixels == 0) {
            return {
                TutorialStep::LiveStatus::Tone::Info,
                AppLang::tr("当前工艺：沉金（正在统计沉金比例…）", "Current finish: ENIG (calculating exposed ratio...)")
            };
        }
        const double ratio = 100.0 * double(m_enigPixels) / double(m_enigTotalPixels);
        if (ratio > 20.0) {
            return {
                TutorialStep::LiveStatus::Tone::Warning,
                AppLang::tr("⚠ 当前沉金比例为 %1%（已超过 20% 建议上限，建议调高“金色/银色判定”阈值）",
                            "Warning: Current ENIG ratio is %1% (> 20% recommended cap; raise Gold/Silver threshold)")
                    .arg(ratio, 0, 'f', 2)
            };
        }
        return {
            TutorialStep::LiveStatus::Tone::Success,
            AppLang::tr("✓ 当前沉金比例为 %1%（安全范围 ≤ 20%）",
                        "Current ENIG ratio: %1% (safe, <= 20%)")
                .arg(ratio, 0, 'f', 2)
        };
    };

    QVector<TutorialStep> steps;

    // ------------------------------------------------------------------------
    // Step 1: 欢迎与调图总心法
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("welcome");
        st.dock = TutorialStep::DockHint::Center;
        st.keepPreviewBright = false;
        st.badgeText = []() { return AppLang::tr("总览", "Overview"); };
        st.menuTitleText = []() { return AppLang::tr("欢迎与调图心法", "Welcome & Core Principles"); };
        st.titleText = []() { return AppLang::tr("欢迎使用 PCB_lightgraph！新手调图心法", "Welcome to PCB_lightgraph! Core Workflow"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>这套交互式实战教程将带你一步步动手把插画/照片调成可制造的 <b>PCB 艺术画 / 灯光画</b>，熟悉每项核心工具的用法。</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>先看原图定方向</b>：先看清主体、主色调与轮廓复杂度，目标是在有限 PCB 配色下尽量还原原图、主体清楚简洁。</li>"
                "<li style='margin-bottom:4px;'><b>边调边看</b>：每动一个滑杆就观察左侧预览，不要连改几项再回头找问题。</li>"
                "<li><b>面与边双补充</b>：<b>过渡色（敷铜层较深阈值）</b>补「面」的层次，<b>金属描边</b>补「边」的轮廓——两者平衡画面才立得住！</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>This hands-on interactive walkthrough guides you step by step from any illustration to a manufacturable <b>PCB Art / LightGraph</b>.</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Study your image first</b>: note the subject, dominant color, and contour complexity.</li>"
                "<li style='margin-bottom:4px;'><b>Tune &amp; inspect continuously</b>: check the live preview after each adjustment.</li>"
                "<li><b>Balance faces &amp; edges</b>: <b>Copper Depth</b> adds tonal richness to flat areas, while <b>Metal Stroke</b> sharpens contours.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>实战模式说明：</b>本引导卡<b>完全不阻挡操作</b>，接下来每步都有明确的上手小指标，完成后自动解锁「下一步」（拖动顶部可挪动卡片，点「收起」看全图，随时也可点「跳过教程」）。",
                "<b>Hands-on Guide:</b> This card is <b>non-blocking</b>—each step includes practical check items that unlock Next once tried. Drag the header to move, Fold to inspect full art, or Skip anytime.");
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 2: 导入图片与选择模式（新版：透光/双面 + 普通/彩色丝印）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("import_mode");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("导入与模式", "Import & Mode"); };
        st.menuTitleText = []() { return AppLang::tr("导入图片与选择模式（透光/双面 · 彩丝印）", "Import & Modes (Backlit/Double · Color Silk)"); };
        st.titleText = []() { return AppLang::tr("第一步：导入图片并选择艺术画与丝印模式", "Step 1: Import Images & Choose Art / Silk Mode"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>点击高亮的「<b>导入图纸</b>」（或预览区居中的「<b>导入图片</b>」按钮），在弹窗中点击高亮的「<b>浏览...</b>」选择图片并调整裁剪边框（边框内不可含空白/透明），先了解两组模式：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>透光艺术画</b>：正面图案 + 背面阻焊开窗透光 + 背面立体灯条（适合灯光画/摆件）。</li>"
                "<li style='margin-bottom:4px;'><b>双面艺术画（新版）</b>：导入正面与背面两张图并<b>独立调参</b>，导出正反 6 层（无灯光）。</li>"
                "<li style='margin-bottom:4px;'><b>普通丝印</b>：传统白色丝印，支持丝印阈值、网点灰度与丝印描边。</li>"
                "<li><b>彩色丝印（新版）</b>：按导入原图彩色预览与出稿，自动<b>锁定沉金工艺</b>，所有普通丝印操作自动禁用。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Click the highlighted <b>Import Image</b> button (or the quick action below) and pick two modes:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Backlit Art</b>: front artwork + bottom translucent openings + rear LED strips.</li>"
                "<li style='margin-bottom:4px;'><b>Double-Sided Art (NEW)</b>: separate front &amp; back images with independent parameters (6 layers, no LEDs).</li>"
                "<li style='margin-bottom:4px;'><b>Normal Silkscreen</b>: monochrome white silkscreen with threshold, halftone mesh, and stroke.</li>"
                "<li><b>Color Silkscreen (NEW)</b>: full-color original image preview &amp; export, locks ENIG and disables monochrome silkscreen ops.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>随时可改：</b>导入之后，仍可在「基础参数：全局」顶部切换艺术画类型与丝印类型；双面模式下还可点「更换背面图...」单独替换背面图片。",
                "<b>Switch anytime:</b> You can change Art Type or Silkscreen Type later at the top of Basic Parameters, or click Replace Back Image in Double-Sided mode.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupActions; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_btnImport) out.append(m_btnImport);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isTutorialBasicModeLocked()) {
                return {
                    TutorialStep::LiveStatus::Tone::Info,
                    AppLang::tr("首次新手教程已锁定「透光艺术画 + 普通丝印」，带你完整演练所有核心步骤；完成或跳过后即可解锁双面与彩色丝印。",
                                "First-run tutorial locks mode to Backlit Art + Normal Silkscreen for full hands-on practice; Double-Sided & Color Silkscreen unlock once finished or skipped.")
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool loaded = !m_origin.isNull();
            return {{
                loaded
                    ? AppLang::tr("已导入图片（%1×%2）", "Image imported (%1x%2)").arg(m_origin.width()).arg(m_origin.height())
                    : AppLang::tr("导入一张用于调图的图片（或 .pcblg 工程）", "Import an image (or .pcblg project) to begin"),
                loaded,
                false
            }};
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            return {
                true,
                true,
                m_origin.isNull()
                    ? AppLang::tr("立即导入图片...", "Import Image Now...")
                    : AppLang::tr("重新导入图片...", "Import Another Image..."),
                [this]() { loadAndProcess(); }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 3: 3D 金属光泽预览、2D 正背面与分色核对（新版：需切 3D 并手动调视角）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("preview_tools");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("预览与核对", "Preview & Inspect"); };
        st.menuTitleText = []() { return AppLang::tr("3D 金属预览、2D 正背面与分色核对", "3D Metallic / 2D Front-Back & Inspection"); };
        st.titleText = []() { return AppLang::tr("善用 3D/2D 预览、正背面切换与分色检查", "Master 3D/2D Previews, Front/Back & Color Checks"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>3D 预览（新版）</b>：真实模拟沉金/喷锡/OSP 金属光泽与 <b>35 μm 铜厚微起伏</b>。<b>左键拖动旋转板体</b>，右键/中键平移，<b>滚轮放大</b>看微起伏，Shift+左键调光源，也可点上方「<b>3D 灯光/材质...</b>」（或「选项 → 3D 灯光与材质设置...」）精细调节三点光源、环境光/IBL、各层反射率与透光亮度。</li>"
                "<li style='margin-bottom:4px;'><b>2D 正面 / 背面切换（新版）</b>：透光模式下切到背面可核对透光开窗；双面模式下切到背面即进入<b>背面独立调参</b>。</li>"
                "<li style='margin-bottom:4px;'><b>单层生产图核对</b>：勾选右侧最底部的「<b>展开生产层预览</b>」，可同步查看线路/阻焊/丝印/底阻焊。</li>"
                "<li><b>5 色精准核对</b>：顶部「选项 → 抗锯齿显示」默认关闭（关闭时最多 5 色，所见即出稿配色）。</li>"
                "</ul>",
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>3D Preview (NEW)</b>: realistic ENIG/HASL/OSP metallic PBR luster and <b>35 um copper relief</b>. <b>Left-drag to orbit</b>, right/middle-drag to pan, <b>wheel to zoom</b>, Shift+Left to move light, or click <b>3D Light/Mat...</b> (Option → 3D Lighting &amp; Material Settings...) to tune three-point lighting, studio IBL, per-layer reflectance, and backlight gain.</li>"
                "<li style='margin-bottom:4px;'><b>2D Front / Back Switch (NEW)</b>: inspect backlit openings on Back, or edit back-side parameters independently in Double-Sided mode.</li>"
                "<li style='margin-bottom:4px;'><b>Layer Previews</b>: check <b>Show Layer Previews</b> at the bottom right to inspect individual layers.</li>"
                "<li><b>Exact 5-Color Check</b>: keep <b>Option → Antialiased Preview</b> OFF to verify exact discrete PCB colors.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>推荐习惯：</b>现在请先切到 <b>3D 预览</b> 并用鼠标拖动旋转或滚轮缩放体验一下立体质感；后续精调阈值与选区时可随时切回 <b>2D 预览</b>！",
                "<b>Try it now:</b> Switch to <b>3D Preview</b> and drag/zoom with your mouse to inspect the board in 3D; you can switch back to <b>2D Preview</b> anytime while tuning!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_previewToolbarWidget) out.append(m_previewToolbarWidget);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            if (m_previewMode == PreviewMode::Mode3D) m_tut.visited3D = true;
            return {
                {AppLang::tr("切换到「3D 预览」模式", "Switch to '3D Preview' mode"), m_tut.visited3D, false},
                {AppLang::tr("在 3D 预览区手动拖动或滚轮调整一次视角", "Manually drag or scroll in the 3D viewport to adjust the camera"), m_tut.adjusted3DCamera, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool is3D = (m_previewMode == PreviewMode::Mode3D);
            return {
                true,
                true,
                is3D ? AppLang::tr("切回 2D 预览", "Switch to 2D Preview")
                     : AppLang::tr("切换到 3D 预览", "Switch to 3D Preview"),
                [this, is3D]() { setPreviewMode(is3D ? PreviewMode::Mode2D : PreviewMode::Mode3D); }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 4: 选择阻焊颜色与表面处理工艺
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("mask_finish");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("配色与工艺", "Mask & Finish"); };
        st.menuTitleText = []() { return AppLang::tr("选择阻焊颜色与表面工艺", "Solder Mask Color & Surface Finish"); };
        st.titleText = []() { return AppLang::tr("选定板子底色：阻焊颜色与表面处理工艺", "Pick Board Palette: Solder Mask & Surface Finish"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>阻焊颜色</b>（蓝/黑/红/绿/白/黄/紫）：优先挑与原图主色调契合的颜色作为画面基底。</li>"
                "<li style='margin-bottom:4px;'><b>白主体避坑</b>：若原图主体偏白，建议优先选<b>黑色阻焊</b>——白色阻焊与白丝印反差小、处理逻辑不同，更适合熟练后人工微调。</li>"
                "<li><b>表面处理工艺</b>：无特殊风格需求推荐 <b>OSP（暖玫瑰金）</b> 或 <b>沉金（高光金色）</b>；偏冷银风格选 <b>喷锡（银色）</b>。<b>彩色丝印模式会自动锁定沉金</b>。</li>"
                "</ul>",
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Solder Mask Color</b> (Blue/Black/Red/Green/White/Yellow/Purple): pick a base color that harmonizes with your artwork.</li>"
                "<li style='margin-bottom:4px;'><b>White-subject tip</b>: if the subject is mostly white, prefer <b>Black mask</b>—white mask has low contrast with white silkscreen.</li>"
                "<li><b>Surface Finish</b>: <b>OSP (Rose Gold)</b> or <b>ENIG (Gold)</b> work great for most art; pick <b>HASL (Silver)</b> for cool tones. <b>Color Silkscreen locks ENIG</b>.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>沉金红线提醒：</b>选择「沉金」工艺时，打板通常要求<b>沉金露铜面积不超过 20%</b>（留意左下角实时「沉金比例」）；选喷锡或 OSP 则不受 20% 限制！",
                "<b>ENIG Limit:</b> When using <b>ENIG</b>, fab houses typically cap exposed gold area at <b>≤ 20%</b> (watch the live ENIG Ratio at bottom-left). HASL and OSP have no cap.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_surfaceFinishLabel) out.append(m_surfaceFinishLabel);
            if (combo_surfaceFinish) out.append(combo_surfaceFinish);
            if (m_maskColorLabel) out.append(m_maskColorLabel);
            if (combo_maskColor) out.append(combo_maskColor);
            return out;
        };
        st.liveStatus = enigStatusText;
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool finishDone = m_tut.changedSurfaceFinish || isColorSilkMode();
            return {
                {isColorSilkMode()
                    ? AppLang::tr("表面处理工艺（彩色丝印已自动锁定沉金）", "Surface Finish (locked to ENIG in Color Silk)")
                    : AppLang::tr("尝试切换一次「表面处理工艺」（体验沉金/喷锡/OSP）", "Try switching 'Surface Finish' once (ENIG/HASL/OSP)"),
                 finishDone, false},
                {AppLang::tr("尝试切换一次「阻焊颜色」（挑选契合画面的底色）", "Try switching 'Solder Mask Color' once to match your art"),
                 m_tut.changedMaskColor, false}
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 5: 基础阈值：正面金属与丝印
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("basic_thresholds");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("正面阈值", "Front Thresholds"); };
        st.menuTitleText = []() { return AppLang::tr("基础阈值：正面金属与丝印", "Core Thresholds: Metal & Silkscreen"); };
        st.titleText = []() { return AppLang::tr("定好正面基调：金属与丝印阈值", "Set Front Balance: Metal & Silkscreen"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>金色/银色判定 (-1 ~ 360)</b>：控制金属光泽区域范围。拉到 <code>-1</code> 全图开窗铺铜；拉到 <code>360</code> 全图无金属。</li>"
                "<li><b>丝印阈值 (-1 ~ 256)</b>：边拖边看正面预览，直到白色丝印既交代亮部细节、又不连成死白一块（<code>-1</code> 全触发，<code>256</code> 全不触发；彩色丝印下禁用）。</li>"
                "</ul>",
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Gold / Silver Threshold (-1..360)</b>: controls exposed metal coverage. <code>-1</code> = full copper open; <code>360</code> = no metal.</li>"
                "<li><b>Silkscreen Threshold (-1..256)</b>: tune until white highlights read cleanly without blowing out (disabled in Color Silk mode).</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>效率小技巧：</b>直接<b>单击任意滑杆上方的标题文字</b>，即可弹出输入框键盘敲入精确数值！下一步我们将切到「背面」专门调节透光开窗。",
                "<b>Pro Tip:</b> <b>Click any slider's title text</b> to type an exact integer directly! Next we'll flip to the Back face to tune backlight translucency.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            out += sliderWithLabel(s_gold);
            out += sliderWithLabel(s_silk);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isColorSilkMode()) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("当前为彩色丝印模式：「丝印阈值」已禁用，原图色彩将直接作为彩色丝印保留。",
                                "Color Silkscreen active: Silkscreen Threshold is disabled because original RGB colors are kept directly.")
                };
            }
            if (isDoubleSidedMode()) {
                const QString side = (m_previewSide == BoardSide::Back)
                    ? AppLang::tr("背面", "Back")
                    : AppLang::tr("正面", "Front");
                return {
                    TutorialStep::LiveStatus::Tone::Info,
                    AppLang::tr("双面艺术画模式：当前滑杆正独立作用于【%1】，可通过左上角「正面/背面」切换另一面。",
                                "Double-Sided mode: sliders currently control the [%1] face independently.")
                        .arg(side)
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            QVector<TutorialStep::CheckItem> items;
            items.append({AppLang::tr("拖动「金色/银色判定」滑杆调整金属面积", "Adjust 'Gold / Silver Threshold' slider"), m_tut.tunedGold, false});
            if (!isColorSilkMode()) {
                items.append({AppLang::tr("拖动「丝印阈值」滑杆调整亮部细节", "Adjust 'Silkscreen Threshold' slider"), m_tut.tunedSilk, false});
            }
            return items;
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 6: 背面透光开窗：必须切换到背面调节「基材透光阈值」
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("backlit_trans");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("背面透光", "Back Translucency"); };
        st.menuTitleText = []() { return AppLang::tr("切到背面调节：基材透光阈值", "Switch to Back: Translucency Threshold"); };
        st.titleText = []() { return AppLang::tr("切到「背面」调节透光开窗（基材透光阈值）", "Flip to 'Back' to Tune Backlight Openings"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>「<b>基材透光阈值 (0 ~ 255)</b>」决定<b>板子背面</b>哪些区域开窗去掉阻焊油墨，让背后 LED 灯光穿透 FR-4 基材照亮正面：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>① 必须先切换到「背面」</b>：点击顶部工具条的「<b>背面</b>」按钮（2D 背面或 3D 背面均可），才能直接看清背面阻焊开窗范围！</li>"
                "<li><b>② 在背面视图下拖动「基材透光阈值」</b>：调低让更多区域开窗透光、调高仅保留最亮高光处透光（绿色/浅色裸基材 = 透光窗，深色阻焊 = 遮光区）。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'><b>Substrate Translucency Threshold (0..255)</b> controls where bottom solder mask opens so rear LED light shines through FR-4:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>1. Switch to 'Back' first</b>: click the top <b>Back</b> button so you can directly inspect the rear mask openings!</li>"
                "<li><b>2. Adjust 'Translucency Threshold' on the Back view</b>: lower values open wider backlit areas; higher values restrict light to bright highlights.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>为什么要切到背面调？</b>正面视角无法直接区分背面阻焊是否开窗，只有在「背面」视图下调节才能精准避开大面积漏光，下一步再切回「正面」精调层次！",
                "<b>Why switch to Back?</b> Rear mask openings are hidden from the Front face—checking the Back face lets you dial exact backlit windows before flipping back to Front!");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (isDoubleSidedMode()) return out;
            if (m_previewSide != BoardSide::Back && m_btnSideBack) {
                out.append(m_btnSideBack);
            } else {
                out += sliderWithLabel(s_trans);
            }
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isDoubleSidedMode()) {
                return {
                    TutorialStep::LiveStatus::Tone::Info,
                    AppLang::tr("当前为双面艺术画模式：不使用背面透光开窗，本步自动跳过可直接点「下一步」。",
                                "Double-Sided mode active: backlit translucency is not used—click Next directly.")
                };
            }
            if (m_previewSide != BoardSide::Back) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("当前正在查看「正面」：请先点击顶部「背面」按钮（或下方快捷按钮）切到背面，再拖动「基材透光阈值」。",
                                "Currently viewing Front: switch to 'Back' first (top toolbar or button below), then adjust Translucency Threshold.")
                };
            }
            return {
                TutorialStep::LiveStatus::Tone::Success,
                AppLang::tr("✓ 已切换到「背面」视图！现在拖动右侧「基材透光阈值」即可实时观察背面开窗变化。",
                            "✓ Viewing Back face! Drag 'Translucency Threshold' on the right to see rear openings live.")
            };
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            if (isDoubleSidedMode()) return {};
            const bool isBack = (m_previewSide == BoardSide::Back);
            return {
                {AppLang::tr("切换到「背面」视图观察背面阻焊开窗", "Switch to 'Back' view to inspect rear mask openings"),
                 isBack || m_tut.visitedBackForTrans, false},
                {AppLang::tr("在「背面」视图下拖动「基材透光阈值」滑杆调整透光面积",
                             "Adjust 'Translucency Threshold' while viewing the Back side"),
                 m_tut.tunedTransOnBack, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (isDoubleSidedMode()) return {};
            if (m_previewSide != BoardSide::Back) {
                return {
                    true, true,
                    AppLang::tr("一键切换到「背面」查看透光开窗", "Switch to 'Back' View"),
                    [this]() { setPreviewSide(BoardSide::Back); },
                    true
                };
            }
            return {};
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 7: 切回正面 & 面的细节补充：覆铜过渡色与裸露基材
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("copper_depth");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("切回正面·面细节", "Back to Front"); };
        st.menuTitleText = []() { return AppLang::tr("切回正面：覆铜过渡色与裸露基材", "Return to Front: Copper Depth"); };
        st.titleText = []() { return AppLang::tr("切回「正面」拉开层次：「面」的细节补充（覆铜过渡色）", "Switch Back to 'Front': Copper Depth Tonal Richness"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>背面透光开窗调好后，请先点击顶部「<b>正面</b>」切回正面视图，再调节「<b>敷铜层较深阈值</b>」拉开正面明暗层次：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>① 先切回「正面」</b>：确保当前视图回到正面，方便观察阻焊与覆铜过渡色。</li>"
                "<li style='margin-bottom:4px;'><b>② 先往高调（贴近丝印阈值）</b>：只有较亮区铺铜，用浅色先把模糊的主体轮廓勾出来；</li>"
                "<li style='margin-bottom:4px;'><b>③ 再往回调低（压进暗部）</b>：把大块黑发、阴影拆成「铺铜 / 裸基材」两层，发丝走向与阴影进深立刻显形；</li>"
                "<li><b>进阶可选「裸露基材绑定」</b>：下方折叠组还可按灰度或颜色额外绑定裸露 FR4 基材色，进一步丰富色调阶数。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Now switch back to the <b>Front</b> view and tune <b>Copper Depth Threshold</b> to carve out tonal depth:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>1. Switch back to 'Front'</b> first so you can inspect the front tonal layers directly.</li>"
                "<li style='margin-bottom:4px;'><b>2. Raise first</b> (near silkscreen threshold) to carve out a crisp subject silhouette;</li>"
                "<li style='margin-bottom:4px;'><b>3. Lower next</b> into dark areas so large shadows &amp; dark hair split into two distinct tonal planes;</li>"
                "<li><b>Optional Bare Substrate Binding</b> below lets you bind exposed FR4 by grayscale or color for an extra tonal step.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>判断标准：</b>一般调到<b>深色区与浅过渡色面积大致均衡</b>、暗部裂出结构即可。注：在<b>黑色或白色阻焊</b>下过渡色反差较弱，属正常现象，可配合右侧「Top Copper」单层辅助观察。",
                "<b>Sweet spot:</b> Aim for a balanced area between deep mask and lighter copper-backed tone so shadows split cleanly. Contrast is subtler on <b>Black or White</b> masks.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() -> QVector<QWidget*> {
            if (m_previewSide != BoardSide::Front && m_btnSideFront) {
                return {m_btnSideFront};
            }
            return sliderWithLabel(s_copperDepth);
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (m_previewSide != BoardSide::Front) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("当前仍在查看「背面」：请先点击顶部「正面」按钮（或下方快捷按钮）切回正面，再调节「敷铜层较深阈值」。",
                                "Still viewing Back: click 'Front' (top toolbar or button below) first before adjusting Copper Depth.")
                };
            }
            const QString mask = currentMaskColorKey();
            if (mask == QStringLiteral("黑色") || mask == QStringLiteral("白色")) {
                return {
                    TutorialStep::LiveStatus::Tone::Info,
                    AppLang::tr("提示：当前使用%1阻焊，过渡色肉眼反差较柔和，可配合「展开生产层预览 → Top Copper」查看铺铜。",
                                "Note: Transition tone is subtler on %1 mask. Expand Layer Previews → Top Copper to inspect copper directly.")
                        .arg(combo_maskColor ? combo_maskColor->currentText() : mask)
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isFront = (m_previewSide == BoardSide::Front);
            return {
                {AppLang::tr("切回「正面」视图核对正面画面", "Switch back to 'Front' view"), isFront, false},
                {AppLang::tr("在「正面」视图下拖动「敷铜层较深阈值」滑杆，观察暗部与过渡色层次变化",
                             "Drag 'Copper Depth Threshold' on Front view to observe tonal transition changes"),
                 m_tut.tunedCopperDepth, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Front) {
                return {
                    true, true,
                    AppLang::tr("一键切回「正面」视图", "Switch Back to 'Front' View"),
                    [this]() { setPreviewSide(BoardSide::Front); },
                    true
                };
            }
            return {};
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 8: 边的细节补充：边缘操作、使用金属、必调强弱边缘阈值、曲线边缘与 3D 旋转观察
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("edge_ops");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("边的细节", "Edge Detail"); };
        st.menuTitleText = []() { return AppLang::tr("边的细节补充：金属描边、强弱阈值与 3D 观察", "Edge Detail: Metal Stroke, Thresholds & 3D Check"); };
        st.titleText = []() { return AppLang::tr("让轮廓立起来：「边」的细节补充（边缘操作）", "Crisp Contours: Edge Operations & Thresholds"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>「<b>边缘操作</b>」默认收起即关闭，点击分组标题<b>展开即启用</b>：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>推荐组合</b>：选「<b>描边</b>」→ 勾选「<b>使用金属</b>」与「<b>裸露金属勾线</b>」（金属线周围开窗露铜，立体感极强）。</li>"
                "<li style='margin-bottom:4px;'><b>必调「强边缘阈值」与「弱边缘阈值」（Canny 滞后检测）</b>：<br>• <b>强边缘阈值（下限）</b>：控制多大明暗突变算确定主轮廓，碎线多就<b>调高</b>、轮廓断就<b>调低</b>；<br>• <b>弱边缘阈值（上限）</b>：控制与强边缘相连的细弱轮廓延续范围，一般 <code>160~220</code>，请两个滑杆都亲手调一遍体会变化！</li>"
                "<li style='margin-bottom:4px;'><b>展开「曲线边缘」</b>：点击内部的「<b>曲线边缘</b>」子分组标题展开启用，可按距离场柔化像素锯齿并消除碎点碎线。</li>"
                "<li><b>切 3D 旋转核对反光</b>：开启金属描边后，请切到 <b>3D 预览</b> 并拖动旋转视角，亲眼观察金属描边的真实反光细节！</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'><b>Edge Operations</b> is collapsed (off) by default—click its title to <b>expand &amp; enable</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Recommended setup</b>: choose <b>Stroke (Canny)</b> → check <b>Use Metal Outline</b> &amp; <b>Expose Metal Outline</b>.</li>"
                "<li style='margin-bottom:4px;'><b>Tune both Strong &amp; Weak Edge Thresholds</b>: Strong controls definite main contours (raise if noisy, lower if broken); Weak drives Canny hysteresis linking (<code>160–220</code>). Adjust both sliders!</li>"
                "<li style='margin-bottom:4px;'><b>Expand 'Curved Edges'</b>: click the inner <b>Curved Edges</b> group header to smooth staircase boundaries and clear stray dots/lines.</li>"
                "<li><b>Inspect in 3D</b>: after enabling Metal Outline, switch to <b>3D Preview</b> and rotate the view to inspect the metallic reflection details!</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>Tips · 边缘平滑（曲线边缘）：</b>使用金属描边时，打开「曲线边缘（边缘平滑）」能显著提高轮廓清晰感、消除碎点碎线；但需注意<b>它会抑制或改变部分其他阈值/细节调节的行为</b>，实战中建议开启前后对比尝试后再取舍！",
                "<b>Tip · Curved Edges (Edge Smoothing):</b> Enabling Curved Edges with Metal Outline boosts contour clarity and eliminates stray dots/lines—note that <b>it may suppress or alter how some other threshold adjustments behave</b>, so compare on vs. off in practice!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (group_edgeOperation) out.append(group_edgeOperation);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isColorSilkMode()) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("彩色丝印模式：普通丝印描边/增强已禁用，仅「使用金属」勾线生效。",
                                "Color Silk mode: Silk stroke/enhance is off; only 'Use Metal Outline' applies.")
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            const bool smoothOn = check_edgeSmooth && check_edgeSmooth->isChecked();
            return {
                {AppLang::tr("展开并启用「边缘操作」分组", "Expand and enable 'Edge Operations'"), edgeOn, false},
                {AppLang::tr("勾选「使用金属」开启金属勾线", "Check 'Use Metal Outline'"), metalOn, false},
                {AppLang::tr("调节「强边缘阈值」（当前：%1）", "Adjust 'Strong Edge Threshold' (now: %1)")
                    .arg(s_edgeThresh ? s_edgeThresh->value() : 0), m_tut.tunedEdgeStrong, false},
                {AppLang::tr("调节「弱边缘阈值」（当前：%1）", "Adjust 'Weak Edge Threshold' (now: %1)")
                    .arg(s_edgeThreshMax ? s_edgeThreshMax->value() : 0), m_tut.tunedEdgeWeak, false},
                {AppLang::tr("展开并启用「曲线边缘」子分组", "Expand and enable 'Curved Edges'"), smoothOn, false},
                {AppLang::tr("开启金属描边后，在 3D 预览中拖动转动视角观察金属反光细节",
                             "After enabling Metal Outline, rotate the 3D view to inspect metallic reflection details"),
                 m_tut.rotated3DAfterEdge, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            if (edgeOn && metalOn && m_previewMode != PreviewMode::Mode3D) {
                return {
                    true, true,
                    AppLang::tr("切换到 3D 预览观察金属描边反光", "Switch to 3D Preview to Inspect Metal Outline"),
                    [this]() { setPreviewMode(PreviewMode::Mode3D); },
                    true
                };
            }
            return {
                true,
                true,
                edgeOn ? AppLang::tr("收起并关闭「边缘操作」", "Collapse & Disable Edge Ops")
                       : AppLang::tr("展开并启用「边缘操作」", "Expand & Enable Edge Ops"),
                [this, edgeOn]() {
                    if (check_edgeEnable) check_edgeEnable->setChecked(!edgeOn);
                }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 8: 全局网点（网格排列 + 旋转非零 + 上下阈值都不为零，否则不能下一步）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("global_mesh");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("强烈推荐", "Recommended"); };
        st.menuTitleText = []() { return AppLang::tr("丝印柔和过渡：全局网点（强烈推荐）", "Halftone Transitions: Global Mesh (Recommended)"); };
        st.titleText = []() { return AppLang::tr("让明暗过渡更丝滑：全局网点（作者强烈推荐）", "Smooth Tonal Transitions: Global Halftone Mesh"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>丝印与阻焊交界若显得生硬，点击「<b>全局网点</b>」展开即启用，用网孔点阵自然过渡明暗：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>排列方式</b>：首选切换为「<b>网格排列</b>」（也可后续探索自适应灰度、交错或散乱排列）。</li>"
                "<li style='margin-bottom:4px;'><b>排列角度（旋转）</b>：设为非 0 值，推荐 <b>30°</b>，比 0° 更自然不易出摩尔纹。</li>"
                "<li style='margin-bottom:4px;'><b>压紧上下灰度阈值（最关键！）</b>：把「<b>灰度下限</b>」调高（如 <b>30%</b>）、把「<b>灰度上限</b>」调低（如 <b>60%</b>）——只让头发、阴影等中间调走网点，切忌全屏网点！</li>"
                "<li><b>斑点起伏</b>：建议调到 <b>30 左右</b>，让点阵更有质感。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>When transitions between silkscreen and solder mask look harsh, expand <b>Global Halftone Mesh</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Arrangement</b>: select <b>Grid</b> first (you can explore Adaptive/Staggered/Scattered later).</li>"
                "<li style='margin-bottom:4px;'><b>Angle (Rotation)</b>: set to a non-zero angle (<b>30°</b> recommended).</li>"
                "<li style='margin-bottom:4px;'><b>Tighten Grayscale Min &amp; Max (Key!)</b>: set both above 0 (e.g. <b>30% ~ 60%</b>) so deep darks and bright whites stay solid while midtones halftone smoothly!</li>"
                "<li><b>Variation</b>: try around <b>30</b> for natural dot variance.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>重要特性：</b>网点只在阻焊（含敷铜深浅）与丝印之间互为点阵补灰度，<b>绝不会附着或破坏金属/沉金区域</b>！彩色丝印模式下本项自动跳过。",
                "<b>Good to know:</b> Halftone dots only blend between solder mask and silkscreen—they <b>never overwrite metal/ENIG regions</b>. Automatically skipped in Color Silkscreen mode.");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupGlobalMesh) out.append(m_groupGlobalMesh);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isColorSilkMode()) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("当前为彩色丝印模式：「全局网点」已自动禁用，本步免做可直接点「下一步」。",
                                "Color Silkscreen active: Global Halftone Mesh is disabled—click Next directly.")
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            if (isColorSilkMode()) return {};
            const bool meshOn = check_globalMesh && check_globalMesh->isChecked();
            const bool isGrid = combo_globalMeshArrangement && combo_globalMeshArrangement->currentIndex() == 1;
            const int angle = s_globalMeshAngle ? s_globalMeshAngle->value() : 0;
            const int gMin = s_globalMeshGrayMin ? s_globalMeshGrayMin->value() : 0;
            const int gMax = s_globalMeshGrayMax ? s_globalMeshGrayMax->value() : 0;
            return {
                {AppLang::tr("展开并启用「全局网点」分组", "Expand and enable 'Global Halftone Mesh'"), meshOn, false},
                {AppLang::tr("「排列方式」选择「网格排列」", "Set 'Arrangement' to 'Grid'"), isGrid, false},
                {AppLang::tr("设置「排列角度」不为 0（当前：%1°，推荐 30°）", "Set non-zero 'Angle' (now: %1°, rec. 30°)").arg(angle), angle != 0, false},
                {AppLang::tr("「灰度下限」与「灰度上限」都不为 0（当前：%1% ~ %2%，推荐 30% ~ 60%）",
                             "Both 'Gray Min' and 'Gray Max' non-zero (now: %1%–%2%, rec. 30%–60%)").arg(gMin).arg(gMax),
                 (gMin > 0 && gMax > 0), false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (isColorSilkMode()) return {};
            const bool on = check_globalMesh && check_globalMesh->isChecked();
            return {
                true,
                true,
                on ? AppLang::tr("收起并关闭「全局网点」", "Collapse & Disable Global Mesh")
                   : AppLang::tr("展开并启用「全局网点」", "Expand & Enable Global Mesh"),
                [this, on]() {
                    if (check_globalMesh) check_globalMesh->setChecked(!on);
                }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 9: 细碎小点清理（调到 20 左右，不再推荐 50~100）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("speck_curve");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("画面净化", "Speck Cleanup"); };
        st.menuTitleText = []() { return AppLang::tr("画面净化：细碎小点清理（开到 20）", "Cleanup: Speck Removal (Set to 20)"); };
        st.titleText = []() { return AppLang::tr("清除孤立噪点：细碎小点清理", "Remove Isolated Noise: Speck Removal"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:6px;'><b>展开「细碎小点」</b>：画面若有零星孤立碎点显得发脏，点击高亮的「<b>细碎小点</b>」标题展开即启用。</li>"
                "<li style='margin-bottom:6px;'><b>推荐开到 20 左右</b>：将「<b>细碎小点面积 (像素)</b>」调到 <b>20</b>（例如 15 ~ 30 像素），即可干净剔除细小噪点（含被金属线围住的封闭小碎点）并用周围颜色回填，同时不会误伤人物眼神光等细腻细节。</li>"
                "<li><b>配合曲线边缘</b>：搭配上一步已展开的「曲线边缘」一起使用，整张画面的干净度与精致感会明显提升。</li>"
                "</ul>",
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:6px;'><b>Expand 'Speck Removal'</b>: click the highlighted group title to enable connected-area noise filtering.</li>"
                "<li style='margin-bottom:6px;'><b>Recommended value: ~20 px</b>: set <b>Speck Area</b> to <b>20</b> (around 15–30 px) to clear tiny stray dots (including enclosed flecks inside metal outlines) without erasing fine highlights.</li>"
                "<li><b>Pairs with Curved Edges</b>: combined with Curved Edges from earlier, your artwork edges become noticeably cleaner.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>小提醒：</b>细碎小点面积一般从 <b>20</b> 起步即可，调得过大容易把精细文字或高光小点一并抹掉；特定部位如需更强清杂可在下一步用局部选区单独设面积。",
                "<b>Tip:</b> Starting around <b>20 px</b> keeps fine details safe while cleaning noise; for stubborn areas, override speck area locally in the next step.");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupSpeck) out.append(m_groupSpeck);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool speckOn = check_speckEnable && check_speckEnable->isChecked();
            const int area = s_speckArea ? s_speckArea->value() : 0;
            return {
                {AppLang::tr("展开并启用「细碎小点」分组", "Expand and enable 'Speck Removal'"), speckOn, false},
                {AppLang::tr("将「细碎小点面积」调到 20 及以上（当前：%1 像素，推荐 20 左右）",
                             "Set 'Speck Area' to 20+ px (now: %1 px, rec. ~20)").arg(area),
                 area >= 20, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool on = check_speckEnable && check_speckEnable->isChecked();
            return {
                true,
                true,
                on ? AppLang::tr("收起并关闭「细碎小点」", "Collapse & Disable Speck Removal")
                   : AppLang::tr("展开并启用「细碎小点」", "Expand & Enable Speck Removal"),
                [this, on]() {
                    if (check_speckEnable) check_speckEnable->setChecked(!on);
                }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 10: 局部精细控场：区域选择与细节保护（选做，不达标也可直接下一步）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("regions");
        st.isOptionalStep = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("局部精修", "Local Regions"); };
        st.menuTitleText = []() { return AppLang::tr("局部精细调控：区域选择与细节保护", "Local Precision: Region Selection & Protection"); };
        st.titleText = []() { return AppLang::tr("【选做】局部精修：区域选择、保细节与局部清杂", "[Optional] Local Precision: Region Selection & Protection"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>本步为<b>选做进阶</b>（无需操作即可直接下一步）。当全局满意、只有局部（如<b>人物眼睛、背景杂斑</b>）需单独精修时，可展开「<b>区域选择/编辑</b>」：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>6 种选区工具</b>：选择、矩形、套索、画笔、魔棒与<b>智能套索</b>（沿边界粗勾自动吸附且无内部孔洞），也支持「自动一键分区」、增选/减选、复制局部调整与撤销/重做。</li>"
                "<li style='margin-bottom:4px;'><b>保精细部位（如眼睛）</b>：选中区域后直接勾选「<b>关闭本区域网点渲染</b>」与「<b>仅关闭本区域的描边 / 增强</b>」，不动全局即可留住清晰眼神！</li>"
                "<li><b>局部抹除杂丝印/杂金属</b>：框选杂斑后，把局部「丝印阈值」拉到 <code>256</code> 或局部「金属阈值」拉到 <code>360</code> 即可干净消除。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>This step is <b>optional</b> (click Next anytime). When global settings look great except for local spots (like <b>eyes or stray background specks</b>), expand <b>Region Selection / Edit</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>6 Selection Tools</b>: Select, Rectangle, Lasso, Brush, Magic Wand, and <b>Smart Lasso</b> (auto-snaps cleanly without holes), plus Auto Segment, Add/Subtract, Copy Local, and Undo/Redo.</li>"
                "<li style='margin-bottom:4px;'><b>Protect Fine Details (e.g. Eyes)</b>: check <b>Disable Halftone in Region</b> + <b>Disable Stroke / Enhance in Region</b>!</li>"
                "<li><b>Erase Stray Silk / Metal</b>: set local Silkscreen Threshold to <code>256</code> or local Gold Threshold to <code>360</code>.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>实战注意：</b>调局部滑杆前请确认区域列表里<b>当前选中的是目标区域</b>；所有选区像素边界与局部参数都会完整保存到 <code>.pcblg</code> 工程中。",
                "<b>Watch out:</b> Always check which region is selected before moving local sliders. Region masks &amp; overrides save into <code>.pcblg</code> projects.");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_regionGroup) out.append(m_regionGroup);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            const int count = m_regions.items.size();
            const Regions::Region* cur = m_regions.current();
            if (count == 0) {
                return {
                    TutorialStep::LiveStatus::Tone::Info,
                    AppLang::tr("本步为选做项目，当前暂无选区——可直接点击「下一步」继续。",
                                "Optional step (0 regions) — click Next directly or try creating a region.")
                };
            }
            return {
                TutorialStep::LiveStatus::Tone::Success,
                AppLang::tr("✓ 当前已有 %1 个选区 · 正选中：%2（选做步骤，随时可点下一步）",
                            "%1 region(s) defined · Selected: %2 (optional step)")
                    .arg(count)
                    .arg(cur ? cur->name : AppLang::tr("无", "None"))
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool on = m_regionEnabled && m_regionEnabled->isChecked();
            return {
                true,
                true,
                on ? AppLang::tr("收起「区域选择/编辑」", "Collapse Region Selection")
                   : AppLang::tr("展开体验「区域选择/编辑」", "Expand Region Selection"),
                [this, on]() {
                    if (m_regionEnabled) m_regionEnabled->setChecked(!on);
                }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 11: 板框外形：圆角与钥匙链贯通孔（新版）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("board_shape");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("板框外形", "Board Shape"); };
        st.menuTitleText = []() { return AppLang::tr("板框外形：圆角与钥匙链贯通孔", "Board Shape: Rounded Corners & Keychain Hole"); };
        st.titleText = []() { return AppLang::tr("定制挂件外形：板框圆角与钥匙链贯通孔", "Shape Your Board: Rounded Corners & Keychain Hole"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>想把作品做成精致卡片或随身钥匙扣？在已展开的「<b>板框外形（圆角 / 钥匙链孔）</b>」中动手试试：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>板框圆角半径 (0 ~ 50%)</b>：按短边比例切出圆角，<code>0</code> 为直角，<code>10 ~ 20%</code> 适合卡片，<code>50%</code> 可做成圆形/跑道形。</li>"
                "<li style='margin-bottom:4px;'><b>启用钥匙链贯通孔</b>：提供顶部居中/左上/右上等 <b>8 种预设位置</b>，也可拖动 X/Y 自定义坐标与孔径。</li>"
                "<li><b>金属包边环（PTH）vs 光孔（NPTH）</b>：勾选「金属包边环」生成带沉金/OSP/喷锡金属环与镀铜孔壁的挂孔；取消则为纯无铜光孔。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Turn your PCB art into a sleek card or keychain charm in <b>Board Shape (Corners / Keychain Hole)</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Corner Radius (0–50%)</b>: percentage of short side (<code>0</code> = sharp, <code>10–20%</code> = card corners, <code>50%</code> = stadium/circle).</li>"
                "<li style='margin-bottom:4px;'><b>Keychain Through-Hole</b>: pick from <b>8 preset positions</b> or drag X/Y &amp; diameter freely.</li>"
                "<li><b>Metal Plated Ring (PTH) vs Bare Hole (NPTH)</b>: check for a matching metallic ring + plated wall, or uncheck for a clean non-plated hole.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>全链路联动：</b>体验完如果不想要圆角或挂孔，随时可以拖回 0 或取消勾选，不会影响下一步解锁；启用时导出图纸会自动带 DXF，导出 <b>.eprj3</b> 会生成原生圆角板框与焊盘孔。",
                "<b>End-to-end sync:</b> After trying them, feel free to revert to sharp corners or disable the hole anytime—Next stays unlocked! Exported DXF &amp; <b>.eprj3</b> preserve your exact shape.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBoardShape; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupBoardShape) out.append(m_groupBoardShape);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const BoardShapeConfig cfg = currentBoardShape();
            return {
                {AppLang::tr("尝试调节一次「板框圆角半径」（当前：%1%）", "Try adjusting 'Board Corner Radius' once (now: %1%)").arg(cfg.cornerRadiusPct),
                 m_tut.tunedCornerRadius || cfg.cornerRadiusPct > 0, false},
                {AppLang::tr("尝试勾选一次「启用钥匙链贯通孔」体验开孔效果", "Try toggling 'Enable Keychain Through-Hole' once"),
                 m_tut.toggledKeyhole || cfg.holeEnabled, false}
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 12: 透光灯光与自动布灯（新版 3D 背面立体细圆柱灯条 + 清晰正面透光）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("lighting");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("透光布灯", "Backlit LEDs"); };
        st.menuTitleText = []() { return AppLang::tr("透光灯光与 3D 背面细灯条（透光模式）", "Lighting & 3D Cylindrical Back LEDs"); };
        st.titleText = []() { return AppLang::tr("点亮透光艺术画：智能自动布灯与 3D 背面细灯条", "Light Up Your Art: Smart Auto LEDs & 3D Back Filaments"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>在<b>透光艺术画</b>模式下，点击「<b>灯光 / 显示 / 布灯</b>」展开即启用：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>新版智能自动布灯</b>：点「<b>自动重心布灯</b>」，算法会结合底层透光开窗、顶层铜遮挡与板框外形，自动沿各透光区主轴拟合细长灯条并匹配发光色；</li>"
                "<li style='margin-bottom:4px;'><b>3D 实体细圆柱灯条（新版）</b>：切到 <b>3D 预览</b>翻到背面，可直接看到紧贴 PCB 背面的<b>立体细圆柱灯丝实体</b>与金属焊脚，并清晰透亮正面开窗（无雾状光晕）；</li>"
                "<li><b>手动绘制灯条</b>：收起区域编辑后，也可在 2D 正面预览区直接左键拖动添加自定义灯条。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>In <b>Backlit Art</b> mode, expand <b>Lighting / Display / LEDs</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Smart Auto LEDs (Rewritten)</b>: click <b>Auto Centroid LEDs</b> to automatically fit slim filament strips along translucent window axes while avoiding copper &amp; cutouts;</li>"
                "<li style='margin-bottom:4px;'><b>3D Cylindrical Rear LEDs (NEW)</b>: orbit to the back in <b>3D Preview</b> to inspect the slim cylindrical LED rods mounted on the PCB back face with crisp front transmission (zero foggy haze);</li>"
                "<li><b>Manual Strips</b>: with Region Edit closed, left-drag on the 2D Front preview to draw custom LED strips.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>小提示：</b>可调节「自动布灯敏感度」控制灯条数量；在 3D 预览顶部点「<b>3D 灯光/材质...</b>」（或「选项 → 3D 灯光与材质设置...」）可一键切换「<b>暗室赏灯</b>」预设，并精细调节环境光、主光角度、各层反射率与背面 LED 透光亮度；导出 <b>.eprj3</b> 时灯条参考线会自动写入文档层。",
                "<b>Tip:</b> Adjust Auto LED Sensitivity to choose strip count. Click <b>3D Light/Mat...</b> (or Option → 3D Lighting &amp; Material Settings...) for one-click <b>Dark Room</b> preset, ambient/key light tuning, per-layer reflectance, and backlight gain. LED guides export onto the Document layer in <b>.eprj3</b>.");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupLight) out.append(m_groupLight);
            return out;
        };
        st.liveStatus = [this]() -> TutorialStep::LiveStatus {
            if (isDoubleSidedMode()) {
                return {
                    TutorialStep::LiveStatus::Tone::Warning,
                    AppLang::tr("当前为双面艺术画模式：不使用背面透光与 LED 灯条，本步免做可直接下一步。",
                                "Double-Sided mode active: Backlight & LEDs are not used—click Next directly.")
                };
            }
            return {};
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            if (isDoubleSidedMode()) return {};
            const bool lightOn = check_lightEnable && check_lightEnable->isChecked();
            const bool hasStrips = !m_ledStrips.isEmpty();
            return {
                {AppLang::tr("展开并启用「灯光 / 显示 / 布灯」分组", "Expand and enable 'Lighting / Display / LEDs'"), lightOn, false},
                {hasStrips
                    ? AppLang::tr("已布置灯条（当前：%1 条；可切 3D 翻看背面立体细灯条与正面透光）",
                                  "LED strips placed (%1 strip(s); view in 3D for back cylinders & front transmission)").arg(m_ledStrips.size())
                    : AppLang::tr("点击「自动重心布灯」（或在 2D 正面左键拖动添加灯条）",
                                  "Click 'Auto Centroid LEDs' (or left-drag in 2D Front to add a strip)"),
                 hasStrips, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (isDoubleSidedMode()) return {};
            const bool lightOn = check_lightEnable && check_lightEnable->isChecked();
            if (!lightOn) {
                return {
                    true, true,
                    AppLang::tr("展开并启用「灯光 / 显示 / 布灯」", "Expand & Enable Lighting"),
                    [this]() { if (check_lightEnable) check_lightEnable->setChecked(true); }
                };
            }
            const bool is3D = (m_previewMode == PreviewMode::Mode3D);
            return {
                true, true,
                is3D ? AppLang::tr("3D 翻转查看背面立体细灯条", "Orbit 3D to Back LED Cylinders")
                     : AppLang::tr("切到 3D 查看背面灯条与正面透光", "Switch to 3D to Inspect Back LEDs"),
                [this, is3D]() {
                    if (!is3D) setPreviewMode(PreviewMode::Mode3D);
                    else if (m_pcb3dWidget) m_pcb3dWidget->animateToBack();
                }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 13: 保存工程与导出方式介绍（不强制导出，可直接进入最终祝贺页）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("export_overview");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.badgeText = []() { return AppLang::tr("保存与导出", "Save & Export"); };
        st.menuTitleText = []() { return AppLang::tr("保存工程、导出图纸与 .eprj3（无需强制导出）", "Save Project, Export Layers & .eprj3"); };
        st.titleText = []() { return AppLang::tr("保存工程、导出生产图纸与 .eprj3 工程", "Save Project, Export Layers & .eprj3"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>等你日后调出满意的作品时，可以通过右侧「<b>图纸操作</b>」和顶部「文件」菜单随时出稿（<b>本步无需强制导出</b>，了解即可进入下一步）：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>保存 .pcblg 工程</b>：顶部「文件 → 保存工程...」，完整保留原图/双面图、选区像素边界、圆角挂孔与全部参数。</li>"
                "<li style='margin-bottom:4px;'><b>导出生产图纸</b>：点「<b>导出图纸</b>」，按工艺自动命名生成四层/六层 PNG 图纸及标准板框 DXF。</li>"
                "<li style='margin-bottom:4px;'><b>一键导出 .eprj3 工程（新版）</b>：点「<b>导出 .eprj3 工程</b>」，设好板宽/板高（mm），直接生成可在<b>嘉立创 EDA 专业版</b>打开的完整工程文件夹（含矢量铜/阻焊/丝印、彩色丝印原图、原生圆角板框与 PTH/NPTH 挂孔）。</li>"
                "<li><b>出稿前核对</b>：沉金工艺确认左下角<b>沉金比例 ≤ 20%</b>。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Whenever your artwork is ready, use <b>File Actions</b> or the <b>File</b> menu to save or export (<b>export is not required here</b>—click Next whenever ready):</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Save .pcblg Project</b>: <b>File → Save Project...</b> keeps images, region masks, board shape, and all parameters.</li>"
                "<li style='margin-bottom:4px;'><b>Export Layers</b>: craft-named 4/6-layer PNGs plus a standard DXF outline + hole file.</li>"
                "<li style='margin-bottom:4px;'><b>Export .eprj3 Project (NEW)</b>: set physical mm dimensions to export a ready-to-open <b>JLCEDA Pro</b> project with vector layers, color silkscreen, rounded outline, and keychain pad!</li>"
                "<li><b>Pre-Flight Check</b>: confirm <b>ENIG Ratio ≤ 20%</b> if using ENIG.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>不强制导出：</b>如果你现在只是熟悉流程，直接点击右下角「下一步 →」即可完成本轮新手引导；想立刻试试导出也可以点上方快捷按钮。",
                "<b>No forced export:</b> Just click Next → to wrap up the guide, or click the quick button below if you'd like to try exporting right now.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupActions; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (btn_export) out.append(btn_export);
            if (btn_exportEprj3) out.append(btn_exportEprj3);
            return out;
        };
        st.liveStatus = [this, enigStatusText]() -> TutorialStep::LiveStatus {
            return enigStatusText();
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            return {
                true,
                !m_origin.isNull(),
                AppLang::tr("试一下「导出 .eprj3 工程」...", "Try Export .eprj3 Dialog..."),
                [this]() { exportEprj3Project(); }
            };
        };
        steps.append(st);
    }

    // ------------------------------------------------------------------------
    // Step 14: 恭喜完成新手简易版教程（自由探索 + 随时可重新打开）
    // ------------------------------------------------------------------------
    {
        TutorialStep st;
        st.id = QStringLiteral("congrats");
        st.dock = TutorialStep::DockHint::Center;
        st.keepPreviewBright = false;
        st.badgeText = []() { return AppLang::tr("教程完成", "Completed"); };
        st.menuTitleText = []() { return AppLang::tr("恭喜完成新手简易版教程", "Congratulations! Guide Complete"); };
        st.titleText = []() { return AppLang::tr("恭喜完成新手简易版教程！", "Congratulations! Starter Guide Complete!"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 8px 0;'>你已经亲手体验了从导入图片、3D 金属质感与视角操控、阻焊/工艺与基础阈值、覆铜过渡色、金属描边与曲线边缘、全局网格网点、细碎小点清理、圆角挂孔，到智能布灯与导出的完整链路！</p>"
                "<p style='margin:0 0 6px 0;'><b>接下来你可以自由探索更多玩法：</b></p>"
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>尝试<b>双面艺术画</b>、<b>彩色丝印</b>、<b>裸露基材绑定</b>，以及不同形状与极性的网点搭配；</li>"
                "<li style='margin-bottom:4px;'>用<b>区域选择/编辑</b>（智能套索、局部排除网点/描边）对人物眼睛与高光区做精细雕琢；</li>"
                "<li>探索顶部「选项 / 性能」中的 <b>3D 灯光与材质设置</b>（环境光、三点布光与各层反射率）、描边高级设置、自定义显示色值、界面缩放、GPU 加速与内置 <b>MCP 自动化接口</b>。</li>"
                "</ul>",
                "<p style='margin:0 0 8px 0;'>You've hands-on mastered the full starter workflow—from importing, 3D metallic inspection, mask/finish &amp; core thresholds, copper depth, metal outlines &amp; curved edges, grid halftone mesh, speck cleanup, board shape, to smart 3D LEDs and export!</p>"
                "<p style='margin:0 0 6px 0;'><b>You're ready to explore freely:</b></p>"
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>Try <b>Double-Sided Art</b>, <b>Color Silkscreen</b>, <b>Bare Substrate Binding</b>, and different halftone styles;</li>"
                "<li style='margin-bottom:4px;'>Use <b>Region Selection</b> (Smart Lasso, local halftone/stroke exclusions) for fine local polish;</li>"
                "<li>Check <b>Option / Performance</b> for <b>3D Lighting &amp; Material Settings</b> (ambient, three-point lighting &amp; per-layer reflectance), stroke corner rounding, custom preview colors, UI scale, GPU compute, and the built-in <b>MCP interface</b>.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>随时可以重新打开：</b>完成后下次启动不会再自动弹出本教程；以后随时可在顶部 <b>「选项 → 新手调参引导教程」</b> 重开基础教程或彩色双面教程，也可以直接点下方按钮立刻体验<b>彩色双面艺术画新手教程</b>！",
                "<b>Reopen anytime:</b> This guide won't pop up automatically again. Reopen Basic or Color Double-Sided guides anytime under <b>Option → Interactive Tuning Guides</b>, or click below to continue right into the <b>Color Double-Sided Tutorial</b>!");
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            return {
                true,
                true,
                AppLang::tr("继续：彩色双面艺术画新手教程 →", "Continue: Color Double-Sided Art Tutorial →"),
                [this]() { startColorDoubleSidedTutorial(0); },
                true // FluentUI3 accent 突出显示“继续进阶教程”
            };
        };
        st.nextButtonText = []() {
            return AppLang::tr("完成并自由探索", "Finish & Explore");
        };
        steps.append(st);
    }

    return steps;
}

QVector<TutorialStep> MainWindow::buildColorDoubleSidedTutorialSteps()
{
    auto sliderWithLabel = [](QSlider* s) -> QVector<QWidget*> {
        QVector<QWidget*> out;
        if (!s) return out;
        if (QLabel* lbl = s->property("valueLabel").value<QLabel*>()) {
            out.append(lbl);
        }
        out.append(s);
        return out;
    };

    auto enigStatusText = [this]() -> TutorialStep::LiveStatus {
        if (m_origin.isNull()) return {};
        if (m_enigTotalPixels == 0) {
            return {
                TutorialStep::LiveStatus::Tone::Info,
                AppLang::tr("彩色丝印已锁定沉金工艺（正在统计沉金比例…）", "Color Silkscreen locks ENIG (calculating exposed ratio...)")
            };
        }
        const double ratio = 100.0 * double(m_enigPixels) / double(m_enigTotalPixels);
        if (ratio > 20.0) {
            return {
                TutorialStep::LiveStatus::Tone::Warning,
                AppLang::tr("⚠ 当前面沉金比例为 %1%（超过 20% 建议上限，请调高“金色/银色判定”或直接拉到 360 完全不开）",
                            "Warning: Exposed ENIG ratio on current side is %1% (> 20%; raise threshold or set 360 for no metal)")
                    .arg(ratio, 0, 'f', 2)
            };
        }
        return {
            TutorialStep::LiveStatus::Tone::Success,
            AppLang::tr("✓ 当前面沉金比例为 %1%（安全范围 ≤ 20%）",
                        "Current side ENIG ratio: %1% (safe <= 20%)")
                .arg(ratio, 0, 'f', 2)
        };
    };

    QVector<TutorialStep> steps;

    // Step 1: 切换并导入「双面艺术画 + 彩色丝印」
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_import");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("彩双面·导入", "Color 2-Sided"); };
        st.menuTitleText = []() { return AppLang::tr("切到彩色双面艺术画并准备正/背面图片", "Switch to Color Double-Sided & Load Front/Back"); };
        st.titleText = []() { return AppLang::tr("彩色双面艺术画教程：切换模式并导入正/背面图", "Color Double-Sided Guide: Mode & Front/Back Images"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>欢迎进入<b>彩色双面艺术画</b>实战引导！与基础透光画不同：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>双面艺术画</b>：正反面独立调参、导出 6 层制造图（不使用背面 LED 灯条）；</li>"
                "<li style='margin-bottom:4px;'><b>彩色丝印</b>：直接按原图全彩 UV 印刷，自动<b>锁定沉金工艺</b>并禁用普通白色丝印参数；</li>"
                "<li><b>准备图片</b>：点击下方快捷按钮一键切到「双面艺术画 + 彩色丝印」，并确认正反两面均已载入图片（背面可点「更换背面图...」或重新导入选择正反两张）。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Welcome to the <b>Color Double-Sided PCB Art</b> walkthrough:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Double-Sided Art</b>: independent front &amp; back parameters, 6 manufacturing layers (no rear LEDs);</li>"
                "<li style='margin-bottom:4px;'><b>Color Silkscreen</b>: full-color UV print from your original art, locks ENIG and disables monochrome silkscreen controls;</li>"
                "<li><b>Load both sides</b>: switch to Double-Sided + Color Silkscreen and make sure both Front and Back images are loaded.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>小提示：</b>如果刚做完基础教程、正面已有图，只需一键切到彩色双面模式后，再为背面选一张图（也可以直接复用同一张图体验流程）！",
                "<b>Tip:</b> If a front image is already loaded, switch to Color Double-Sided and load a back image (or reuse the same image to practice).");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (combo_artMode) out.append(combo_artMode);
            if (combo_silkMode) out.append(combo_silkMode);
            if (m_btnReplaceBackImage && m_btnReplaceBackImage->isVisible()) out.append(m_btnReplaceBackImage);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool modeOk = isDoubleSidedMode() && isColorSilkMode();
            const bool frontOk = !m_sides[0].origin.isNull();
            const bool backOk = !m_sides[1].origin.isNull();
            return {
                {AppLang::tr("已切换为「双面艺术画」+「彩色丝印」", "Switched to 'Double-Sided Art' + 'Color Silkscreen'"), modeOk, false},
                {AppLang::tr("正面图片与背面图片均已加载（当前：正 %1 / 背 %2）", "Both Front and Back images loaded (Front %1 / Back %2)")
                    .arg(frontOk ? AppLang::tr("已载入", "OK") : AppLang::tr("未载入", "Empty"),
                         backOk ? AppLang::tr("已载入", "OK") : AppLang::tr("未载入", "Empty")),
                 frontOk && backOk, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool modeOk = isDoubleSidedMode() && isColorSilkMode();
            const bool frontOk = !m_sides[0].origin.isNull();
            const bool backOk = !m_sides[1].origin.isNull();
            if (!modeOk) {
                return {
                    true, true,
                    AppLang::tr("一键切换为「双面艺术画 + 彩色丝印」", "Switch to Double-Sided + Color Silkscreen"),
                    [this]() {
                        setSilkMode(SilkMode::Color);
                        setArtMode(ArtMode::DoubleSided, false);
                    },
                    true
                };
            }
            if (!frontOk) {
                return {
                    true, true,
                    AppLang::tr("导入正面与背面图片...", "Import Front & Back Images..."),
                    [this]() { loadAndProcess(); },
                    false
                };
            }
            if (!backOk) {
                return {
                    true, true,
                    AppLang::tr("选择背面图片（支持与正面相同或不同）...", "Select Back Image..."),
                    [this]() {
                        if (m_btnReplaceBackImage) m_btnReplaceBackImage->click();
                    },
                    true
                };
            }
            return {
                true, true,
                AppLang::tr("更换背面图片...", "Replace Back Image..."),
                [this]() {
                    if (m_btnReplaceBackImage) m_btnReplaceBackImage->click();
                },
                false
            };
        };
        steps.append(st);
    }

    // Step 2: 切双面 3D 预览、体验翻转观察，并设置「暗室赏灯」灯光材质预设
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_3d_preview");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("双面 3D · 暗室", "3D · Dark Room"); };
        st.menuTitleText = []() { return AppLang::tr("切到 3D 预览并切换为「暗室赏灯」", "3D Preview & Dark Room Lighting"); };
        st.titleText = []() { return AppLang::tr("切到双面 3D 预览并调节「暗室赏灯」灯光材质", "Double-Sided 3D Preview: Orbit & Dark Room Preset"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>彩色双面艺术画非常适合在 <b>3D 预览</b> 下实时调参：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>双面联动</b>：点击上方「<b>正面 / 背面</b>」会平滑翻转 3D 板体，右侧参数面板也会同步切换为对应面的独立参数；</li>"
                "<li style='margin-bottom:4px;'><b>调节 3D 灯光与材质</b>：点击顶部工具栏「<b>3D 灯光/材质...</b>」，先将顶部预设切换为「<b>暗室赏灯</b>」，压暗环境光与背景以便清晰观察沉金反光与 UV 彩印层次（也可按需微调各层反射率）；</li>"
                "<li><b>实时质感</b>：放大板面可见沉金镜面反射、UV 彩印丝光以及 <b>35 μm 覆铜微起伏</b>。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'><b>3D Preview</b> is ideal for tuning Color Double-Sided PCB art:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Front/Back Sync</b>: clicking <b>Front / Back</b> smoothly flips the 3D board AND switches the right panel to that side's independent parameters;</li>"
                "<li style='margin-bottom:4px;'><b>3D Lighting &amp; Material</b>: click <b>3D Light/Mat...</b> on the top toolbar and select the <b>Dark Room</b> preset to better inspect ENIG reflections and UV color contrast (and fine-tune per-layer reflectance as needed);</li>"
                "<li><b>Physical Relief</b>: zoom in to see ENIG gold sheen, UV color silkscreen, and <b>35 um copper relief</b>.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>动手试试：</b>先切换到「3D 预览」、拖动旋转视角看正反面立体效果，再打开「<b>3D 灯光/材质...</b>」点击顶部预设「<b>暗室赏灯</b>」！",
                "<b>Try it now:</b> Switch to <b>3D Preview</b>, drag/zoom to inspect both sides, then open <b>3D Light/Mat...</b> and select the <b>Dark Room</b> preset!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_previewToolbarWidget) out.append(m_previewToolbarWidget);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            if (m_previewMode == PreviewMode::Mode3D) m_tut.visited3D = true;
            bool darkRoomOk = m_tut.appliedDarkRoomPreset;
            if (!darkRoomOk && m_pcb3dWidget) {
                const auto ls = m_pcb3dWidget->lightingSettings();
                if (ls.keyIntensityPct == 38 && ls.ambientIntensityPct == 18
                    && ls.bgBrightnessPct == 28 && ls.ledBacklightGainPct == 195) {
                    darkRoomOk = true;
                    m_tut.appliedDarkRoomPreset = true;
                }
            }
            return {
                {AppLang::tr("切换到「3D 预览」模式", "Switch to '3D Preview' mode"), m_tut.visited3D, false},
                {AppLang::tr("在 3D 预览区手动拖动或滚轮调整一次视角", "Manually drag or scroll in the 3D viewport to inspect"), m_tut.adjusted3DCamera, false},
                {AppLang::tr("打开「3D 灯光/材质...」，点击顶部预设切换为「暗室赏灯」",
                             "Open '3D Light/Mat...' and select the 'Dark Room' preset"),
                 darkRoomOk, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            const bool is3D = (m_previewMode == PreviewMode::Mode3D);
            bool darkRoomOk = m_tut.appliedDarkRoomPreset;
            if (!darkRoomOk && m_pcb3dWidget) {
                const auto ls = m_pcb3dWidget->lightingSettings();
                darkRoomOk = (ls.keyIntensityPct == 38 && ls.ambientIntensityPct == 18
                              && ls.bgBrightnessPct == 28 && ls.ledBacklightGainPct == 195);
            }
            if (!is3D) {
                return {
                    true, true,
                    AppLang::tr("切换到「3D 预览」", "Switch to 3D Preview"),
                    [this]() { setPreviewMode(PreviewMode::Mode3D); },
                    true
                };
            }
            if (!darkRoomOk) {
                return {
                    true, true,
                    AppLang::tr("打开「3D 灯光/材质...」设置面板", "Open '3D Light/Mat...' Settings"),
                    [this]() { open3DLightingSettingsDialog(); },
                    true
                };
            }
            return {
                true, true,
                AppLang::tr("翻转查看背面 3D 效果", "Flip 3D to Back Side"),
                [this]() { setPreviewSide(m_previewSide == BoardSide::Front ? BoardSide::Back : BoardSide::Front); },
                false
            };
        };
        steps.append(st);
    }

    // Step 3: 正面①：裸露金属——调合适，或完全不开 (360)
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_front_metal");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("正面 1/4", "Front 1/4"); };
        st.menuTitleText = []() { return AppLang::tr("正面①：金属裸露（调合适或 360 完全不开）", "Front 1/4: Exposed Gold (Tune or 360 Off)"); };
        st.titleText = []() { return AppLang::tr("正面调参①：裸露金属——调到合适，或完全不开", "Front Tuning 1/4: Exposed ENIG Gold (Tune or Disable)"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>彩色丝印下原图色彩本身已经很丰富，所以<b>裸露金属（金色/银色判定）</b>通常走两种策略：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>方案 A · 局部点缀露金</b>：微调滑杆让人物饰品/高光区露出恰到好处的沉金光泽，同时注意左下角<b>沉金比例 ≤ 20%</b>；</li>"
                "<li><b>方案 B · 完全不开裸露金属（推荐纯彩画）</b>：直接把滑杆拉到最右端 <b><code>360</code></b>，关闭成片露金，把金属光泽留给后续的「<b>金属描边</b>」来勾勒精致金线！</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>With Color Silkscreen, choose one of two strategies for <b>Gold / Silver Threshold</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Option A · Selective Gold Accents</b>: tune until key highlights gleam with ENIG gold while keeping <b>ENIG Ratio ≤ 20%</b>;</li>"
                "<li><b>Option B · No Exposed Metal Patches</b>: drag all the way to <b><code>360</code></b> to keep pure full-color print and reserve gold strictly for fine <b>Metal Outlines</b>!</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>判断标准：</b>不破坏主体面部与核心图案色彩；拿不准时直接拉到 <code>360</code> 完全不开成片金属最稳妥！",
                "<b>Tip:</b> Never let gold patches muddy faces or key colors—setting <code>360</code> (no patchy metal) is often the cleanest choice.");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() { return sliderWithLabel(s_gold); };
        st.liveStatus = [enigStatusText]() { return enigStatusText(); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isFront = (m_previewSide == BoardSide::Front);
            const int v = s_gold ? s_gold->value() : 0;
            return {
                {AppLang::tr("当前处于「正面」编辑", "Currently editing Front side"), isFront, false},
                {AppLang::tr("调节一次正面「金色/银色判定」（当前：%1%2）", "Adjust Front 'Gold / Silver Threshold' (now: %1%2)")
                    .arg(v).arg(v >= Regions::NoMetalThreshold ? AppLang::tr(" · 已完全不开", " · Off") : QString()),
                 m_tut.tunedGoldSide[0], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Front) {
                return {true, true, AppLang::tr("切回「正面」", "Switch to Front"), [this]() { setPreviewSide(BoardSide::Front); }, true};
            }
            return {
                true, true,
                AppLang::tr("设为 360（完全不开成片金属）", "Set to 360 (Disable Patchy Metal)"),
                [this]() { if (s_gold) s_gold->setValue(Regions::NoMetalThreshold); },
                false
            };
        };
        steps.append(st);
    }

    // Step 4: 正面②：紧接着开启细碎小点清除
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_front_speck");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("正面 2/4", "Front 2/4"); };
        st.menuTitleText = []() { return AppLang::tr("正面②：开启细碎小点清除（净化金属/铜噪点）", "Front 2/4: Enable Speck Removal"); };
        st.titleText = []() { return AppLang::tr("正面调参②：开启「细碎小点」清除零星碎点", "Front Tuning 2/4: Clear Isolated Specks"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>调完金属阈值后，紧接着展开右侧的「<b>细碎小点</b>」分组，清除孤立的金属/开窗小碎点：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>为什么紧接着做？</b>彩色丝印搭配沉金时，若画面中残留大量几像素大的孤立露金噪点，不仅降低画面纯净度，还会增加无效沉金面积和板厂制程风险；</li>"
                "<li><b>推荐数值</b>：展开「细碎小点」并将面积调至 <b>20 左右</b>（15 ~ 30 像素即可兼顾净度与细节）。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Right after tuning metal threshold, expand <b>Speck Removal</b> to clean tiny stray gold/mask specks:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Why now?</b> Tiny isolated exposed-metal dots muddy color silkscreen artwork and add unnecessary ENIG area;</li>"
                "<li><b>Recommended value</b>: set Speck Area to around <b>20 px</b> (15–30 px cleans noise while preserving fine highlights).</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>小技巧：</b>开启细碎小点后，后续再加金属描边时，被金线围住的封闭小碎点也会一并被自动净化！",
                "<b>Tip:</b> Once Speck Removal is active, even tiny enclosed flecks inside metal outlines in the next step are automatically cleaned!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupSpeck) out.append(m_groupSpeck);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isFront = (m_previewSide == BoardSide::Front);
            const bool speckOn = check_speckEnable && check_speckEnable->isChecked();
            const int area = s_speckArea ? s_speckArea->value() : 0;
            return {
                {AppLang::tr("当前处于「正面」且已展开启用「细碎小点」", "On Front side with 'Speck Removal' enabled"), isFront && speckOn, false},
                {AppLang::tr("将「细碎小点面积」调到 20 及以上（当前：%1 像素，推荐 20 左右）",
                             "Set 'Speck Area' to 20+ px (now: %1 px, rec. ~20)").arg(area),
                 area >= 20, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Front) {
                return {true, true, AppLang::tr("切回「正面」", "Switch to Front"), [this]() { setPreviewSide(BoardSide::Front); }, true};
            }
            const bool on = check_speckEnable && check_speckEnable->isChecked();
            return {
                true, true,
                on ? AppLang::tr("一键设为推荐值 20 像素", "Set to Recommended 20 px")
                   : AppLang::tr("展开「细碎小点」并设为 20 像素", "Enable Speck Removal (20 px)"),
                [this]() {
                    if (check_speckEnable) check_speckEnable->setChecked(true);
                    if (s_speckArea && s_speckArea->value() < 20) s_speckArea->setValue(20);
                },
                !on
            };
        };
        steps.append(st);
    }

    // Step 5: 正面③：开启「使用金属」描边 + 必调强/弱边缘阈值 + 3D 旋转观察金属反光细节 + 曲线边缘 Tips
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_front_edge");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("正面 3/4", "Front 3/4"); };
        st.menuTitleText = []() { return AppLang::tr("正面③：金属描边、强弱阈值与 3D 反光观察", "Front 3/4: Metal Outline, Thresholds & 3D Check"); };
        st.titleText = []() { return AppLang::tr("正面调参③：金属描边、强弱阈值与 3D 旋转观察", "Front Tuning 3/4: Metal Outline & 3D Inspection"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>点开「<b>边缘操作</b>」并勾选「<b>使用金属</b>」（彩色丝印下仅金属描边生效），调校下方两个核心阈值并在 3D 中转动观察反光：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>强边缘阈值（边缘下限阈值）代表什么？</b><br>决定「多大的明暗/色彩突变才算<b>确定轮廓</b>」。调<b>高</b>只保留最鲜明的主体大轮廓、去除背景杂线；调<b>低</b>会描出更多细腻纹理。</li>"
                "<li style='margin-bottom:4px;'><b>弱边缘阈值（边缘上限阈值）代表什么？</b><br>用于 Canny <b>滞后边缘连接</b>：只有与强边缘相连的弱线条才会被保留并延续下去，防止主体线条断断续续。一般保持 <code>160~220</code>，线条太杂时调高、轮廓断裂时调低。</li>"
                "<li><b>3D 转动观察反光细节</b>：开启金属描边后，请务必在 <b>3D 预览</b> 下拖动旋转板体，从不同光线角度检验鎏金描边的反光锐度与连贯性！</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Expand <b>Edge Operations</b>, check <b>Use Metal Outline</b> (only metal outlines apply in Color Silkscreen), tune both thresholds, and rotate in 3D:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Strong Edge Threshold (Lower)</b>: sets how sharp a contrast counts as a <b>definite contour</b>. Higher = cleaner main outlines with fewer stray lines; lower = finer detail lines.</li>"
                "<li style='margin-bottom:4px;'><b>Weak Edge Threshold (Upper)</b>: drives Canny <b>hysteresis linking</b>—keeps weak edges connected to strong ones so contours stay continuous. Typical range: <code>160–220</code>.</li>"
                "<li><b>Rotate in 3D</b>: after enabling Metal Outline, drag to orbit in <b>3D Preview</b> to inspect the metallic reflection details from grazing angles!</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>Tips · 边缘平滑（曲线边缘）：</b>使用金属描边时，可以尝试展开「<b>曲线边缘</b>」开启边缘平滑来提高清晰感、消除碎点碎线；但需注意<b>它会抑制/改变其他部分调节的行为</b>，建议开启前后对比尝试后再决定！",
                "<b>Tip · Curved Edges (Edge Smoothing):</b> With Metal Outline on, try expanding <b>Curved Edges</b> to boost clarity and remove stray dots/lines—just note <b>it can suppress or alter other threshold behaviors</b>, so test both on and off!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (group_edgeOperation) out.append(group_edgeOperation);
            return out;
        };
        st.liveStatus = [enigStatusText]() { return enigStatusText(); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isFront = (m_previewSide == BoardSide::Front);
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            return {
                {AppLang::tr("处于「正面」且已展开「边缘操作」并勾选「使用金属」", "On Front side with 'Edge Operations' & 'Use Metal Outline' enabled"), isFront && edgeOn && metalOn, false},
                {AppLang::tr("已调节正面「强边缘阈值」（当前：%1）", "Adjusted Front 'Strong Edge Threshold' (now: %1)")
                    .arg(s_edgeThresh ? s_edgeThresh->value() : 0),
                 m_tut.tunedEdgeStrongSide[0], false},
                {AppLang::tr("已调节正面「弱边缘阈值」（当前：%1）", "Adjusted Front 'Weak Edge Threshold' (now: %1)")
                    .arg(s_edgeThreshMax ? s_edgeThreshMax->value() : 0),
                 m_tut.tunedEdgeWeakSide[0], false},
                {AppLang::tr("开启金属描边后，在 3D 预览中转动视角观察正面金属反光细节",
                             "After enabling Metal Outline, rotate the 3D view to inspect Front metallic reflection details"),
                 m_tut.rotated3DAfterEdgeSide[0], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Front) {
                return {true, true, AppLang::tr("切回「正面」", "Switch to Front"), [this]() { setPreviewSide(BoardSide::Front); }, true};
            }
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            if (!edgeOn || !metalOn) {
                return {true, true, AppLang::tr("展开「边缘操作」并勾选「使用金属」", "Expand Edge Ops & Check Use Metal"), [this]() {
                    if (check_edgeEnable) check_edgeEnable->setChecked(true);
                    if (check_useMetalEdge) check_useMetalEdge->setChecked(true);
                }, true};
            }
            if (m_previewMode != PreviewMode::Mode3D) {
                return {true, true, AppLang::tr("切换到 3D 预览观察金属反光细节", "Switch to 3D Preview to Inspect Reflections"), [this]() {
                    setPreviewMode(PreviewMode::Mode3D);
                }, true};
            }
            return {};
        };
        steps.append(st);
    }

    // Step 6: 正面④：调节「敷铜层较深阈值」（彩丝印下的 35 μm 微起伏）
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_front_copper");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("正面 4/4", "Front 4/4"); };
        st.menuTitleText = []() { return AppLang::tr("正面④：敷铜层较深阈值（35 μm 彩印微起伏）", "Front 4/4: Copper Depth (35 um Emboss)"); };
        st.titleText = []() { return AppLang::tr("正面调参④：调节「敷铜层较深阈值」塑造浮雕质感", "Front Tuning 4/4: Copper Depth for 35 um Relief"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>虽然彩色丝印盖在最表层，但下方是否铺设 <b>35 μm（1 oz）铜箔</b> 仍由「<b>敷铜层较深阈值</b>」决定：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>立体浮雕层次</b>：在 3D 预览侧光或实物逆光下，铺铜区会微微隆起，让主体与背景产生精致的压纹手感；</li>"
                "<li><b>灵活开关</b>：拖动滑杆找到主体浮雕最自然的分区；如果想让整面完全平整也可以拖到 <code>256</code>（不铺铜）或 <code>-1</code>（全铺铜）。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Under full-color UV silkscreen, <b>Copper Depth Threshold</b> controls where <b>35 um (1 oz) copper</b> sits beneath the print:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Embossed Texture</b>: under grazing light in 3D (and on real PCBs), copper zones gently raise the UV print for subtle tactile relief;</li>"
                "<li><b>Full Control</b>: drag until the subject relief looks balanced, or set <code>256</code> (none) / <code>-1</code> (full copper) for a completely flat surface.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>3D 观察技巧：</b>在 3D 预览里滚轮放大并用 <code>Shift+左键</code> 调低光源角度，可以清晰看到彩印下的 35 μm 铜厚微起伏！",
                "<b>3D Tip:</b> Zoom in and Shift+Left-drag the light lower in 3D Preview to see the 35 um buried copper relief clearly!");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() { return sliderWithLabel(s_copperDepth); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isFront = (m_previewSide == BoardSide::Front);
            return {
                {AppLang::tr("当前处于「正面」编辑", "Currently editing Front side"), isFront, false},
                {AppLang::tr("调节一次正面「敷铜层较深阈值」（当前：%1）", "Adjust Front 'Copper Depth Threshold' (now: %1)")
                    .arg(s_copperDepth ? s_copperDepth->value() : 0),
                 m_tut.tunedCopperDepthSide[0], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Front) {
                return {true, true, AppLang::tr("切回「正面」", "Switch to Front"), [this]() { setPreviewSide(BoardSide::Front); }, true};
            }
            return {};
        };
        steps.append(st);
    }

    // Step 7: 换到「背面」①：独立调节背面裸露金属
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_back_metal");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("背面 1/4", "Back 1/4"); };
        st.menuTitleText = []() { return AppLang::tr("换到背面①：独立调节背面裸露金属", "Switch to Back 1/4: Back Exposed Gold"); };
        st.titleText = []() { return AppLang::tr("切换到「背面」重复调参①：背面裸露金属", "Switch to Back Side 1/4: Back Exposed Gold"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>正面已完成！现在点击预览区上方「<b>背面</b>」（或下方一键按钮）翻到背面：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>切换到背面后，右侧所有阈值、描边与网点都会自动切换到<b>背面独立参数</b>，不会覆盖你刚刚调好的正面；</li>"
                "<li>同样按需调节背面「<b>金色/银色判定</b>」到合适比例（沉金 ≤ 20%），或拉到 <b><code>360</code></b> 完全不开成片金属。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Front side is done! Now click <b>Back</b> above the preview (or the button below) to flip over:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>All right-panel sliders and edge settings switch cleanly to <b>Back-side independent parameters</b> without touching your Front setup;</li>"
                "<li>Tune Back <b>Gold / Silver Threshold</b> to taste (ENIG ≤ 20%), or drag to <b><code>360</code></b> to disable patchy metal.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>小提示：</b>翻到背面后，左侧 3D 视口会自动旋转展示背面彩印与金属效果！",
                "<b>Tip:</b> Switching to Back automatically flips the 3D viewport to face the back side!");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() -> QVector<QWidget*> {
            if (m_previewSide != BoardSide::Back && m_btnSideBack) return {m_btnSideBack};
            return sliderWithLabel(s_gold);
        };
        st.liveStatus = [enigStatusText]() { return enigStatusText(); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isBack = (m_previewSide == BoardSide::Back);
            const int v = s_gold ? s_gold->value() : 0;
            return {
                {AppLang::tr("已切换到「背面」编辑", "Switched to Back side"), isBack, false},
                {AppLang::tr("调节一次背面「金色/银色判定」（当前：%1%2）", "Adjust Back 'Gold / Silver Threshold' (now: %1%2)")
                    .arg(v).arg(v >= Regions::NoMetalThreshold ? AppLang::tr(" · 已完全不开", " · Off") : QString()),
                 m_tut.tunedGoldSide[1], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Back) {
                return {true, true, AppLang::tr("立即切换到「背面」", "Switch to Back Side Now"), [this]() { setPreviewSide(BoardSide::Back); }, true};
            }
            return {
                true, true,
                AppLang::tr("背面设为 360（完全不开成片金属）", "Set Back to 360 (Disable Patchy Metal)"),
                [this]() { if (s_gold) s_gold->setValue(Regions::NoMetalThreshold); },
                false
            };
        };
        steps.append(st);
    }

    // Step 8: 背面②：紧接着开启背面细碎小点清除
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_back_speck");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("背面 2/4", "Back 2/4"); };
        st.menuTitleText = []() { return AppLang::tr("背面②：开启背面细碎小点清除", "Back 2/4: Enable Back Speck Removal"); };
        st.titleText = []() { return AppLang::tr("背面调参②：开启背面「细碎小点」清除噪点", "Back Tuning 2/4: Clear Isolated Back Specks"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>同样在调完背面金属阈值后，展开背面的「<b>细碎小点</b>」分组并将面积调到 <b>20 左右</b>，清除背面零星孤立碎点。</p>",
                "<p style='margin:0 0 6px 0;'>Just like the Front side, enable <b>Speck Removal</b> on Back and set Speck Area to ~<b>20 px</b> to clean stray isolated metal/mask flecks.</p>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>独立生效：</b>正反两面的细碎小点面积互不干扰，可根据背面图案细腻度单独设定。",
                "<b>Independent:</b> Back speck area is stored independently from Front so each side stays crisp.");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupSpeck) out.append(m_groupSpeck);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isBack = (m_previewSide == BoardSide::Back);
            const bool speckOn = check_speckEnable && check_speckEnable->isChecked();
            const int area = s_speckArea ? s_speckArea->value() : 0;
            return {
                {AppLang::tr("当前处于「背面」且已展开启用「细碎小点」", "On Back side with 'Speck Removal' enabled"), isBack && speckOn, false},
                {AppLang::tr("将背面「细碎小点面积」调到 20 及以上（当前：%1 像素，推荐 20 左右）",
                             "Set Back 'Speck Area' to 20+ px (now: %1 px, rec. ~20)").arg(area),
                 area >= 20, false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Back) {
                return {true, true, AppLang::tr("切到「背面」", "Switch to Back"), [this]() { setPreviewSide(BoardSide::Back); }, true};
            }
            const bool on = check_speckEnable && check_speckEnable->isChecked();
            return {
                true, true,
                on ? AppLang::tr("背面一键设为 20 像素", "Set Back to 20 px")
                   : AppLang::tr("展开背面「细碎小点」并设为 20 像素", "Enable Back Speck Removal (20 px)"),
                [this]() {
                    if (check_speckEnable) check_speckEnable->setChecked(true);
                    if (s_speckArea && s_speckArea->value() < 20) s_speckArea->setValue(20);
                },
                !on
            };
        };
        steps.append(st);
    }

    // Step 9: 背面③：金属描边 + 强/弱边缘阈值 + 3D 旋转观察金属反光细节 + 曲线边缘 Tips
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_back_edge");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("背面 3/4", "Back 3/4"); };
        st.menuTitleText = []() { return AppLang::tr("背面③：金属描边、强弱阈值与 3D 反光观察", "Back 3/4: Metal Outline, Thresholds & 3D Check"); };
        st.titleText = []() { return AppLang::tr("背面调参③：开启背面金属描边并在 3D 中观察反光", "Back Tuning 3/4: Back Metal Outline & 3D Check"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>为背面图案也加上精致的金属勾线：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>展开背面「<b>边缘操作</b>」并勾选「<b>使用金属</b>」；</li>"
                "<li style='margin-bottom:4px;'>根据背面图案复杂度，分别调节「<b>强边缘阈值</b>」（筛掉背景杂线）与「<b>弱边缘阈值</b>」（保证主轮廓连贯不断）；</li>"
                "<li>开启金属描边后，请同样在 <b>3D 预览</b> 中转动视角观察背面金属描边的反光细节！</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Repeat the metal outline workflow for your Back artwork:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>Expand <b>Edge Operations</b> on Back and check <b>Use Metal Outline</b>;</li>"
                "<li style='margin-bottom:4px;'>Tune both <b>Strong Edge Threshold</b> and <b>Weak Edge Threshold</b> to fit the back artwork's contrast;</li>"
                "<li>Rotate the <b>3D Preview</b> to inspect the back metallic outline reflections!</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>Tips · 边缘平滑（曲线边缘）：</b>同样可以尝试打开「<b>曲线边缘</b>」提升背面金线清晰度、消除碎点碎线；但注意<b>它会抑制/改变部分其他调节的行为</b>，建议对比后再取舍！",
                "<b>Tip · Curved Edges (Edge Smoothing):</b> Try enabling <b>Curved Edges</b> to sharpen back outlines and remove stray flecks—keep in mind <b>it may suppress or alter other threshold behaviors</b>, so compare on vs. off!");
        };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (group_edgeOperation) out.append(group_edgeOperation);
            return out;
        };
        st.liveStatus = [enigStatusText]() { return enigStatusText(); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isBack = (m_previewSide == BoardSide::Back);
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            return {
                {AppLang::tr("处于「背面」且已展开「边缘操作」并勾选「使用金属」", "On Back side with 'Edge Operations' & 'Use Metal Outline' enabled"), isBack && edgeOn && metalOn, false},
                {AppLang::tr("已调节背面「强边缘阈值」（当前：%1）", "Adjusted Back 'Strong Edge Threshold' (now: %1)")
                    .arg(s_edgeThresh ? s_edgeThresh->value() : 0),
                 m_tut.tunedEdgeStrongSide[1], false},
                {AppLang::tr("已调节背面「弱边缘阈值」（当前：%1）", "Adjusted Back 'Weak Edge Threshold' (now: %1)")
                    .arg(s_edgeThreshMax ? s_edgeThreshMax->value() : 0),
                 m_tut.tunedEdgeWeakSide[1], false},
                {AppLang::tr("开启金属描边后，在 3D 预览中转动视角观察背面金属反光细节",
                             "After enabling Metal Outline, rotate the 3D view to inspect Back metallic reflection details"),
                 m_tut.rotated3DAfterEdgeSide[1], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Back) {
                return {true, true, AppLang::tr("切到「背面」", "Switch to Back"), [this]() { setPreviewSide(BoardSide::Back); }, true};
            }
            const bool edgeOn = check_edgeEnable && check_edgeEnable->isChecked();
            const bool metalOn = check_useMetalEdge && check_useMetalEdge->isChecked();
            if (!edgeOn || !metalOn) {
                return {true, true, AppLang::tr("展开背面「边缘操作」并勾选「使用金属」", "Expand Back Edge Ops & Check Use Metal"), [this]() {
                    if (check_edgeEnable) check_edgeEnable->setChecked(true);
                    if (check_useMetalEdge) check_useMetalEdge->setChecked(true);
                }, true};
            }
            if (m_previewMode != PreviewMode::Mode3D) {
                return {true, true, AppLang::tr("切换到 3D 预览观察背面金属反光", "Switch to 3D Preview to Inspect Back Reflections"), [this]() {
                    setPreviewMode(PreviewMode::Mode3D);
                }, true};
            }
            return {};
        };
        steps.append(st);
    }

    // Step 10: 背面④：调节背面「敷铜层较深阈值」
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_back_copper");
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("背面 4/4", "Back 4/4"); };
        st.menuTitleText = []() { return AppLang::tr("背面④：调节背面敷铜层较深阈值", "Back 4/4: Back Copper Depth"); };
        st.titleText = []() { return AppLang::tr("背面调参④：调节背面「敷铜层较深阈值」", "Back Tuning 4/4: Back Copper Depth Threshold"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>最后调节背面的「<b>敷铜层较深阈值</b>」，让背面彩印下方同样拥有你想要的 35 μm 铺铜浮雕层次（或拖到 256 关闭铺铜保持全平）。</p>",
                "<p style='margin:0 0 6px 0;'>Now tune <b>Copper Depth Threshold</b> on the Back side to shape its 35 um copper relief beneath the color print (or drag to 256 for a flat copper-free back).</p>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>快完成了：</b>调完这一步，正反两面所有图案与金属层次就都调好了，下一步我们给双面挂件开一个精准贯通的钥匙链孔！",
                "<b>Almost there:</b> Once this is tuned, both front and back layers are ready—next we'll add a through-hole keychain cutout!");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBasic; };
        st.targetWidgets = [this, sliderWithLabel]() { return sliderWithLabel(s_copperDepth); };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool isBack = (m_previewSide == BoardSide::Back);
            return {
                {AppLang::tr("当前处于「背面」编辑", "Currently editing Back side"), isBack, false},
                {AppLang::tr("调节一次背面「敷铜层较深阈值」（当前：%1）", "Adjust Back 'Copper Depth Threshold' (now: %1)")
                    .arg(s_copperDepth ? s_copperDepth->value() : 0),
                 m_tut.tunedCopperDepthSide[1], false}
            };
        };
        st.quickAction = [this]() -> TutorialStep::QuickAction {
            if (m_previewSide != BoardSide::Back) {
                return {true, true, AppLang::tr("切到「背面」", "Switch to Back"), [this]() { setPreviewSide(BoardSide::Back); }, true};
            }
            return {};
        };
        steps.append(st);
    }

    // Step 9: 最后开孔并更改任意预设位置
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_keyhole");
        st.isNewFeature = true;
        st.dock = TutorialStep::DockHint::PreviewBottom;
        st.keepPreviewBright = true;
        st.badgeText = []() { return AppLang::tr("开孔定位", "Keychain Hole"); };
        st.menuTitleText = []() { return AppLang::tr("开启钥匙链贯通孔并更改任意预设位置", "Enable Keychain Hole & Change Preset Position"); };
        st.titleText = []() { return AppLang::tr("最后一步操作：开启钥匙链孔并改选任意预设位置", "Final Tuning: Enable Keychain Hole & Pick a Preset"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 6px 0;'>双面彩色 PCB 非常适合做成钥匙扣/吧唧挂件！在「<b>板框外形（圆角 / 钥匙链孔）</b>」分组中：</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>勾选「启用钥匙链贯通孔」</b>：正反两面自动精准对齐贯通开孔，3D 视图中可直接看到贯通孔壁；</li>"
                "<li style='margin-bottom:4px;'><b>切换「开孔预设位置」</b>：请从默认位置改为<b>任意其他预设位置</b>（如左上角、右上角、左侧居中、底部居中等），避开人物关键部位；</li>"
                "<li><b>可选微调</b>：也可顺手试试圆角半径与「金属包边环（PTH）」开关。</li>"
                "</ul>",
                "<p style='margin:0 0 6px 0;'>Double-sided color PCBs make awesome keychain charms! In <b>Board Shape (Corners / Keychain Hole)</b>:</p>"
                "<ul style='margin:4px 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'><b>Check 'Enable Keychain Through-Hole'</b>: aligned automatically through both Front &amp; Back in 2D, 3D, DXF, and .eprj3;</li>"
                "<li style='margin-bottom:4px;'><b>Change 'Hole Position Preset'</b>: pick any other preset position (e.g. Top Left, Top Right, Left Center) so the hole avoids key art details;</li>"
                "<li><b>Optional</b>: also try Corner Radius and the Metal Plated Ring (PTH) toggle.</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>出稿即同步：</b>启用开孔并选好预设位置后，导出 <b>.eprj3</b> 工程会自动生成原生圆角板框与 PTH/NPTH 贯通焊盘孔，可直接打样！",
                "<b>Export-ready:</b> Your rounded corners and PTH/NPTH keychain hole automatically export into native <b>.eprj3</b> projects ready for fabrication!");
        };
        st.safeAutoExpandGroup = [this]() { return m_groupBoardShape; };
        st.targetWidgets = [this]() -> QVector<QWidget*> {
            QVector<QWidget*> out;
            if (m_groupBoardShape) out.append(m_groupBoardShape);
            return out;
        };
        st.checkItems = [this]() -> QVector<TutorialStep::CheckItem> {
            const bool holeOn = check_holeEnable && check_holeEnable->isChecked();
            const QString presetText = combo_holePreset ? combo_holePreset->currentText() : QString();
            return {
                {AppLang::tr("已勾选「启用钥匙链贯通孔」", "'Enable Keychain Through-Hole' checked"), holeOn, false},
                {AppLang::tr("已将「开孔预设位置」改为任意其他预设位置（当前：%1）", "Changed 'Hole Position Preset' to another preset (now: %1)").arg(presetText),
                 m_tut.changedHolePreset, false}
            };
        };
        steps.append(st);
    }

    // Step 10: 彩色双面艺术画教程完成祝贺页
    {
        TutorialStep st;
        st.id = QStringLiteral("ds_congrats");
        st.dock = TutorialStep::DockHint::Center;
        st.keepPreviewBright = false;
        st.badgeText = []() { return AppLang::tr("进阶完成", "Complete"); };
        st.menuTitleText = []() { return AppLang::tr("恭喜完成彩色双面艺术画新手教程", "Color Double-Sided Guide Complete"); };
        st.titleText = []() { return AppLang::tr("恭喜完成彩色双面艺术画新手教程！", "Congratulations! Color Double-Sided Guide Complete!"); };
        st.bodyHtml = []() {
            return AppLang::tr(
                "<p style='margin:0 0 8px 0;'>你已经完整掌握了<b>彩色双面艺术画</b>的核心实战流程：双面彩丝印切换与 3D 翻转查看、正反独立调节裸露金属（合适或 360 完全不开）、金属描边与强/弱边缘阈值调校、35 μm 敷铜浮雕，以及贯通钥匙链孔预设定位！</p>"
                "<p style='margin:0 0 6px 0;'><b>接下来推荐尝试：</b></p>"
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>点右侧「<b>导出 .eprj3 工程</b>」：若已开启嘉立创 EDA 半离线/离线客户端，导出后可直接<b>一键导入进入 3D 预览</b>，或<b>一键 PCB 打样直达在线下单页</b>；</li>"
                "<li>点 3D 顶部「<b>3D 灯光/材质...</b>」微调三点光源、影棚 IBL 与各层反射率，欣赏你的专属双面作品！</li>"
                "</ul>",
                "<p style='margin:0 0 8px 0;'>You've mastered the full <b>Color Double-Sided PCB Art</b> workflow—double-sided 3D inspection, independent Front/Back exposed gold, metal outlines with strong/weak Canny edge tuning, 35 um copper relief, and keychain through-hole presets!</p>"
                "<p style='margin:0 0 6px 0;'><b>Recommended next steps:</b></p>"
                "<ul style='margin:0 0 0 18px; padding:0;'>"
                "<li style='margin-bottom:4px;'>Click <b>Export .eprj3 Project</b>: with JLCEDA Pro in Half-Offline/Offline mode, you can <b>One-Click Import to 3D Preview</b> or <b>One-Click PCB Order</b> straight to the order page;</li>"
                "<li>Open <b>3D Light/Mat...</b> to fine-tune studio lights and per-layer reflectance!</li>"
                "</ul>");
        };
        st.tipHtml = []() {
            return AppLang::tr(
                "<b>随时可重开：</b>顶部 <b>「选项 → 新手调参引导教程」</b> 中可随时重开基础透光教程或彩色双面教程；引导卡右上角也可随时调整缩放比例。祝你做出惊艳的彩色双面 PCB 作品！",
                "<b>Reopen anytime:</b> Replay either Basic or Color Double-Sided guides from <b>Option → Interactive Tuning Guides</b>. Enjoy creating!");
        };
        st.nextButtonText = []() {
            return AppLang::tr("完成并自由探索", "Finish & Explore");
        };
        steps.append(st);
    }

    return steps;
}

bool MainWindow::isTutorialBasicModeLocked() const
{
    return m_tutorialLockBasicMode && m_tutorial && m_tutorial->isActive();
}

void MainWindow::startTutorial(bool markCompletedOnDismiss, int stepIndex, bool lockBasicMode)
{
    if (!m_tutorial) setupTutorial();
    if (!m_tutorial) return;
    m_tut = {};
    m_tut.initialHolePreset = combo_holePreset ? combo_holePreset->currentIndex() : 0;
    m_tutorialTrack = TutorialTrack::BasicBacklit;
    m_tutorialLockBasicMode = lockBasicMode;
    if (lockBasicMode) {
        if (m_artMode != ArtMode::Backlit) setArtMode(ArtMode::Backlit, false);
        if (m_silkMode != SilkMode::Normal) setSilkMode(SilkMode::Normal);
    }
    m_tutorial->setSteps(buildBasicTutorialSteps());
    m_tutorial->start(stepIndex, markCompletedOnDismiss);
    updateModeUIState();
}

void MainWindow::startColorDoubleSidedTutorial(int stepIndex)
{
    if (!m_tutorial) setupTutorial();
    if (!m_tutorial) return;
    m_tut = {};
    m_tut.initialHolePreset = combo_holePreset ? combo_holePreset->currentIndex() : 0;
    m_tutorialTrack = TutorialTrack::ColorDoubleSided;
    m_tutorialLockBasicMode = false;
    updateModeUIState();
    m_tutorial->setSteps(buildColorDoubleSidedTutorialSteps());
    m_tutorial->start(stepIndex, true);
}
