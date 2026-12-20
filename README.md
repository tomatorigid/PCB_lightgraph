<p align="center">
    <img src="logo_rounded.png" alt="PCB_lightgraph" width="200">
</p>

<h1 align="center">PCB_lightgraph</h1>

<div align="center">
    <img alt="Language" src="https://img.shields.io/badge/Language-C%2B%2B17-%2300599C?logo=cplusplus&logoColor=white">
    <img alt="Framework" src="https://img.shields.io/badge/Framework-Qt%206.9.x-%2341CD52?logo=qt&logoColor=white">
    <br>
    <img alt="Platform" src="https://img.shields.io/badge/platform-Windows-blueviolet">
    <img alt="License" src="https://img.shields.io/badge/license-MIT-%23D22128">
</div>

<div align="center">
    <img alt="stars" src="https://img.shields.io/github/stars/tomatorigid/PCB_lightgraph?style=social">
    <img alt="GitHub all releases" src="https://img.shields.io/github/downloads/tomatorigid/PCB_lightgraph/total?style=social">
</div>

<br>

<p align="center">
PCB_lightgraph是一个将 2D 插画<br>一键转换为可制造 PCB 分层图纸的高性能桌面工具<br>
实时预览，图片无需预处理。
</p>

### PCB_lightgraph交流QQ群：[点击加入群聊](https://qm.qq.com/q/w8af77CnDi) **734946967**

# 亮点功能
1. **多层自动拆分**：自动拆为铜层/阻焊/丝印/背透光四层，实现**单面5色+透光n色**（阻焊色支持白/蓝/黑/红/绿/黄/紫，白色自动联动反色）
2. **灯光设计**：自动（重心建议）或手动布灯，灯光范围实时预览，散射半径与不透明度可调
3. **边缘处理双模式**：边缘增强（拉普拉斯）/ 描边（Canny），共享阈值统一调参
4. **工程文件**：一键保存/打开 `*.pcblg` 工程包
5. **图像实时联动**：`File -> 画图实时编辑`，画图 `Ctrl+S` 后自动重载
6. **FluentUI3 界面**：WinUI3 深色风格 + 圆角图标；参数分组点击标题展开/收起（带动画），控制台支持滚轮/触摸滚动
7. **渐进式渲染**：滑块拖动按「自适应预览 → 可选细化 → 原图」渐进渲染，大图调参流畅不卡顿
8. **界面缩放与屏幕适配**：`Option -> 界面缩放` 75%~150% 全局缩放（无需重启），启动自动适配屏幕，小屏友好
9. **多种表面工艺**：沉金 / 喷锡 / **OSP 玫瑰金（#F0AA93）**，金属像素按工艺匹配，导出自动命名 ENIG/HASL/OSP
10. **自定义色值**：`Option -> 颜色设置` 可调沉金/OSP/喷锡/裸露基材及蓝/黑/红/绿/白/黄/紫七种阻焊层显示色值（本地持久化，与工程无关）；`重置所有设置` 一键恢复默认
11. **高性能**：使用 **C++** 进行编写，给你极致的反应速度
12. **选区调参**：支持选择、矩形、套索、画笔、魔棒和**智能套索（Smart Lasso）**，以及**自动一键分区**；支持新增 / 增选 / 减选、撤销重做、只画边框高光不染偏内部颜色，可独立覆盖区域阈值、边缘与网点，还支持**仅关闭本区域描边/增强**和**关闭本区域网点渲染**（比如全局开网点时保住眼睛等精细局部）；`.pcblg` 精确保存最终不规则像素边界（含孔洞）
13. **细碎小点清除**：按连通面积设阈值（`0~200` 像素），把各层里面积过小的孤立碎点以及**被金属线/封闭轮廓围住的小碎块与孔洞**并进周围色块；阈值拉大只会越清越多，不会把零星小点糊成大块。分组展开即启用，支持全局面积与按区域单独覆盖
14. **曲线边缘**：一条滑杆（`0~12` 像素）把颜色交界处的锯齿、破碎边界重画成平滑曲线，0 关闭、数值越大越平滑；L 形这类宏观直角会保留，细走线不会被平滑吃掉；`边缘操作` 默认关闭，也可按区域单独覆盖或排除描边
15. **网孔灰度丝印（全局与区域网点）**：`全局网点` 一键启用，孔洞可选圆形/方形/不规则圆点/不规则方块，排列支持**网格排列（默认首选）/ 自适应灰度 / 交错 / 散乱**；以丝印与阻焊（含敷铜深浅）互为反色点阵表现灰度，**严格不影响或附着在金属与沉金区域**；支持灰度窗口、曝光抖动、极性与斑点起伏，支持局部关闭网点渲染、局部单独开启以及「开启全部自动区域网点」
16. **抗锯齿显示**：默认关闭。关闭时预览按最近邻绘制，除灯光外画面**最多 5 种颜色**，方便核对实际出稿的配色；`选项 -> 抗锯齿显示` 打开后边界用浅色过渡，开关本地持久化
17. **MCP 接口与 Skill 指南**：内置本机回环 MCP 服务，界面上能看到的控件、状态、动画和预览截图都能通过 MCP 读取与操作；`选项 -> MCP 服务设置...` 可改端口、开/关服务、查看连接状态（详见 [docs/MCP接口说明.md](docs/MCP接口说明.md) 与 [SKILL.md](SKILL.md) v1.7.0）
18. **滑杆精确输入 & 极值开关**：点击任意滑杆标题标签即可直接输入精确整数，告别手抖滑不准；`金色/银色判定`（`-1` 全部开窗铺铜 / `360` 无金属）、`丝印阈值` & `覆铜层较深阈值`（`-1` 全部触发 / `256` 全部不触发）支持全局和区域一键强制开关
19. **中英文实时切换**：`选项 / Option -> 语言 / Language` 支持 `中文（简体）` / `English` 一键切换，菜单栏（文件/选项/性能）、面板与提示即时更新并本地持久化


### 一键自动金色沉金勾线，单面5色，随意调节，实时预览，图片可无需预处理。(此示例无预处理)

![alt text](ref_pics/image_release.png)



# 相关视频教程

- [PCB艺术画制作 速通【教程】 v1.1.1](https://www.bilibili.com/video/BV1bJRbBeEW9/)
- [从零开始的二次元电路板艺术画设计 v1.2.0](https://www.bilibili.com/video/BV1CQjz6ZELZ/)
- [PCB灯光画以战双帕弥什露西亚为例](https://www.bilibili.com/video/BV1EgAaz2Exx/)


## 快速上手

1. 从[RELEASE](https://github.com/tomatorigid/PCB_lightgraph/releases)下载本软件最新版本，解压缩
2. 打开程序（双击压缩包内exe），`File -> 导入图片`（无需预处理）
3. 点击分组标题展开参数（基础参数/灯光/边缘操作等，控制台可滚动）
4. 视需求展开「边缘操作」分组，选择描边或增强
5. （可选）展开「灯光」分组使用自动/手动布灯预览效果
6. `File -> 导出图纸`，或 `保存工程 (.pcblg)` 中途保存


## 使用 MCP

软件启动后会同时开一个本机 MCP 服务（默认 `http://127.0.0.1:18765/mcp`），把界面本身变成可编程接口：左侧每一个复选框、滑杆、下拉框、分组，顶部每一个菜单动作，预览区的缩放/平移/截图，以及当前工程状态，都能从外部读取和操作。

### 1. 打开与配置

- `Option -> MCP 服务设置...`：勾选是否启用、填写端口、点「应用」；对话框里实时显示 `监听中：http://127.0.0.1:端口/mcp　当前连接 N` 或停止原因（例如端口被占用），并可一键复制地址。
- 设置会本地持久化，下次启动沿用；`重置所有设置` 会一并恢复默认（默认端口 18765）。
- 环境变量可覆盖：`PCBLG_MCP_PORT=19000` 指定端口，`PCBLG_MCP_DISABLE=1` 完全关闭服务。
- 服务只监听本机回环地址，非本机 `Origin` 与非法 `Host` 会被拒绝，请求体上限 8 MiB。

### 2. 客户端接入

MCP 客户端（Claude Desktop、IDE 插件、自写脚本）按 HTTP 方式连接即可，端点就是上面的地址：

```json
{
  "mcpServers": {
    "pcb-lightgraph": { "url": "http://127.0.0.1:18765/mcp" }
  }
}
```

也可以用任意语言直接发 JSON-RPC：

```python
import json, urllib.request

URL = "http://127.0.0.1:18765/mcp"
seq = 0
def rpc(method, params=None):
    global seq; seq += 1
    body = json.dumps({"jsonrpc": "2.0", "id": seq, "method": method, "params": params or {}}).encode()
    req = urllib.request.Request(URL, body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=30))["result"]

rpc("initialize")
rpc("notifications/initialized")

def tool(name, **args):
    result = rpc("tools/call", {"name": name, "arguments": args})
    text = next(c["text"] for c in result["content"] if c["type"] == "text")
    return json.loads(text)

tool("project_open", path=r"C:\art\source.jpg")      # 打开图片或 .pcblg 工程
state = tool("app_state")                             # 全部关键状态
print(state["enig"]["percent"])                        # 沉金比例 %；仅沉金工艺、渲染完成后有值（看 authoritative）

tool("ui_act", id="goldThreshold", action="set", value=60)      # 拖滑杆（带可见动画）
tool("ui_act", id="edgeSmoothRadius", action="set", value=6)    # 曲线边缘
tool("ui_act", id="globalMeshEnable", action="set", value=True) # 全局网点
tool("preview_zoom", view="composite", zoom=2.0, centerX=400, centerY=300)  # 按图像坐标放大
tool("preview_screenshot", view="top_copper", maxWidth=1200, path=r"C:\art\top.png")
```

### 3. 工具一览

| 工具 | 作用 |
| --- | --- |
| `ui_list` | 列出所有控件与菜单动作（id、类型、名称、可见/可用/选中值、分组展开状态） |
| `ui_get` | 读单个控件的完整属性 |
| `ui_act` | 操作控件：`click` / `set` / `toggle` / `hover` / `close`，可带动画时长 |
| `preview_state` | 预览区尺寸、缩放、平移、可视区域、**画面颜色数 `colorCount` 与调色板** |
| `preview_zoom` | 以指定图像坐标为中心缩放（可带动画） |
| `preview_screenshot` | 截取预览视口或整图，PNG 返回并可落盘 |
| `preview_pointer` | 在预览里模拟鼠标（移动/按下/拖拽），坐标是视口坐标 |
| `project_open` | 打开图片或 `*.pcblg` 工程 |
| `project_save` | 保存 `*.pcblg` 工程 |
| `layers_export` | 导出四层图纸（ENIG/HASL/OSP 自动命名） |
| `app_state` | 工程状态、ENIG 比例、边缘/描边生效条件、小点/网点/曲线边缘参数、MCP 自身状态 |

控件 id 约定：全局滑杆用功能名（`goldThreshold`、`silkThreshold`、`transThreshold`、`speckMinArea`、`edgeSmoothRadius`、`globalMeshPitch`…），区域用 `local_<参数>`，预览用 `preview.composite`、`preview.top_copper` 等；完整清单见 [docs/MCP接口说明.md](docs/MCP接口说明.md)。

`preview_state` / `preview_screenshot` / `preview_pointer` 的 `view` 取值随模式与面别：
`composite` 与 `3d` 恒可用；图层名在**正面**为 `Top_Copper` / `Top_Mask` / `Top_Silk` / `Bottom_Mask`，
**双面模式切到背面编辑**（`ui_act` id `previewSideBack`）后为 `Bottom_Copper` / `Bottom_Mask` / `Bottom_Silk`
（此时 `Top_*` 返回 `Unknown preview`）。

## 技术要点

### 1. 图像分层核心
基于阈值与颜色/亮度规则，将输入图像自动拆分为 PCB 制造所需层，统一流程输出四层图。
表面工艺支持沉金 / 喷锡 / OSP（玫瑰金 #F0AA93），金属像素按所选工艺的色相匹配（色值可在「颜色设置」中自定义）。

### 2. 边缘增强与描边
- 边缘增强：使用拉普拉斯算子强化轮廓与细节边界
- 描边（Canny Stroke）：稳定的线条提取，适合插画轮廓
- 自动反色范围：按局部环境决定边缘色，减轻明暗背景对比不足

### 3. 高斯预滤波
可在边缘处理前降噪去杂点，可开关，提升边缘处理稳定性。

### 4. Douglas-Peucker 路径抽稀（实验性）
对轮廓路径抽稀简化、减少冗余点，支持容忍度与线宽参数。

### 5. 自动布灯建议
基于图像分布与权重给出布灯候选点，支持手动覆盖调整。

### 6. 细碎小点清除
对铜/阻焊/丝印/底透光四层各自做 4 连通域扫描：面积小于阈值（`0~200` 像素）的孤立色块与被金属线/封闭轮廓围住的小碎点一律回填为周围色/底色。判定按“层内独立碎块”做，不做邻域投票回填，因此阈值调大只会单调清除更多碎点，不会把原本零星的小点连成大块。阈值按原图像素面积给定（预览缩小渲染时按面积比折算）；细走线与大面积图形不受影响。

### 7. 曲线边缘与分区操作

在「边缘操作 → 曲线边缘」设置半径，收起再展开不会重置数值。「边缘操作」默认关闭（分组收起），展开分组即启用全局描边／增强，收起即关闭。「区域选择/编辑」中可为选定区域覆盖全局边缘设置，分别调整模式、阈值、金属勾线、线宽、是否开窗及平滑半径；其他区域不受该次覆盖影响。

四个生产层的曲线平滑在 CPU 上并行计算，合成预览通过查表更新；GPU 后端仍负责基础分层。小区域平滑只处理其外接范围及必要的邻域。

把每层的二值边界转成有符号距离场，做半径 r 的均值模糊后取零等值面重画，等价于一次平均曲率流：阶梯状的锯齿被抹平成连续曲线，L 形直角只在 r 范围内轻微圆角、不会削成 C。半径越小越保守。为避免误伤，面积小且细的连通块（走线、细笔画，≥40 像素）从原图补回，只有真正破碎的小碎片会被并进大色块。合成预览跟随平滑后的分层重着色，颜色取自原调色板，不引入中间色。

### 8. 网孔灰度丝印（网点）
按像素明暗决定网点孔径：`灰度下限` 以下保留常规丝印判定，`[灰度下限, 灰度上限]` 拉伸成完整孔径，`抖动灰度` 做正负曝光补偿，`极性` 可把点与背景互换，`斑点起伏` 让局部斑点大小不均。孔洞形状有圆形/方形/不规则圆点/不规则方块，排列支持**网格排列（默认首选）/ 自适应灰度（按灰度动态变化大小与间距）/ 交错排列 / 散乱排列**。网点只在阻焊（含敷铜深浅）与丝印之间互为点阵补灰度，**不干扰或附着金属与沉金**；选中精细区域后可单独勾选`关闭本区域网点渲染`，或单独开启区域网点覆盖全局。

### 9. 显示抗锯齿与配色
预览默认不做抗锯齿，按最近邻缩放绘制，画面除灯光外固定为 4~5 色（金属/阻焊/阻焊暗部/丝印/裸露基材），便于核对真实出稿的分色；`Option -> 抗锯齿显示` 打开后边界以浅色过渡，观感更柔和，但会引入中间色，不适合用来判断分色。

### 10. GPU 渲染后端（OpenGL 计算着色器）
分层基底的逐像素判定（金属/丝印/阻焊/铜皮/裸露基材 + 网点）可以在 GPU 上用 OpenGL 4.3 compute shader 并行算，走标准 OpenGL 管线，NVIDIA / AMD / Intel 都能用，不需要 CUDA。初始化失败（驱动缺失、远程桌面、虚拟显卡、小显存）时静默回落 CPU，出图结果不受影响。菜单 `性能 -> 渲染后端` 提供三档：

| 选项 | 行为 |
| --- | --- |
| 自动（推荐） | 大图（≥20 万像素）走 GPU，预览小图留在 CPU，失败自动回落 |
| 仅 CPU（多线程） | 强制 CPU 多线程（按行分块） |
| GPU（OpenGL 计算） | 强制 GPU，失败会提示并回落 |

选择写入配置项 `render/backend`（0 自动 / 1 CPU / 2 GPU）。GPU 路径把每像素分类压成 1 个字节回读、再在 CPU 侧按行并行展开成 5 张图层，避免 47MB 的回读开销；源图与区域归属不变时跳过重复上传。实测 1279×1841 的图：CPU 约 74ms、GPU 约 41ms（约 1.8×），四条图层逐像素差异 ≤0.004%（只出现在阈值边界像素上）。`性能` 菜单里还会显示识别到的 GPU 型号与 CPU 线程数。

## 性能、兼容性与优化处理

- GPU 计算后端：`性能 -> 渲染后端` 可切「自动 / 仅 CPU / GPU」，跨厂商 OpenGL 4.3，不可用时静默回落 CPU
- 渲染可观测：MCP 的 `app_state` 返回 `renderMs`、`render.backend/active/device/error`，能直接看到这次到底走了哪条路径、耗时多少
- 边缘计算缓存化：避免重复计算，边缘模式切换与反复预览响应迅速
- 渐进式渲染：滑块拖动时按「自适应预览 → 可选细化 → 原图」三阶段逐帧渲染，预览分辨率随图片尺寸自适应，大图操作不卡顿
- 大图高稳定导入：像素上限预判与自动缩放，降低崩溃风险
- 图片格式强兼容：文件头检测，处理后缀与真实编码不一致的图片
- C++底层，性能强悍，内存占用少



## 作者及感谢

**作者**：<br>
[@芙ling痛恨数学分析](https://space.bilibili.com/549252923) 独立开发并持续维护本软件
<br>
**感谢**：  
[@御坂10297号](https://space.bilibili.com/454466365) 制作教学视频并分享项目  
[@Laplac_heroin](https://space.bilibili.com/3461564136950176) 优化软件使用体验  
[FluentUI3Style](https://github.com/XHY-ChuJian/FluentUIStyle)（作者 [@XHY-ChuJian](https://github.com/XHY-ChuJian)，MIT License）—— 本软件 Fluent/WinUI3 界面风格基于该项目，内嵌于 `third_party/FluentUI3Style/`，其授权许可见该目录下 `LICENSE`

[@Laplac_heroin](https://space.bilibili.com/3461564136950176) 移植本软件为Web便携版[PCB_lightgraph_Portable](https://github.com/Ashlixy17/PCB_lightgraph_Portable) 

[@G100wasd](https://github.com/G100wasd)移植本软件为嘉立创EDA插件[PCB_lightgraph_Extension](https://github.com/G100wasd/PCB_lightgraph_Extension)

### 如果觉得软件对你有帮助，帮忙点个 Star 吧！~（网页最上方右上角的小星星），这就是对我们最大的支持了！

## Star History

<a href="https://www.star-history.com/?repos=tomatorigid%2FPCB_lightgraph&type=date&legend=top-left">
 <picture>
   <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=tomatorigid/PCB_lightgraph&type=date&theme=dark&legend=top-left&sealed_token=QNFNJNGUJKfKO5lynTvy4Xinwg9Yh7bzuUnlw3iSACeBt--ZSlbPpRMhwx9JgCGHuynTjOXSWDip844r2HoepvIPZFmCFb01n4MKGWEUSfksLCMbLoVceUVb9_GTp7O2lFr9QK_KqM3qcU1m-RZdXCTt-3mvgfcyYBhH-39-UmUGAA7-FFxGUpgMpTUU" />
   <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=tomatorigid/PCB_lightgraph&type=date&legend=top-left&sealed_token=QNFNJNGUJKfKO5lynTvy4Xinwg9Yh7bzuUnlw3iSACeBt--ZSlbPpRMhwx9JgCGHuynTjOXSWDip844r2HoepvIPZFmCFb01n4MKGWEUSfksLCMbLoVceUVb9_GTp7O2lFr9QK_KqM3qcU1m-RZdXCTt-3mvgfcyYBhH-39-UmUGAA7-FFxGUpgMpTUU" />
   <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=tomatorigid/PCB_lightgraph&type=date&legend=top-left&sealed_token=QNFNJNGUJKfKO5lynTvy4Xinwg9Yh7bzuUnlw3iSACeBt--ZSlbPpRMhwx9JgCGHuynTjOXSWDip844r2HoepvIPZFmCFb01n4MKGWEUSfksLCMbLoVceUVb9_GTp7O2lFr9QK_KqM3qcU1m-RZdXCTt-3mvgfcyYBhH-39-UmUGAA7-FFxGUpgMpTUU" />
 </picture>
</a>

## 从源码构建

### 依赖

| 组件 | 版本要求 | 说明 |
|---|---|---|
| Qt | **6.9.x** `msvc2022_64` | ⚠️ **不要用 Qt 6.5.x**：它与 MSVC 14.4x+ 不兼容，链接期会报 `QList`/`stdext` 相关错误 |
| MSVC | Visual Studio 2022 或 2026（含 Windows SDK） | 需要 `vcvars64.bat` |
| 系统 | Windows 10/11 x64 | 项目使用 Win32 API（窗口枚举、UIA） |

### 一键构建 + 打包

```bat
scripts\build-and-package.bat
```

产物在 `dist\`：可直接分发，**目标机无需安装 Qt**（已由 `windeployqt` 拷贝运行时）。
脚本会自动探测 Qt 与 MSVC 的常见安装位置；装在别处时用环境变量指定：

```bat
set QTDIR=C:\Qt\6.9.3\msvc2022_64
set VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat
scripts\build-and-package.bat
```

### 一键跑完全部验证

```bat
python tests\tools\run_all.py --port 18766 --rounds 20
```

依次跑：单测（13 套）→ 功能冒烟 → 动态回归 → 9 配置导出矩阵 → 长稳循环 → 打包产物冒烟，最后汇总 `TOTAL: n/m 套通过`。

**每套用独立的应用实例**：各套从干净状态开始，避免教程激活、彩色丝印、双面模式等残留影响后续结果。

端口被占用时直接报错退出。

### 动态回归（协议 / 生命周期 / 畸形输入 / 并发）

```bat
python tests\tools\mcp_dynamic_test.py
```

对着运行中的应用跑，覆盖 `initialize`/`tools/list`、工程保存与重开、图层导出、
非有限尺寸拒绝、65 条目的 zip 炸弹、客户端断开竞态、通知 202 语义等。

端口不是默认值时：

```bat
python tests\tools\mcp_dynamic_test.py --port 18777 --out D:\some\dir
```

### 长稳循环（内存/句柄不增长）

```bat
python tests\tools\stability_run.py --rounds 100
```

反复「开图 → 调参 → 图层导出」，每 10 轮做一次保存/重开，中途插一次 4096² 大图，
定期采样工作集与句柄数。仅 Windows 能读进程指标，其他平台该列显示 `None`。

### 导出矩阵（9 种配置 × 两套校验器）

```bat
python tests\tools\eprj3_matrix.py
```

逐档导出普通 / 白阻焊 / 圆角+孔 / 喷锡 / OSP / 彩色丝印 / LED 灯条 / 双面 / 双面+彩丝，
每档都用自写校验器（含清单↔PCB 身份闭合）与官方 Schema 校验器检查一遍。

> 每档开始前会**复位基线设置**，各档使用独立的导出配置。

### 确认打包产物没有过期

```bat
scripts\check-dist-freshness.bat
```

打包脚本会在 `dist\BUILD_COMMIT.txt` 写下当时的 HEAD。源码改动后若未重新打包，这个检查会报 `STALE` 并返回退出码 1。

> 打包是按当下源码构建，之后修改源码不会自动更新 `dist\`；源码领先于打包时，该检查会报告 `STALE`。

### 只构建、不打包

```bat
mkdir build && cd build
qmake ..\PCB_lightgraph.pro CONFIG+=release
nmake
```

### 运行单元测试（13 套）

```bat
scripts\build-tests.bat --run
```

覆盖渐进渲染调度、LED 布局与合成遮罩、曲线边缘/细线保留、DXF 解析与板框导入、`.eprj3` 几何与事务恢复、自适应网点、灰度一致性、图层导出等。加 `--run` 会在离屏模式执行并打印每套的通过数。

### 命令行开关（自动化/测试用）

| 变量 | 作用 |
|---|---|
| `PCBLG_SKIP_WELCOME=1` | 跳过欢迎页 |
| `PCBLG_SKIP_TUTORIAL=1` | 跳过新手教程 |
| `PCBLG_MCP_PORT=18765` | 指定内置 MCP 服务端口（默认 18765） |
| `PCBLG_TEST_FORCE_GPU_FAIL=1` | 故障注入：强制 GPU 初始化失败，验证回落 CPU |
| `PCBLG_TEST_NESTED_CALL=1` | 故障注入：启用自动化重入探针 |
| `PCBLG_TEST_FAIL_RESTORE_PCB=1` | 故障注入：强制导出失败时的旧 PCB 恢复失败（验证必须保留 `.prev` 与事务日志） |

> 后三项仅用于验证，正常使用不要设置。

## 许可证

本项目代码采用 [MIT License](https://opensource.org/licenses/MIT) 开源，您可以自由使用、修改、分发，仅需保留版权声明与许可证文本。

> 代码本身许可宽松，但本软件产出的图纸与成品画面属于二次创作范畴，其合规性取决于您所使用的原始素材，与代码许可无关。

---

### 声明

本软件是一款将 2D 插画转换为 PCB 分层图纸的开源工具（以下简称"本工具"），主要面向学习、研究与个人创作。

1. **素材版权由使用者负责**：本工具不会为输入图像做版权审查。若您使用他人的原创作品（插画、角色形象、图片等）进行制作，请确保已获得相应授权；因素材侵权产生的纠纷与责任由使用者自行承担，与作者及本工具无关。
2. **肖像与隐私**：请勿使用本工具处理涉及他人肖像、隐私或敏感内容的图像。
3. **商用免责**：若有商家/商贩使用本工具进行 PCB 周边产品的生产与销售，由此产生的产品质量、商业模式、版权纠纷及其他一切问题与后果，均与作者及本工具无关，作者不承担任何责任。
4. **按现状提供（AS-IS）**：本工具按现状提供，不附带任何明示或暗示的担保，作者不对其适用性、可靠性或特定用途作出任何保证。
5. 使用本工具即视为已阅读并同意以上内容。
