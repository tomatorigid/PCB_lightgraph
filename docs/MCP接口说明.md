# PCB_lightgraph MCP 接口说明

本程序内置一个只监听本机回环地址的 MCP 服务，把界面上能看到、能操作的一切（菜单、顶栏动作、分组、按钮、复选框、滑杆、下拉框、数字框、文本框、标签页、列表、对话框、可见/可用状态、选中值与提示文字）暴露给 MCP 客户端。

## 1. 启动与端口

- 默认地址：`http://127.0.0.1:18765/mcp`
- 运行中可改：`Option -> MCP 服务设置...`，对话框内可
  - 勾选/取消「启用 MCP 服务」（关闭立即断开所有连接）
  - 设置端口（1~65535）并「应用」，即刻在新端口监听
  - 查看实时状态：`监听中：http://127.0.0.1:<端口>/mcp　当前连接 N`，或停止原因（端口占用等）
  - 「复制地址」把当前端点写入剪贴板
- 设置通过 `QSettings` 本地持久化（键 `mcp/enabled`、`mcp/port`），与 `.pcblg` 工程无关；`重置所有设置` 会恢复默认。
- 环境变量（启动时覆盖设置）：
  - `PCBLG_MCP_PORT=<端口>`：改用其他端口（非法值会退回设置里的端口）。
  - `PCBLG_MCP_DISABLE=1`：本次启动不启用 MCP。
- 状态栏不再常驻地址；地址与连接情况统一在设置对话框和 `app_state.mcp` 里看。

## 2. 传输与协议

- 传输：HTTP POST，JSON-RPC 2.0，单请求单响应（`Connection: close`）。
- 方法：`initialize`、`notifications/initialized`（返回 202）、`ping`、`tools/list`、`tools/call`。
- 协议版本：`2025-03-26`。
- 返回：`tools/call` 的结果内容为 `[{type:"text", text:"<JSON>"}]`，截图类工具额外返回 `{type:"image", mimeType:"image/png", data:"<base64>"}`。
- 限制与防护：
  - 仅监听回环地址；校验 `Host` 头，拒绝非本机来源。
  - 校验 `Origin`，拒绝非回环来源。
  - 请求体上限 8 MiB；`GET /mcp` 返回 405；支持 `OPTIONS` 预检。
  - `/health` 返回服务存活状态。

## 3. 工具一览（共 11 个）

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `ui_list` | 列出全部可交互控件及其状态 | `includeHidden`（默认 true） |
| `ui_get` | 读取单个控件详情（含全部可读属性、列表模型、几何、提示） | `id` |
| `ui_act` | 操作控件：`click` / `set` / `select` / `expand` / `collapse` / `close` / `open` | `id`、`action`、`value`、`durationMs` |
| `preview_state` | 预览状态：缩放、平移、视口、渲染尺寸、动画中 | `view` |
| `preview_zoom` | 以指定图像坐标为锚点动画缩放 | `view`、`zoom`(0.2~8)、`centerX`、`centerY`、`durationMs` |
| `preview_screenshot` | 截取预览（视口截图，PNG） | `view`、`maxWidth`、`path` |
| `preview_pointer` | 模拟指针：按下/移动/抬起/点击，支持中键拖动 | `view`、`phase`、`x`、`y`（视口像素）、`button`、`modifiers` |
| `project_open` | 打开 `*.pcblg` 工程或图片 | `path` |
| `project_save` | 保存 `*.pcblg` 工程 | `path` |
| `layers_export` | 导出 4 个生产层 + LED 参考图 | `directory` |
| `app_state` | 汇总状态：图像尺寸、边缘是否生效、沉金比例、细碎小点设置、渲染代数、归档错误、渲染耗时（`renderMs`）与后端（`render`） | 无 |

### 视图名（`view` 参数）

- `composite`：合成预览。
- 层预览：`Top_Copper`、`Top_Mask`、`Top_Silk`、`Bottom_Mask`。
- 兼容写法（大小写、下划线、点号均可）：`top_copper`、`preview.Top_Copper`、`TopCopper`。

说明：
- 层预览必须处于展开状态才能截图/缩放/指针操作（先 `ui_act` 把 `expandPreviews` 设为 true）。
- `preview_pointer` 的 `x`、`y` 是**视口内像素**（`preview_state` 返回的 `viewport`），不是原图坐标。
- 动画类动作通过 `durationMs` 控制时长；自动化默认滑杆动画 240 ms。

## 4. 控件 id 约定

- 显式命名控件：`surfaceFinish`、`maskColor`、`goldThreshold`、`silkThreshold`、`transThreshold`、`speckEnable`、`speckMinArea`、`edgeSmoothRadius`、`globalMeshEnable`、`globalMeshShape`、`globalMeshArrangement`、`globalMeshPitch`、`globalMeshAngle`、`globalMeshJitter`、`globalMeshGrayMin`、`globalMeshGrayMax`、`expandPreviews`、`preview.composite`、`preview.Top_Copper` 等。
- 菜单动作：`antialiasDisplay`（抗锯齿显示，可选、持久化）、`mcpSettingsOpen`（MCP 服务设置），MCP 设置对话框内的控件为 `mcpEnable`、`mcpPort`、`mcpStatus`、`mcpApply`、`mcpCopyAddress`、`mcpClose`。
- 区域参数：全局为 `global_<参数键>`（如 `global_goldThresh`），区域偏移为 `local_<参数键>`（如 `local_speckArea`）。
- 未命名控件由类型与序号生成，如 `QCheckBox_1`。

## 5. 细碎小点清除（新增功能）

- 界面：`基础参数` 分组内的 `清除细碎小点` 复选框 + `细碎小点面积 (像素)` 滑杆（0~20000）。
- 语义：对铜/阻焊/丝印/底透光四层分别做 4 连通域面积统计，把面积**小于阈值**的孤立小块回填为底色（二值层中黑=无材料），合成预览用邻域主色回填，避免出现空洞。
- 单调性：只按“层内独立碎块”判定，不做邻域投票填白，因此阈值调大只会单调清除更多碎点，不会把相邻的零星小点互相填白、连成大块。
- 全局设置：勾选复选框并设面积即对所有层生效。
- 区域设置：`区域参数` 中每个区域都有 `细碎小点面积` 偏移滑杆，最终值 = 全局值 + 区域偏移；**某区域单独设置时，即使全局复选框未勾选也按该区域生效**，其余区域不受影响。
- 持久化：两项参数分别写入工程 `args.json` 的 `controls.speckEnable`、`controls.speckMinArea`；区域偏移写入 `regions.items[].offsets.speckArea`。
- 阈值以原图像素面积定义；预览缩放时按面积比例折算到渲染尺寸。

示例：

```bash
# 开启全局清除，面积阈值 60 像素
curl -s http://127.0.0.1:18765/mcp -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"ui_act","arguments":{"id":"speckMinArea","action":"set","value":60,"durationMs":0}}}'
curl -s http://127.0.0.1:18765/mcp -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"ui_act","arguments":{"id":"speckEnable","action":"set","value":true}}}'
# 读取状态
curl -s http://127.0.0.1:18765/mcp -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"app_state","arguments":{}}}'
```

## 5.1 曲线边缘

- 界面：`边缘操作 → 曲线边缘`，半径 0～12 像素。收起内组或外组只暂停处理，不改半径；重新展开恢复原值。外组默认收起（关闭），展开即启用描边／增强。
- 语义：把四层二值边界转成有符号距离场 → 半径 r 均值模糊 → 取零等值面重画，等价一次平均曲率流；锯齿/破碎交界被修成平滑曲线，L 形直角只在 r 内轻微圆角。面积小且细的连通块（走线、细笔画，≥40 像素）从原图补回，避免平滑吃掉细结构。
- 操作：用 `groupEdgeOperation`、`groupEdgeSmooth` 的 `expand` / `collapse` 控制分组；`edgeSmoothRadius` 设置半径。设置滑杆会自动展开父组和子组。
- `app_state.curveEdge` 的 `radius` 是保存的半径，`enabled` 是子组状态，`effectiveRadius` 是实际全局半径（任一组收起时为 0）。工程分别保存启用状态和半径。
- 四个生产层并行平滑；合成预览按分层组合查色，不再逐像素搜索邻域。不引入新颜色（抗锯齿是显示层的事，见 5.3）。

## 5.2 全局网点（网孔灰度丝印）

- 界面：`基础参数` 分组内的 `全局网点（网孔灰度丝印）` 复选框，配套控件：
  - `孔洞形状`：`圆形孔洞` / `方形孔洞` / `不规则圆点` / `不规则方块`（0/1/2/3）
  - `排列方式`：`自适应灰度` / `网格排列` / `交错排列` / `散乱排列`（0/1/2/3）
  - `极性`：`越亮越实心` / `反转：越亮越透`（0/1）
  - 滑杆：`间距`（2~40）、`角度`（0~90）、`抖动灰度`（-100~+100）、`灰度下限`（0~100）、`灰度上限`（0~100）、`斑点起伏`（0~100）
- 语义（按像素灰度决定网点孔径，表示同一灰度的不同方式）：
  - **灰度下限**：只有 `tone ≥ 灰度下限` 的像素才进入网点处理（更暗的像素保留普通阈值丝印判定），低于下限的像素不会被网点打散。
  - **灰度窗口**：`[灰度下限, 灰度上限]` 被拉伸成完整孔径——下限处为全实心、上限处为全开孔；`灰度上限 = 灰度下限` 时退化为二值网点。
  - **抖动灰度**（-100~+100）：围绕 0 的整体曝光补偿，正值让网点更实（覆盖面积上升）、负值更透，单调变化，用于整体压暗/提亮。
  - **极性**：0 = 越亮越实心，1 = 点与背景互换颜色（越亮越透），两种极性表示同一灰度，方形孔洞下覆盖像素严格互补。
  - **斑点起伏**：低频噪声让局部斑点整体偏大或偏小，形成「有的地方大斑点、有的地方小斑点」的不均匀观感，同时让不规则形状的轮廓更加自然。
  - **不规则圆点/不规则方块**：在每个格子上叠加谐波/超椭圆与逐格旋转，圆度与朝向随机，不再是整齐划一的圆或方。
  - **散乱排列**：每个格子中心随机偏移，网点不再对齐网格。
- 金属像素不参与网点（保持金属观感），因此 `丝印(极性0) + 丝印(极性1)` 约等于整幅图面积。
- 名称：`app_state.globalMesh.{enabled,pitch,shape,arrangement,jitter,grayMin,grayMax,polarity,variation}`；工程 `controls.globalMesh*`，MCP id 见第 4 节。
- 缓存：基础层缓存把网点参数计入缓存键，改动形状/极性/起伏等会立即重算（不会沿用旧图层）。

## 5.3 抗锯齿显示（显示层，默认关闭）

- `Option -> 抗锯齿显示`（MCP id `antialiasDisplay`，可 `click` 切换，持久化键 `ui/antialias`，默认 `false`）。
- 关闭：预览按最近邻缩放绘制，除灯光外画面**最多 5 种颜色**，便于核对真实分色。
- 打开：边界以浅色过渡（插值），观感柔和但会引入中间色。
- 与「曲线边缘」无关：前者只影响显示插值，后者是真正的图像几何处理。

## 5.4 预览配色自查

`preview_state` 现在返回 `colorCount`（画面不同颜色数）与 `palette`（最多 12 个 `rrggbb`）：

```bash
# 关闭抗锯齿时应 ≤5 色，例如 ["072f7d","0d388f","f0d98c","ffffff"]
curl -s http://127.0.0.1:18765/mcp -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"preview_state","arguments":{"view":"composite"}}}'
```

## 6. 沉金比例（ENIG）

- 界面标签文本固定为 `沉金比例为：XX.XX%`，仅在表面处理为沉金时显示。
- 计算口径：`qGray(铜) > 128 且 qGray(阻焊) > 128` 的像素数 / 整张图像面积；在边缘处理之后、生成生产层之前统计，包含金属勾线。
- `app_state.enig` 返回 `exposedPixels`、`totalPixels`、`percent`、`authoritative`、`denominator:"imageArea"`。

## 7. 边缘操作生效条件

`app_state.edge` 汇报 `enabled`、`strokeMode`、`useMetal`、`strokeCornerEffective`：

```
strokeCornerEffective = enabled && strokeMode && useMetal
```

即：全局组展开、模式为描边且使用金属时，全局 `strokeCornerEffective` 为真。区域描边使用同一份高级圆角／倒角设置。

在「区域选择/编辑」选中区域后，可直接勾选 `local_edgeExcludeStroke`（仅关闭本区域的描边／增强）。不需要开启参数覆盖；此选项不改变全局状态、其他区域或曲线平滑。取消勾选后恢复此前的继承或覆盖设置。MCP 的 `app_state.regionEdges[].excludeStroke` 汇报该选项。

区域还可分别设置 `local_edgeOverrideGlobal`（覆盖全局）、`local_edgeEnabled`（描边／增强开关）、`local_edgeMode`（0 描边、1 增强）、`local_edgeMin` / `local_edgeMax`（阈值）、`local_edgeUseMetal`、`local_edgeWidth`、`local_edgeExposeMetal`、`local_edgeSmoothRadius`（0 关闭）。区域覆盖可在全局边缘组收起时生效；曲线半径独立于描边开关。关闭覆盖会继承全局，不清空区域已填参数。

`app_state.regionEdges` 返回各区域的生效设置（阈值与半径以原图为准）；`app_state.controls.regions.items[].edge` 存放项目保存的覆盖参数。边缘检测会读取区域外邻域，但改动只写回对应区域。

## 8. 渲染后端与性能

渲染后端在主菜单 `性能` 下配置（不在左侧参数面板里）：

```
性能
├─ 渲染后端
│   ├─ 自动（推荐）        -> render/backend = 0
│   ├─ 仅 CPU（多线程）    -> render/backend = 1
│   └─ GPU（OpenGL 计算）  -> render/backend = 2
├─ GPU：<识别到的显卡型号>  (只读)
└─ CPU 线程数：<n>          (只读)
```

- 自动化用的控件 id 就是三个可勾选菜单项的 objectName：`renderBackendAuto` / `renderBackendCpu` / `renderBackendGpu`，用 `ui_act(action:"click")` 切换；三个是互斥的一组。
- 三个都是**可见菜单项**，不依赖展开折叠组，因此可以直接 `ui_act`。
- 切换会持久化到 QSettings `render/backend`，并在有图时立即重渲染。

### `app_state.render`

```json
"render": {"backend": "auto", "active": "gpu",
           "device": "NVIDIA GeForce RTX 5070 Ti Laptop GPU/PCIe/SSE2", "error": ""}
```

| 字段 | 含义 |
| --- | --- |
| `backend` | 用户设置：`auto` / `cpu` / `gpu` |
| `active` | 这次渲染实际走的路径：`gpu` / `cpu` |
| `device` | GPU 型号；不可用时为空串 |
| `error` | GPU 初始化/渲染失败原因（如 `shader-compile: ...`、`render-gl-error-1282`），成功时为空 |

配套还有顶层字段 `renderMs`（上一次全分辨率渲染耗时，毫秒）和 `renderThreads`（CPU 路径使用的线程数）。

判定原则：`backend` 是意图，`active` 是事实——GPU 初始化失败、显存不足、或图像小于 20 万像素时 `active` 会显示 `cpu`，`error` 里给出原因，出图结果不受影响。

## 9. 验证

工程附带以下脚本（需与本机运行中的测试实例配合，默认端口 18765）：

- `tools/probe_edge_regions.py`：验证半径在内外组折叠后保留、描边和平滑不改动区域外像素、工程保存保留关闭的覆盖参数。
- `tools/probe_edge_perf.py`：独立触发全分辨率渲染，按半径取五轮 `renderMs` 中位数；测试时保持全局边缘操作开启，不使用区域覆盖。两脚本均接受源图路径和环境变量 `PCB_MCP`。

- `tools/verify_mcp.py`：38 项基础回归——握手、工具发现、图片导入、控件枚举、通用属性快照、分组展开动画、滑杆中间态与目标值、沉金比例与生产层一致性、PNG 截图、层截图、锚点缩放中间态、指针平移、菜单可见性、模态对话框不阻塞、描边生效条件、比例文本格式、工程保存/往返、细碎小点清除效果。
- `tools/probe_features2.py`：新功能回归——小点阈值单调性（不会长成大片）、曲线边缘（碎片数下降、面积漂移 <20%、L 形直角保留）、全局网点（丝印覆盖率显著变化）、MCP 设置对话框（改端口/应用/查看状态/恢复）、抗锯齿关闭时 `colorCount ≤ 5` 且开关对渲染有影响。
- `tools/probe_gpu.py`：渲染后端回归——切换三档后端、确认 GPU 真正生效（`active == "gpu"`）、逐像素比较 CPU/GPU 四条图层（差异 ≤0.05%，实测 ≤0.004%）、各重复 5 次取中位耗时对比。
- `tools/probe_mesh2.py`：网点语义回归——极性互补、抖动灰度单调、灰度下限生效、斑点起伏让面积离散度上升、不规则圆点圆度下降、散乱排列中心偏移变大。

```bash
python verify_mcp.py
# 期望输出：ALL PASS 38
```

细碎小点专项验证（区域覆盖）：

```bash
python probe_speck_region.py
# 期望：区域内小点清除为 0（仅剩 2 个刻意的标定锚点），区域外保持数千个小点
```
