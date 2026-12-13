---
name: pcb-lightgraph-mcp
version: 1.7.0
description: "用内置 MCP 服务操作 PCB_lightgraph 桌面应用：把 2D 插画调成可制造的 PCB 分层图纸（铜/阻焊/丝印/透光），导入图片、调参、截图核对、导出四层图纸。当用户要求把图片做成 PCB 艺术画/灯光画，或提到 PCB_lightgraph 时使用。"
---

# PCB_lightgraph MCP 操作说明 (v1.7.0)

PCB_lightgraph 启动后自带一个 MCP 服务，把整个界面变成可编程接口。你（agent）通过它导入图片、拖滑杆、开关分组、截图核对效果、导出图纸。

## 连接

- 端点：`POST http://127.0.0.1:18765/mcp`，JSON-RPC 2.0，只监听本机回环。
- **应用必须先在运行**。端口连不上就请用户启动 PCB_lightgraph（默认就开着 MCP；`PCBLG_MCP_DISABLE=1` 会关掉，`PCBLG_MCP_PORT` 可改端口）。
- 握手顺序：`initialize` → `notifications/initialized`（通知，**不能带 id**）→ `tools/call`。
- 工具返回是 JSON 文本（在 `result.content[0].text` 里），截图另带一个 image block。

## 工具一览

| 工具 | 干什么 |
| --- | --- |
| `app_state` | 一次读全部关键状态（见下） |
| `ui_list` / `ui_get` | 列控件 / 读单个控件（id、类型、值、分组展开态） |
| `ui_act` | 操作控件：滑杆 `set`+整数；复选框 `set`+布尔；下拉 `set`/`select`+索引或精确文本；单选 `click`；分组 `expand`/`collapse`。滑杆可加 `durationMs:0` 跳过动画 |
| `project_open` / `project_save` | 打开图片/`.pcblg` 工程、保存工程 |
| `preview_screenshot` | 截图落盘（`view`、`maxWidth`、`path`），给你看图用 |
| `preview_state` / `preview_zoom` / `preview_pointer` | 预览区状态 / 缩放 / 模拟鼠标 |
| `layers_export` | 导出四层图纸（`directory`，按工艺自动命名 ENIG/HASL/OSP） |

预览视图名：`composite`（合成）、`Top_Copper`、`Top_Mask`、`Top_Silk`、`Bottom_Mask`。

`app_state` 里最有用的是：`imageLoaded`、`sourceSize`、`enig.percent`（沉金/金属占比）、`edge.enabled`（边缘是否真的生效）、`curveEdge.effectiveRadius`、`globalMesh`、`speck`、`regionEdges`（各区域选中态与局部描边状态）、`render.active`（cpu/gpu）、`renderMs`。

## 常用控件 id

| 控件 | id | 备注 |
| --- | --- | --- |
| 阻焊颜色 | `maskColor` | 索引：0蓝 1黑 2红 3绿 4白 5黄 6紫 |
| 表面工艺 | `surfaceFinish` | 0沉金 1喷锡 2OSP玫瑰金 |
| 金/银判断 | `goldThreshold` | `-1~360`（`-1` 全部开窗铺铜，`360` 无金属） |
| 丝印阈值 | `silkThreshold` | `-1~256`（`-1` 全部触发，`256` 全部不触发） |
| 底部透光阈值 | `transThreshold` | `0~255` |
| 覆铜层较深阈值 | `global_copperDepth` | `-1~256`；过渡色带下界（上界是 `silkThreshold`；`-1` 全触发，`256` 全不触发） |
| 边缘操作组 | `groupEdgeOperation` | **默认关闭**；expand=启用，collapse=关闭 |
| 描边 / 边缘增强 | `edgeStroke` / `edgeEnhance` | `click` 切换 |
| 使用金属 / 裸露金属勾线 | `useMetalEdge` / `exposeMetalEdge` | 裸露金属勾线会将金属线周围开窗露铜 |
| 金属勾线线宽 | `edgeWidth` | 1~20 像素 |
| 强/弱边缘阈值 | `global_edgeMin` / `global_edgeMax` | Canny 低/高阈值 |
| 曲线边缘 | `groupEdgeSmooth` / `edgeSmoothEnable` / `edgeSmoothRadius` | 半径 0~12 |
| 全局网点 | `globalMeshEnable` + `globalMeshShape/Arrangement/Polarity/Pitch/Angle/Jitter/GrayMin/GrayMax/Variation` | 形状：`0`圆孔 `1`方孔 `2`不规则圆点 `3`不规则方块；排列：`0`自适应灰度 `1`网格排列（首选） `2`交错 `3`散乱；极性：`0`越亮越实心 `1`越亮越透 |
| 细碎小点 | `speckEnable` / `speckMinArea` | 面积 0~200 像素（含被金属线围住的封闭小碎点） |
| 抗锯齿显示 | `antialiasDisplay` | 关掉后预览最多 5 色，适合核对分色 |
| 区域选择与工具 | `regionList` / `regionTool` / `regionOperation` | 工具：`0`选择 `1`矩形 `2`套索 `3`画笔 `4`魔棒 `5`智能套索；操作：`0`新增 `1`增选 `2`减选 |
| 区域排除开关 | `local_meshExclude` / `local_edgeExcludeStroke` | 关闭本区域网点渲染（如眼睛细节）/ 仅关闭本区域描边或增强 |
| 区域局部覆盖 | `local_meshEnable` / `local_edgeOverrideGlobal` | 仅本区域启用网点 / 覆盖全局边缘（`local_mesh*`、`local_edge*`） |
| 渲染与语言 | `renderBackendAuto` / `Cpu` / `Gpu`，`langZhCN` / `langEn` | `click` 切换渲染后端或中英文界面 |

区域级阈值参数用 `local_<参数>`（如 `local_goldThresh`、`local_silkThresh`、`local_copperDepth`、`local_speckArea`），选中区域后可单独覆盖全局，且同样支持 `-1` 与 `256/360` 极值开关。

## 基础工作流

用户丢来一张图要做 PCB 画，照这个顺序来：

1. **先看原图**：主体是什么、主色调、轮廓复杂度，心里有个目标。
2. **连接并导入**：`project_open` 打开图片，`app_state` 确认 `imageLoaded: true`，稍等 1~2 秒再截图（渲染是异步的）。
3. **调参的总目标和节奏**：出图尽量像原图——至少够简洁，主体轮廓要能明显看出来。**每调一步就 `preview_screenshot`（composite）看一眼再动下一步**，别连着调好几步才看图；每个参数都尽量调到合适，别跳过"看起来差不多"的。细节表达最容易被忽略的是过渡色和金属描边这一对：**金属描边是"边"的细节补充，过渡色是"面"的细节补充**——一个管轮廓线够不够清楚，一个管大色块里面有没有内容，两个都刚刚好画面才立得住。
4. **阻焊颜色**：选和画面主体整体契合的颜色。**主体是白色时也优先选黑色阻焊**——白色的处理逻辑不一样，更适合人工微调，别给自动流程找麻烦。
5. **金属工艺**：没有特殊风格需求就选 OSP（偏玫瑰金）或沉金（例如`surfaceFinish` = 2）。
6. **丝印**：调 `silkThreshold`，边调边截图，直到丝印部分细节合适。
7. **过渡色（`global_copperDepth`，覆铜层较深阈值）**：灰度落在它和 `silkThreshold` 之间的像素会敷铜，渲染成一种接近阻焊的过渡色（比阻焊稍浅、不到丝印）。它是过渡色带的下界，是拉开画面层次的关键滑杆，两种用法看目标选：
   - **调高**（贴近丝印阈值）：只有较亮区域敷铜，浅色部分勾出清晰、大小适中的主体轮廓——主体轮廓不清楚时先用这个；
   - **调低**（压进暗部）：中暗调也敷铜，大面积暗块（黑发、阴影）被拆成"敷铜/裸基材"两层，发丝走向、阴影进深这些内部结构就显出来了，且不引入新颜色。
   常见做法是先调高找到主体轮廓，再往回调低抠暗部细节。它是**面的细节补充**：带太窄，大色块平死；带太宽，画面发糊发脏——刚好让暗部裂出结构、亮部保住轮廓就停。
   - **建议**：一般调到过渡色深色和浅色面积看出来面积差不多为较好。
   - **局限性**：在黑色和白色阻焊情况下作用看起来不太明显（所以你调节的时候不太方便）
8. **描边勾线**：`expand` 打开「边缘操作」（默认是关的），`click` 选「描边」，勾选 `useMetalEdge`。然后看渲染图：
   - 金属线太细看不清 → 调大 `edgeWidth`，一般 1~3 像素最好；
   - 勾线太乱太复杂 → 这是 Canny：`global_edgeMin` 是低阈值、`global_edgeMax` 是高阈值。碎线多就调高 `global_edgeMin`；轮廓断、出不来就调低它；`global_edgeMax` 一般 200 不动，还嫌乱再往上调。
   - 反复观察调整，直到描边整体看着合适。它是**边的细节补充**：多了抢面、碎了显脏，少了边发虚——刚好让轮廓读得清、又不抢过渡色的活就停。
9. **网点过渡**（作者强烈强烈推荐开启，但需要调节）：用于解决丝印和阻焊颜色交界处如果还是突兀的问题，开 `globalMeshEnable`，然后：`globalMeshAngle` = 30；调高 `globalMeshGrayMin`（比如 30）、调低 `globalMeshGrayMax`（比如 60）——目的是让深色区和亮区尽量保留原样、只有中间调走网点，别搞成全屏网点；`globalMeshVariation`（斑点起伏）调到 30 左右。即使放大会导致细节不清楚，但是对于明暗的表达会有很大帮助。所以一般的做法是把上下区间压到需要过度的部分，比如人物头发，阴影等（这样整体效果会很好）。
10. **细节处理**：
   - （可选但推荐）若图片中有过多细碎小点过多或整体看起来比较脏，中打开“细碎小点”调整“细碎小点面积”值，如50~100，这样可以清除孤立的噪点和小碎块。
   - （可选）若丝印和阻焊交界处是锯齿状的，可以尝试在边缘操作-曲线边缘 调高平滑半径 例如到5。
11. **特殊区域处理** ：
   （可选但不推荐，除非用户要求某处特殊处理或你认为有把握）展开“区域选择” 用合适的选区工具选中你想处理的区域，进行区域特殊设置，如某个地方的金属色小块，你想要特殊的消掉，你可以创建选区然后调节金属阈值来消除。注意：你需要注意当前选中哪个区域。
12. **收尾**：先询问用户是否满意，满意后 `project_save` 存 `.pcblg` 工程，`layers_export` 导出四层图纸，把 `enig.percent` 等关键数字报给用户。

## 补充说明与参考示例

- **网点补充**：`globalMeshArrangement` 默认首选 `1`（网格排列），另有 `0` 自适应灰度（按灰度动态变化网点大小与间距）、`2` 交错、`3` 散乱。网点只在阻焊（含敷铜深浅）与丝印之间互为点阵补灰度，**不会影响或附着在金属/沉金区域上**。
- **选区与 `.pcblg` 补充**：`regionTool = 5`（智能套索）沿目标边界勾画后按颜色自动吸附，且保证内部无孔洞、单连通、手绘区域全包含；`.pcblg` 保存最终不规则像素边界（含孔洞）与参数快照，不存操作历史。
- **局部精细排除（不改全局、不需开全套覆盖）**：
  - 开着全局网点时，选中眼睛等精细部位直接勾选 `local_meshExclude`（关闭本区域网点渲染）和 `local_edgeExcludeStroke`（仅关闭本区域描边/增强），即可保住清晰细节。
  - 若局部出现多余白色丝印或杂金属反光，框选后将 `local_silkThresh` 设为 `256` 或 `local_goldThresh` 设为 `360` 即可局部抹除。
- **参考示例（以下仅作一个实际案例参考，不作为固定教程）**：
  - 某组红阻焊（`2`）+ 沉金（`0`）的高对比插画参考配置：`goldThreshold=145`、`silkThreshold=141`、`global_copperDepth=23`；开启金属描边与裸露金属勾线（`exposeMetalEdge=true`、`edgeWidth=3`、`global_edgeMin=19`、`global_edgeMax=129`、`edgeSmoothRadius=12`）；细碎小点 `speckMinArea=44`；全局网点使用 `globalMeshArrangement=1`（网格排列）、`angle=10`、`pitch=11`、`grayMin=20`、`grayMax=66`、`variation=0`；配合 4 个区域分别处理背景清杂（`local_silkThresh=256`、`local_goldThresh=360`、`local_edgeExcludeStroke=true`）与眼睛局部保细节（`local_meshExclude=true`、`local_edgeExcludeStroke=true`）。

## 注意

- 边缘操作默认关闭，`app_state.edge.enabled` 才是实际生效状态，改完参数记得回读确认。
- 改滑杆、开关都会触发重渲染，`renderMs` 能看出这次渲染花了多久。
- 想核对分色就把 `antialiasDisplay` 关掉（预览最多 5 色，所见即出稿配色）。
- 如果选择“沉金”工艺，那么需要注意沉金区域不能超过20%，（app_state 返回的 enig.percent 就是沉金比例）喷锡和OSP不受影响不用注意。
- 还有许多功能和它们的搭配效果没有介绍到，可以自由探索