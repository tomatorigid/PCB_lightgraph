---
name: pcb-lightgraph-mcp
version: 1.9.0-dev
description: "用内置 MCP 服务操作 PCB_lightgraph 桌面应用：把 2D 插画调成可制造的 PCB 分层图纸（铜/阻焊/丝印/透光，支持透光/双面艺术画与普通/彩色丝印），支持 3D 金属质感与灯光材质预览、圆角/钥匙链圆孔与长条圆角开槽/外置挂耳、DXF/SVG 矢量板框、全程无锁裁剪调节、拖拽导入与提高兼容性开关、双板背光驱动电路与嘉立创 EDA 真原理图/PCB 及 2D 热仿真、截图核对，以及导出图层、.eprj3 工程与非阻塞触发嘉立创 EDA 专业版 3D 预览。当用户要求把图片做成 PCB 艺术画/灯光画，或提到 PCB_lightgraph 时使用。"
---

# PCB_lightgraph MCP 操作说明 (v1.9.0-dev)

PCB_lightgraph 启动后自带一个 MCP 服务，把整个界面变成可编程接口。你（agent）通过它导入图片、切换 2D/3D 与正背面视角、拖滑杆、开关分组、截图核对效果，并导出分层图纸或嘉立创 EDA 专业版 `.eprj3` 工程。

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
| `ui_act` | 操作控件：滑杆 `set`+整数；复选框 `set`+布尔；下拉 `set`/`select`+索引或精确文本；单选/按钮 `click`；分组 `expand`/`collapse`。滑杆可加 `durationMs:0` 跳过动画 |
| `project_open` / `project_save` | 打开图片或 `.pcblg` 工程（支持可选 `backPath`、`artMode`: `backlit`/`double_sided`、`silkMode`: `normal`/`color`）、保存工程 |
| `preview_screenshot` | 截图落盘（`view`、`maxWidth`、`path`；3D 视图支持可选相机参数 `yaw`、`pitch`、`distance`），给你看图用 |
| `preview_state` / `preview_zoom` / `preview_pointer` | 预览区状态 / 缩放 / 模拟鼠标 |
| `layers_export` | 导出生产图层到 `directory`（透光艺术画 4 层 / 双面艺术画 6 层，按工艺自动命名 ENIG/HASL/OSP） |
| `eprj3_export` | 导出嘉立创 EDA 专业版 `.eprj3` 文件夹工程（`directory`、`projectName`、可选 `widthMm`、`heightMm`、`simplifyContours`，生成在 `directory/projectName/` 下） |
| `jlc_open_3d` | **非阻塞**启动嘉立创 EDA 一键导入 `.eprj3` 并进入 3D 预览（可选 `eprj3FilePath`，省略时默认使用最近一次 `eprj3_export` 产物），立即返回 |
| `jlc_3d_status` | **非阻塞**轮询嘉立创 EDA 一键导入与 3D 预览的实时进度（`state`: `idle`/`detecting`/`running`/`done`/`error`、`percent`: 0..100、`stage`、`elapsedMs`） |
| `backlight_config` | 配置双板背光电路板与铜柱结构（光源类型 `0`多点贴片/`1`固定灯丝26·38·53mm、铜柱规格与高度、USB/锂电供电与充电 IC、物理开关/按键/电容触摸调光、封装、接口位置、拼版方式），设 `autoLayout:true` 可一键自动布灯并刷新 3D 双板叠装与实时电气核算 |
| `backlight_open_in_eda` / `backlight_sync_from_eda` / `backlight_eda_status` | **标准 2 步嘉立创真电路流程（非阻塞）**：① `backlight_open_in_eda` 直接在嘉立创 EDA 专业版中创建工程、放置立创官方原理图符号并连线标网、无弹窗导入 PCB 真实封装并按物理坐标摆好器件/板框/铜柱孔，同时回读真实 PCB 坐标；② 若在 EDA 中拖动了器件，可调用 `backlight_sync_from_eda` 实时回读最新 PCB 坐标（两者均通过 `backlight_eda_status` 轮询进度） |
| `backlight_simulate` | 运行背光驱动电路非线性 LED I-V 电压扫描、**2D PCB 空间温度场热仿真**（自动优先基于嘉立创 EDA 同步回读的真实 PCB 布局，含热点定位与边充边亮最坏态）、每路限流电阻功率余量、电池续航与朗伯体光学均匀度热力图仿真（支持 `pwmDutyPct`、`batteryCapacityMah`、`includeChargingHeat`、`useEdaLayout`、`thermalPath`、`heatmapPath`、`includeDesign`） |
| `backlight_export_stage2` | 一键导出背光驱动板制造与仿真资料到 `directory/projectName/`：嘉立创 SMT BOM / 同步后 CPL CSV、SPICE `.cir` 网表、2D PCB 温度场图 `.png`、光学热力图 `.png` 与设计仿真 `.json` |

预览视图名：`composite`（合成）、`3d`（3D 金属/透光实时预览）、`Top_Copper`、`Top_Mask`、`Top_Silk`、`Bottom_Copper`、`Bottom_Mask`、`Bottom_Silk`。

`app_state` 里最有用的是：`imageLoaded`、`sourceSize`、`artMode`（`backlit`/`double_sided`）、`silkMode`（`normal`/`color`）、`previewMode`（`2d`/`3d`）、`previewSide`（`front`/`back`）、`boardShape`、`camera3D`（`yaw`/`pitch`/`distance`）、`lighting3D`、`enig.percent`（沉金/金属占比）、`edge.enabled`（边缘是否真的生效）、`curveEdge.effectiveRadius`、`globalMesh`、`speck`、`regionEdges`（各区域选中态与局部描边状态）、`render.active`（cpu/gpu）、`renderMs`。

## 常用控件 id

| 控件 | id | 备注 |
| --- | --- | --- |
| 3D / 2D 预览与视角 | `previewMode2D` / `previewMode3D` / `previewSideFront` / `previewSideBack` / `preview3DReset` / `btn3DLighting` | `click` 切换 2D/3D、正面/背面、重置 3D 视角或打开「3D 灯光/材质设置」 |
| 艺术画与丝印模式 | `artMode` / `silkMode` / `replaceBackImage` | `artMode`: 0透光 1双面；`silkMode`: 0普通丝印 1彩色丝印（自动锁定沉金并禁用普通丝印操作）；`replaceBackImage` 替换背面图 |
| 板框外形与开孔 | `groupBoardShape` / `btnEditCrop` / `cornerRadius` / `holeEnable` / `holeShape` / `holePreset` / `holeExternalTab` / `holePosX` / `holePosY` / `holeDiameter` / `holeSlotLength` / `holeMetalRing` / `holeRingWidth` | `btnEditCrop` 随时打开无锁裁剪与板框尺寸调节窗（预填当前图与板框）；圆角半径、挂孔开关、`holeShape`（0圆孔 1居中长条圆角开槽）、位置预设、`holeExternalTab`（外置凸出挂耳，不占画面且自动贴合圆角外缘）、坐标/孔径、`holeSlotLength`（动态上限，拉满即当前条件下最宽安全开槽）及金属包边环（PTH/NPTH） |
| 阻焊颜色 | `maskColor` | 索引：0蓝 1黑 2红 3绿 4白 5黄 6紫（彩色丝印建议配白色阻焊） |
| 表面工艺 | `surfaceFinish` | 0沉金 1喷锡 2OSP玫瑰金（彩色丝印模式下锁定为 0沉金） |
| 金/银判断 | `goldThreshold` | `-1~360`（`-1` 全部开窗铺铜，`360` 无金属） |
| 丝印阈值 | `silkThreshold` | `-1~256`（`-1` 全部触发，`256` 全部不触发；彩色丝印下禁用） |
| 底部透光阈值 | `transThreshold` | `0~255`（透光艺术画模式下建议切到背面 `previewSideBack` 观察与调节） |
| 覆铜层较深阈值 | `copperDepthThreshold` / `global_copperDepth` | `-1~256`；过渡色带下界（上界是 `silkThreshold`；`-1` 全触发，`256` 全不触发） |
| 边缘操作组 | `groupEdgeOperation` | **默认关闭**；`expand`=启用，`collapse`=关闭 |
| 描边 / 边缘增强 | `edgeStroke` / `edgeEnhance` | `click` 切换（彩色丝印下禁用，仅「使用金属」勾线生效） |
| 使用金属 / 裸露金属勾线 | `useMetalEdge` / `exposeMetalEdge` | 裸露金属勾线会将金属线周围开窗露铜 |
| 金属勾线线宽 | `edgeWidth` | 1~20 像素 |
| 强/弱边缘阈值 | `edgeStrongThreshold` (`global_edgeMin`) / `edgeWeakThreshold` (`global_edgeMax`) | Canny 高/低边缘检测阈值；强边缘决定主轮廓触发，弱边缘决定相连细节线的延伸范围 |
| 曲线边缘 | `groupEdgeSmooth` / `edgeSmoothEnable` / `edgeSmoothRadius` | 半径 0~12（在开启金属描边时打开可提升清晰感并消锯齿碎线，但会改变/抑制部分其他调节表现） |
| 全局网点 | `globalMeshEnable` + `globalMeshShape/Arrangement/Polarity/Pitch/Angle/Jitter/GrayMin/GrayMax/Variation` | 形状：`0`圆孔 `1`方孔 `2`不规则圆点 `3`不规则方块；排列：`0`自适应灰度 `1`网格排列（首选） `2`交错 `3`散乱；极性：`0`越亮越实心 `1`越亮越透 |
| 细碎小点 / 细碎描边 | `speckEnable` / `speckMinArea`、`edgeSpeckEnable` / `edgeSpeckMinArea` | `speckMinArea`（0~200 像素）清理各层孤立小块（建议从 `20` 起步）；`edgeSpeckMinArea`（0~500 像素）专门清理描边/金属勾线产生的细碎小点与短碎线，不影响丝印/底色细节 |
| 背面布灯与自动布灯 | `lightEnable` / `btnAutoLed` / `autoLedSense` | 线性衰减光照模型，3D 下可在背面看到立体细灯柱及对正面的透光影响（无雾状光晕） |
| 双板背光电路与铜柱 | `groupBacklightAssembly` / `backlightAssemblyEnable` / `blLightSourceMode` / `blLedCount` / `blStandoffHeightMm` / `blPowerMode` / `blControlMode` / `btnBlAutoLayout` / `btnBlSimulate` | 展开即启用双板叠装并接管自动布灯（隐藏重复的自由灯条按钮避免冲突），`btnBlSimulate` 打开嘉立创 EDA 联动与 2D PCB 热仿真窗口（不画伪原理图，直接先在嘉立创 EDA 中生成并查看真实原理图与 PCB，再同步真实器件坐标做 2D 热仿真）；推荐使用 `backlight_config` → `backlight_open_in_eda` → `backlight_sync_from_eda` → `backlight_simulate` → `backlight_export_stage2` 全链路操作 |
| 导出 `.eprj3` 工程 | `btnExportEprj3` / `actionExportEprj3` | 弹出导出与嘉立创 EDA CLI 联动对话框（Agent 建议优先直接调用 `eprj3_export` 工具） |
| 抗锯齿显示 | `antialiasDisplay` | 关掉后 2D 预览最多 5 色，适合核对分色 |
| 区域选择与工具 | `regionList` / `regionTool` / `regionOperation` | 工具：`0`选择 `1`矩形 `2`套索 `3`画笔 `4`魔棒 `5`智能套索；操作：`0`新增 `1`增选 `2`减选 |
| 区域排除开关 | `local_meshExclude` / `local_edgeExcludeStroke` | 关闭本区域网点渲染（如眼睛细节）/ 仅关闭本区域描边或增强 |
| 区域局部覆盖 | `local_meshEnable` / `local_edgeOverrideGlobal` | 仅本区域启用网点 / 覆盖全局边缘（`local_mesh*`、`local_edge*`） |
| 渲染与语言 | `renderBackendAuto` / `Cpu` / `Gpu`，`langZhCN` / `langEn` | `click` 切换渲染后端或中英文界面 |

区域级阈值参数用 `local_<参数>`（如 `local_goldThresh`、`local_silkThresh`、`local_copperDepth`、`local_speckArea`），选中区域后可单独覆盖全局，且同样支持 `-1` 与 `256/360` 极值开关。

## 工作流 A：普通丝印 · 透光艺术画（基础标准流程）

用户丢来一张图要做常规透光 PCB 艺术画，照这个顺序来：

1. **先看原图**：主体是什么、主色调、轮廓复杂度，心里有个目标。
2. **连接并导入**：`project_open` 打开图片（`artMode="backlit"`, `silkMode="normal"`），`app_state` 确认 `imageLoaded: true`，稍等 1~2 秒再截图（渲染是异步的）。
3. **调参的总目标和节奏**：出图尽量像原图——至少够简洁，主体轮廓要能明显看出来。**每调一步就 `preview_screenshot`（`composite` 或 `3d`）看一眼再动下一步**，别连着调好几步才看图；每个参数都尽量调到合适，别跳过"看起来差不多"的。细节表达最容易被忽略的是过渡色和金属描边这一对：**金属描边是"边"的细节补充，过渡色是"面"的细节补充**——一个管轮廓线够不够清楚，一个管大色块里面有没有内容，两个都刚刚好画面才立得住。
4. **先看 3D 立体质感**：可先切到 `previewMode3D` 并用 `preview_screenshot(view="3d", yaw=..., pitch=...)` 观察金属光泽与 35 µm 铜厚微起伏，精调细节时再切回 `previewMode2D`。
5. **阻焊颜色与金属工艺**：选和画面主体契合的 `maskColor`（主体是白色时仍优先考虑黑色阻焊以获得高对比）；没有特殊风格需求就选沉金（`0`）或 OSP（`2`，偏玫瑰金），然后调节 `goldThreshold` 控制金属裸露范围。
6. **丝印与背面基材透光**：
   - 先切回正面（`previewSideFront`），调 `silkThreshold`，边调边截图直到丝印部分细节合适。
   - 切到背面（`previewSideBack`），调 `transThreshold`（基材透光阈值），核对背面开窗透光区域与强度是否干净准确。
   - 调完背面透光后，**切回正面（`previewSideFront`）**准备调覆铜过渡色。
7. **过渡色（`copperDepthThreshold` / `global_copperDepth`，覆铜层较深阈值）**：灰度落在它和 `silkThreshold` 之间的像素会敷铜，渲染成接近阻焊的过渡色（比阻焊稍浅、不到丝印）。它是**面的细节补充**：
   - **调高**（贴近丝印阈值）：只有较亮区域敷铜，勾出清晰、大小适中的主体轮廓；
   - **调低**（压进暗部）：中暗调也敷铜，大面积暗块（黑发、阴影）被拆成"敷铜/裸基材"两层。
   - 一般先调高找主体轮廓，再略往回调低抠暗部细节，调到深浅面积过渡自然、在黑色/白色阻焊下可结合 `Top_Copper` 图层确认。
8. **描边勾线与 3D 反光核对**：`expand` 打开「边缘操作」（默认关闭），`click` 选 `edgeStroke`（描边），勾选 `useMetalEdge`（可按需配 `exposeMetalEdge`）：
   - 金属线太细看不清 → 调大 `edgeWidth`，一般 1~3 像素最好；
   - 调 `edgeStrongThreshold`（强边缘阈值）与 `edgeWeakThreshold`（弱边缘阈值）：碎线过多调高阈值，轮廓断线调低阈值，一般 `200` 附近可作上限基准；
   - 若边界锯齿感强，可展开/开启 `edgeSmoothRadius`（曲线边缘，如 5~8）柔化边界与清理零散碎线（注意：曲线边缘会抑制或改变部分常规调节表现，按需尝试）；
   - **切到 `3d` 视图不同角度截图**，观察金属描边在不同光照角度下的反光细节。
9. **全局网点过渡**（强烈推荐开启）：解决丝印和阻焊交界突兀问题。开 `globalMeshEnable`，首选 `globalMeshArrangement=1`（网格排列），设非零旋转角（如 `globalMeshAngle=30`）；**【硬性规定】如果你是 Agent，① 网点灰度下限必须填 `30`（`globalMeshGrayMin=30`）——你可以觉得不是最合适的，但是这是人类最喜欢的；② 网孔间距必须调大一点（`globalMeshPitch >= 8`，强制，比如 `8` 起步，禁止用过小的密集默认值）**；灰度上限建议 `globalMeshGrayMax=60~80`，让深暗与纯亮区保留原样、仅中间调走网点过渡；`globalMeshVariation` 可调到 20~30 左右。
10. **细碎小点清理**：开 `speckEnable`，先把 `speckMinArea` 设在 **`20` 左右**清理孤立小碎点与封闭孔洞（不要一上来直接拉满，画面还碎再适当加大）。
11. **区域精修（选做）**：仅当局部出现多余金属或需要单独保细节（如眼睛不打网点）时使用选区工具（推荐 `regionTool=5` 智能套索）与 `local_meshExclude` / `local_edgeExcludeStroke` / `local_goldThresh=360` 等局部参数。
12. **线性背光布灯（选做）**：用 `lightEnable` 与 `btnAutoLed` 自动在背面布置灯条；v1.8.0 采用**线性范围衰减**，可在 `3d` 背面查看细圆柱灯条实体，并在正面查看实际透光效果。
13. **自动开圆角与包边挂孔（默认收尾步骤）**：展开 `groupBoardShape`，自动设置合适的圆角（如 `cornerRadius=8~15`），并开启包边钥匙链孔（`holeEnable=true`、`holeMetalRing=true`，按画面构图选择不遮挡主体的 `holePreset` 或开启 `holeExternalTab=true` 外置挂耳）。
14. **收尾、导出与尝试打开嘉立创 3D 预览**：向用户确认满意后，`project_save` 存 `.pcblg` 工程，按需要执行 `layers_export` 与 `eprj3_export` 导出 `.eprj3` 工程；导出完成后**主动尝试调用 `jlc_open_3d`**（非阻塞），并间隔几秒轮询 `jlc_3d_status` 向用户播报加载进度（`percent` / `stage`）直至 `state == "done"`（若本机未安装嘉立创 EDA 或未开半离线/离线模式，`state == "error"` 时如实提示即可），最后报告 `enig.percent` 等关键数字。

## 工作流 B：彩色丝印 · 双面艺术画（v1.8.0 新增）

当用户希望保留原图全彩丝印或制作正反双面作品时，采用以下流程：

1. **导入双面与开启彩印**：调用 `project_open` 时传入 `backPath`（背面图路径）、`artMode="double_sided"`、`silkMode="color"`（或通过 `artMode`/`silkMode` 控件切换）。彩色丝印模式下会自动锁定 **沉金** 工艺，并保留原图色彩直出；普通丝印阈值与非金属描边功能自动禁用。
2. **开启 3D 实时观察**：建议切到 `previewMode3D`，必要时提醒或使用「3D 灯光/材质」中的预设（如 `暗室赏灯` 看深沉金属反光对比）核对正反立体效果。
3. **正面调参节奏**：
   - **金属裸露阈值（`goldThreshold`）**：要么拉到适合画面高光的露金比例（沉金工艺建议不超过 20%），要么直接拉到 `360` 完全关闭金属裸露、只依靠下一步的金属描边出高光。
   - **细碎小点清理（`speckEnable` / `speckMinArea`）**：设到 `20` 左右先把零散小金属块/碎点清干净，避免后续描边产生杂乱金属线。
   - **金属描边（`groupEdgeOperation` + `useMetalEdge`）**：彩色丝印下仅「使用金属」勾线生效。调 `edgeStrongThreshold`（强边缘，决定主轮廓线是否触发）和 `edgeWeakThreshold`（弱边缘，决定轮廓附近弱细节的延伸范围），随后在 `3d` 视图切换不同 `yaw`/`pitch` 观察金属勾线的真实反光细节；若希望轮廓更顺滑且减少碎点碎线，可按需开启 `edgeSmoothRadius`（曲线边缘，同样会抑制或改变其他局部调节表现）。
   - **覆铜层较深阈值（`copperDepthThreshold`）**：在阻焊与暗部之间拉开一层质感层次。
4. **背面独立调参**：点击 `previewSideBack` 切换到背面，重复上述「金属裸露 → 细碎小点 → 金属描边与 3D 反光核对 → 覆铜较深阈值」流程（双面模式正背面参数完全独立）。
5. **自动开圆角与包边挂孔（默认收尾步骤）**：展开 `groupBoardShape`，自动设置合适的圆角（如 `cornerRadius=8~15`），开启 `holeEnable=true` 与 `holeMetalRing=true`（PTH 沉金包边环），按画面构图选择不遮挡主体的 `holePreset`（或勾选 `holeExternalTab=true` 外置凸出挂耳），如需条带挂孔可通过 `holeShape=1` 切换居中长条圆角开槽（`holeSlotLength` 上限自动计算，拉满即最宽安全开槽）。
6. **导出、尝试打开嘉立创 3D 预览与打样注意**：
   - `layers_export` 会输出正反共 6 层图纸；`eprj3_export` 会自动附带彩色丝印贴图与板框/开孔，直接兼容嘉立创 EDA 专业版。
   - 导出 `.eprj3` 后，**主动尝试调用 `jlc_open_3d`**（非阻塞）并通过 `jlc_3d_status` 轮询加载进度直至完成，让用户直接在嘉立创 EDA 专业版中查看最终 3D 彩印效果（若未检测到 CLI 或未在半离线/离线模式则提示用户手动打开）。
   - 若使用 `.eprj3` 去嘉立创下单，**彩色丝印工艺下单时务必在下单页核对并选择：白色阻焊 + 沉金工艺 + 彩色丝印**，同时注意 `enig.percent` 控制在 20% 以内。

## 补充说明与参考示例

- **网点补充**：`globalMeshArrangement` 默认首选 `1`（网格排列），另有 `0` 自适应灰度（按灰度动态变化网点大小与间距）、`2` 交错、`3` 散乱。网点只在阻焊（含敷铜深浅）与丝印之间互为点阵补灰度，**不会影响或附着在金属/沉金区域上**。
- **选区与 `.pcblg` 补充**：`regionTool = 5`（智能套索）沿目标边界勾画后按颜色自动吸附，且保证内部无孔洞、单连通、手绘区域全包含；`.pcblg` 保存最终不规则像素边界（含孔洞）与参数快照，不存操作历史。
- **局部精细排除（不改全局、不需开全套覆盖）**：
  - 开着全局网点时，选中眼睛等精细部位直接勾选 `local_meshExclude`（关闭本区域网点渲染）和 `local_edgeExcludeStroke`（仅关闭本区域描边/增强），即可保住清晰细节。
  - 若局部出现多余白色丝印或杂金属反光，框选后将 `local_silkThresh` 设为 `256` 或 `local_goldThresh` 设为 `360` 即可局部抹除。
- **参考示例（普通丝印 · 透光艺术画参考，不作为固定数值）**：
  - 某组红阻焊（`2`）+ 沉金（`0`）的高对比插画参考配置：`goldThreshold=145`、`silkThreshold=141`、`global_copperDepth=23`；开启金属描边与裸露金属勾线（`exposeMetalEdge=true`、`edgeWidth=3`、`global_edgeMin=19`、`global_edgeMax=129`、`edgeSmoothRadius=12`）；细碎小点 `speckMinArea=44`；全局网点使用 `globalMeshArrangement=1`（网格排列）、`angle=10`、`pitch=11`、`grayMin=30`（Agent 必选 30）、`grayMax=66`、`variation=0`；配合 4 个区域分别处理背景清杂（`local_silkThresh=256`、`local_goldThresh=360`、`local_edgeExcludeStroke=true`）与眼睛局部保细节（`local_meshExclude=true`、`local_edgeExcludeStroke=true`）；收尾开启圆角与沉金包边挂孔。

## 注意

- 边缘操作默认关闭，`app_state.edge.enabled` 才是实际生效状态，改完参数记得回读确认。
- 改滑杆、开关都会触发重渲染，`renderMs` 能看出这次渲染花了多久。
- 想核对 2D 真实分色就把 `antialiasDisplay` 关掉（普通丝印预览最多 5 色，所见即出稿配色）。
- 如果选择“沉金”工艺（彩色丝印默认锁定沉金），需要注意沉金区域一般控制在 20% 以内（`app_state` 返回的 `enig.percent` 即为当前金属占比），喷锡和 OSP 不受该比例限制。
- 更多 3D 灯光与材质细节、DXF/SVG 矢量板框、透明 PNG 自动抠边、本地导入交互裁剪与拖入图片/`.pcblg` 快速加载、顶部菜单「提高兼容性」（在普通丝印下保留阻焊层以提升板厂兼容性，但会略微降低透光能力），以及嘉立创 CLI 一键联动能力可在 GUI 界面中使用与探索。
- GUI 右侧参数区及 3D 灯光设置内的滑块/下拉框已禁用滚轮改值，避免滚动面板时误触参数（保留拖动与键盘调节）。
