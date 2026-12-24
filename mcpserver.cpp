#include "mcpserver.h"
#include "appinfo.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

namespace {
const int MaxRequestBytes = 8 * 1024 * 1024;
const int MaxHeaderBytes = 64 * 1024;
const int MaxLineBytes = 16 * 1024;
const int MaxConnections = 32;

QJsonObject schemaProperty(const QString &type, const QString &description)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), type);
    o.insert(QStringLiteral("description"), description);
    return o;
}

QJsonObject tool(const QString &name, const QString &description, const QJsonObject &properties,
                 const QJsonArray &required = QJsonArray())
{
    QJsonObject input;
    input.insert(QStringLiteral("type"), QStringLiteral("object"));
    input.insert(QStringLiteral("properties"), properties);
    if (!required.isEmpty())
        input.insert(QStringLiteral("required"), required);
    QJsonObject result;
    result.insert(QStringLiteral("name"), name);
    result.insert(QStringLiteral("description"), description);
    result.insert(QStringLiteral("inputSchema"), input);
    return result;
}

QJsonObject enumProperty(const QString &description, const QJsonArray &values)
{
    QJsonObject o = schemaProperty(QStringLiteral("string"), description);
    o.insert(QStringLiteral("enum"), values);
    return o;
}
}

McpServer::McpServer(QObject *parent)
    : QObject(parent), m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &McpServer::onConnection);
    // R6：空闲超时。长期挂着的回环连接会占住连接数上限（32）并让 handle 数只增不减。
    // 只清扫「不在处理中且缓冲区已空」的连接，长耗时工具调用不受影响。
    m_idleTimer = new QTimer(this);
    m_idleTimer->setInterval(1000);
    connect(m_idleTimer, &QTimer::timeout, this, &McpServer::sweepIdleConnections);
}

bool McpServer::start(quint16 port, Handler handler)
{
    m_handler = std::move(handler);
    if (m_server->isListening())
        m_server->close();
    m_lastError.clear();
    if (port == 0) {
        m_lastError = QStringLiteral("端口无效");
        return false;
    }
    const bool listening = m_server->listen(QHostAddress::LocalHost, port);
    if (listening && m_idleTimer && !m_idleTimer->isActive())
        m_idleTimer->start();
    if (listening) {
        m_port = m_server->serverPort();
    } else {
        m_port = 0;
        m_lastError = m_server->errorString();
    }
    return listening;
}

void McpServer::stop()
{
    if (m_idleTimer) m_idleTimer->stop();
    if (m_server->isListening())
        m_server->close();
    const QList<QTcpSocket*> sockets = m_buffers.keys();
    for (QTcpSocket* socket : sockets) {
        const bool busy = m_processing.value(socket, false);
        disableReadyRead(socket);
        // 正在处理的请求仍持有该 socket，立即 deleteLater 会在嵌套事件循环中变成悬空指针。
        if (busy)
            m_closeWhenIdle.insert(socket);
        socket->disconnectFromHost();
        if (!busy)
            socket->deleteLater();
    }
    m_buffers.clear();
    m_processing.clear();
    m_readyReadConnections.clear();
    m_activeSockets.clear();
    m_port = 0;
}

bool McpServer::isListening() const
{
    return m_server && m_server->isListening();
}

quint16 McpServer::port() const
{
    return m_server && m_server->isListening() ? m_server->serverPort() : m_port;
}

int McpServer::connectionCount() const
{
    return m_buffers.size();
}

QJsonArray McpServer::tools()
{
    QJsonArray result;
    {
        QJsonObject p;
        QJsonObject includeHidden = schemaProperty(QStringLiteral("boolean"), QStringLiteral("是否包含隐藏控件"));
        includeHidden.insert(QStringLiteral("default"), true);
        p.insert(QStringLiteral("includeHidden"), includeHidden);
        result.append(tool(QStringLiteral("ui_list"), QStringLiteral("列出界面控件"), p));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("id"), schemaProperty(QStringLiteral("string"), QStringLiteral("控件 ID")));
        result.append(tool(QStringLiteral("ui_get"), QStringLiteral("读取控件状态"), p, QJsonArray{QStringLiteral("id")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("id"), schemaProperty(QStringLiteral("string"), QStringLiteral("控件 ID")));
        p.insert(QStringLiteral("action"), enumProperty(QStringLiteral("控件操作"), QJsonArray{QStringLiteral("click"), QStringLiteral("set"), QStringLiteral("expand"), QStringLiteral("collapse"), QStringLiteral("select"), QStringLiteral("open"), QStringLiteral("close")}));
        p.insert(QStringLiteral("value"), schemaProperty(QStringLiteral("any"), QStringLiteral("set/select 操作的值")));
        QJsonObject duration = schemaProperty(QStringLiteral("integer"), QStringLiteral("动画时长毫秒"));
        duration.insert(QStringLiteral("default"), 240);
        p.insert(QStringLiteral("durationMs"), duration);
        result.append(tool(QStringLiteral("ui_act"), QStringLiteral("操作界面控件"), p, QJsonArray{QStringLiteral("id"), QStringLiteral("action")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), enumProperty(QStringLiteral("预览视图"), QJsonArray{QStringLiteral("composite"), QStringLiteral("3d"), QStringLiteral("Top_Copper"), QStringLiteral("Top_Mask"), QStringLiteral("Top_Silk"), QStringLiteral("Bottom_Copper"), QStringLiteral("Bottom_Mask"), QStringLiteral("Bottom_Silk")}));
        result.append(tool(QStringLiteral("preview_state"), QStringLiteral("读取预览状态"), p, QJsonArray{QStringLiteral("view")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图")));
        p.insert(QStringLiteral("zoom"), schemaProperty(QStringLiteral("number"), QStringLiteral("缩放值")));
        p.insert(QStringLiteral("centerX"), schemaProperty(QStringLiteral("number"), QStringLiteral("原图中心 X")));
        p.insert(QStringLiteral("centerY"), schemaProperty(QStringLiteral("number"), QStringLiteral("原图中心 Y")));
        p.insert(QStringLiteral("anchorX"), schemaProperty(QStringLiteral("number"), QStringLiteral("逻辑预览锚点 X")));
        p.insert(QStringLiteral("anchorY"), schemaProperty(QStringLiteral("number"), QStringLiteral("逻辑预览锚点 Y")));
        p.insert(QStringLiteral("durationMs"), schemaProperty(QStringLiteral("integer"), QStringLiteral("动画时长毫秒")));
        result.append(tool(QStringLiteral("preview_zoom"), QStringLiteral("设置预览缩放"), p, QJsonArray{QStringLiteral("view"), QStringLiteral("zoom")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图（composite/3d/Top_Copper/...）")));
        QJsonObject maxWidth = schemaProperty(QStringLiteral("integer"), QStringLiteral("最大宽度"));
        maxWidth.insert(QStringLiteral("default"), 1600);
        p.insert(QStringLiteral("maxWidth"), maxWidth);
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选输出路径")));
        p.insert(QStringLiteral("yaw"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 视角偏航角（度）")));
        p.insert(QStringLiteral("pitch"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 视角俯仰角（度）")));
        p.insert(QStringLiteral("distance"), schemaProperty(QStringLiteral("number"), QStringLiteral("3D 相机距离")));
        result.append(tool(QStringLiteral("preview_screenshot"), QStringLiteral("保存预览截图"), p, QJsonArray{QStringLiteral("view")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("view"), schemaProperty(QStringLiteral("string"), QStringLiteral("预览视图")));
        p.insert(QStringLiteral("phase"), enumProperty(QStringLiteral("指针阶段"), QJsonArray{QStringLiteral("press"), QStringLiteral("move"), QStringLiteral("release"), QStringLiteral("click")}));
        p.insert(QStringLiteral("x"), schemaProperty(QStringLiteral("number"), QStringLiteral("预览逻辑坐标 X")));
        p.insert(QStringLiteral("y"), schemaProperty(QStringLiteral("number"), QStringLiteral("预览逻辑坐标 Y")));
        p.insert(QStringLiteral("button"), enumProperty(QStringLiteral("鼠标按键"), QJsonArray{QStringLiteral("left"), QStringLiteral("middle"), QStringLiteral("right")}));
        p.insert(QStringLiteral("modifiers"), schemaProperty(QStringLiteral("array"), QStringLiteral("shift/ctrl/alt 修饰键")));
        result.append(tool(QStringLiteral("preview_pointer"), QStringLiteral("发送预览指针事件"), p, QJsonArray{QStringLiteral("view"), QStringLiteral("phase"), QStringLiteral("x"), QStringLiteral("y")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("正面图片或 .pcblg 工程路径")));
        p.insert(QStringLiteral("backPath"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：双面艺术画背面图片路径")));
        p.insert(QStringLiteral("artMode"), enumProperty(QStringLiteral("可选：艺术画类型"), QJsonArray{QStringLiteral("backlit"), QStringLiteral("double_sided")}));
        p.insert(QStringLiteral("silkMode"), enumProperty(QStringLiteral("可选：丝印类型"), QJsonArray{QStringLiteral("normal"), QStringLiteral("color")}));
        result.append(tool(QStringLiteral("project_open"), QStringLiteral("打开图片或工程"), p, QJsonArray{QStringLiteral("path")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("path"), schemaProperty(QStringLiteral("string"), QStringLiteral("工程路径")));
        result.append(tool(QStringLiteral("project_save"), QStringLiteral("保存工程"), p, QJsonArray{QStringLiteral("path")}));
    }
    {
        // tutorial_control 早已在 automationCall 中实现，但此前没有 MCP 工具入口，
        // 外部只能读 app_state.tutorial、无法驱动教程步骤，等于教程流程不可自动化验证。
        QJsonObject p;
        p.insert(QStringLiteral("action"), enumProperty(QStringLiteral("动作"),
            QJsonArray{QStringLiteral("start_basic"), QStringLiteral("start_color_double"),
                       QStringLiteral("set_scale"), QStringLiteral("goto"),
                       QStringLiteral("resize_window")}));
        p.insert(QStringLiteral("stepIndex"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：起始步骤序号")));
        p.insert(QStringLiteral("lockBasicMode"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：锁定基础模式")));
        p.insert(QStringLiteral("scale"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：卡片缩放（get/set_scale 用）")));
        p.insert(QStringLiteral("persist"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否持久化缩放")));
        p.insert(QStringLiteral("width"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：窗口宽度")));
        p.insert(QStringLiteral("height"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：窗口高度")));
        result.append(tool(QStringLiteral("tutorial_control"), QStringLiteral("驱动新手教程流程"), p,
                           QJsonArray{QStringLiteral("action")}));
    }
    {
        // 同理：lighting3d_set 已实现但无 MCP 入口，3D 灯光/材质设置无法被自动化验证。
        QJsonObject p;
        p.insert(QStringLiteral("reset"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：先重置为默认灯光")));
        for (const char* key : {"keyIntensityPct", "fillIntensityPct", "rimIntensityPct",
                                "lightAzimuthDeg", "lightElevationDeg", "colorTempK",
                                "ambientIntensityPct", "envIntensityPct", "envRotationDeg",
                                "ambientTempK", "metalReflectPct", "metalGlossPct",
                                "maskReflectPct", "maskGlossPct"}) {
            p.insert(QString::fromLatin1(key), schemaProperty(QStringLiteral("integer"),
                     QStringLiteral("可选：%1").arg(QString::fromLatin1(key))));
        }
        result.append(tool(QStringLiteral("lighting3d_set"), QStringLiteral("设置 3D 灯光与材质"), p, QJsonArray{}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("directory"), schemaProperty(QStringLiteral("string"), QStringLiteral("导出目录")));
        result.append(tool(QStringLiteral("layers_export"), QStringLiteral("导出图层"), p, QJsonArray{QStringLiteral("directory")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("directory"), schemaProperty(QStringLiteral("string"), QStringLiteral("导出工程父目录（实际生成在 directory/projectName/ 下）")));
        p.insert(QStringLiteral("projectName"), schemaProperty(QStringLiteral("string"), QStringLiteral("工程名称（决定文件夹与 .eprj3 文件名）")));
        p.insert(QStringLiteral("widthMm"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：PCB 物理宽度（mm），省略时默认按长边 100mm 等比计算")));
        p.insert(QStringLiteral("heightMm"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：PCB 物理高度（mm），省略时按原图纵横比计算")));
        p.insert(QStringLiteral("simplifyContours"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否轻度简化像素轮廓以减小文件体积（默认 false）")));
        result.append(tool(QStringLiteral("eprj3_export"), QStringLiteral("导出嘉立创 EDA 专业版 .eprj3 文件夹工程"), p, QJsonArray{QStringLiteral("directory")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("eprj3FilePath"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：.eprj3 文件完整路径（省略时自动使用最近一次 eprj3_export 导出的工程）")));
        p.insert(QStringLiteral("isColorSilk"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否按彩色丝印同步 3D 预览（省略时自动按当前工程丝印模式）")));
        result.append(tool(QStringLiteral("jlc_open_3d"), QStringLiteral("非阻塞启动嘉立创 EDA 专业版一键导入 .eprj3 并进入 3D 预览（立即返回，配合 jlc_3d_status 轮询进度）"), p, QJsonArray{}));
    }
    {
        result.append(tool(QStringLiteral("jlc_3d_status"), QStringLiteral("非阻塞查询嘉立创 EDA 一键导入与 3D 预览的实时加载进度与状态"), QJsonObject()));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("enabled"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：启用/关闭双板背光电路板与铜柱结构")));
        p.insert(QStringLiteral("showDriverBoardIn3D"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：在 3D 预览中显示铜柱、驱动板与背面器件")));
        p.insert(QStringLiteral("linkRadiusToStandoff"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：光学散射半径随铜柱高度物理联动")));
        p.insert(QStringLiteral("standoffSpec"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：铜柱规格 0=M2, 1=M1.6")));
        p.insert(QStringLiteral("standoffCount"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：铜柱数量 4 或 2")));
        p.insert(QStringLiteral("standoffHeightMm"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：铜柱高度 2..10 mm")));
        p.insert(QStringLiteral("driverMaskColor"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：背光驱动板阻焊色 0蓝 1黑 2红 3绿 4白 5黄 6紫")));
        p.insert(QStringLiteral("lightSourceMode"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：光源类型 0=多点贴片LED, 1=市售固定灯丝(26/38/53mm), 2=自由灯棒")));
        p.insert(QStringLiteral("smdPackage"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：贴片LED封装 0=0603, 1=0805, 2=2835")));
        p.insert(QStringLiteral("allowFil26mm"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：允许 26mm 灯丝")));
        p.insert(QStringLiteral("allowFil38mm"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：允许 38mm 灯丝")));
        p.insert(QStringLiteral("allowFil53mm"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：允许 53mm 灯丝")));
        p.insert(QStringLiteral("fixedCatalogColor"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：-1=自动分色, 0=暖白 1=白光 2=红 3=蓝 4=粉 5=绿")));
        p.insert(QStringLiteral("powerMode"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：供电 0=USB 5V直供, 1=锂电池3.7V充放电")));
        p.insert(QStringLiteral("chargerIc"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：充电IC 0=TP4056, 1=TP4057, 2=LGS4056H")));
        p.insert(QStringLiteral("batteryConnector"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：电池座 0=PH2.0, 1=MX1.25, 2=仅焊盘")));
        p.insert(QStringLiteral("includeBatteryProtection"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：板载锂电保护 DW01A+8205A")));
        p.insert(QStringLiteral("controlMode"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：控制 0=常亮 1=拨动开关 2=物理按键调光 3=电容触摸开关 4=电容触摸无级调光")));
        p.insert(QStringLiteral("dimmerIc"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：调光/触摸IC 0=SGL8022W, 1=TTP223, 2=EC190708")));
        p.insert(QStringLiteral("passivePackage"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：阻容封装 0=0603, 1=0805, 2=1206")));
        p.insert(QStringLiteral("usbEdge"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：USB板边 0底 1右 2左 3顶")));
        p.insert(QStringLiteral("usbPosPct"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：USB沿边位置 15..85")));
        p.insert(QStringLiteral("controlEdge"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：开关/触摸板边 0底 1右 2左 3顶")));
        p.insert(QStringLiteral("controlPosPct"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：开关/触摸沿边位置 15..85")));
        p.insert(QStringLiteral("panelizeMode"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：拼版方式 0=独立双工程 1=邮票孔 2=V-Cut")));
        p.insert(QStringLiteral("ledCount"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：目标布灯数量（贴片 1..24，灯丝 1..10）")));
        p.insert(QStringLiteral("autoLayout"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：配置完成后立即按当前硬件规格执行自动布灯并更新 3D 双板预览")));
        result.append(tool(QStringLiteral("backlight_config"), QStringLiteral("配置双板背光电路板、铜柱结构、关键器件选型并可选触发自动布灯"), p, QJsonArray{}));
    }
    {
        QJsonObject p;
        QJsonObject pwm = schemaProperty(QStringLiteral("number"), QStringLiteral("可选：PWM 调光占空比（5..100%，默认 100）"));
        pwm.insert(QStringLiteral("default"), 100);
        p.insert(QStringLiteral("pwmDutyPct"), pwm);
        QJsonObject bat = schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：锂电池容量 mAh（100..10000，默认 1000）"));
        bat.insert(QStringLiteral("default"), 1000);
        p.insert(QStringLiteral("batteryCapacityMah"), bat);
        p.insert(QStringLiteral("heatmapPath"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：将朗伯体光学照度均匀度热力图保存为 PNG 的输出路径")));
        p.insert(QStringLiteral("thermalPath"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：将 2D PCB 空间温度场热力图保存为 PNG 的输出路径")));
        p.insert(QStringLiteral("includeChargingHeat"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否叠加锂电充电芯片（TP4056/TP4057）线性充电热源（边充边亮最坏态）")));
        QJsonObject useEda = schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否优先采用最近一次嘉立创 EDA 生成/同步的真实 PCB 器件坐标进行 2D 热仿真（默认 true）"));
        useEda.insert(QStringLiteral("default"), true);
        p.insert(QStringLiteral("useEdaLayout"), useEda);
        QJsonObject inc = schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：是否在返回中附带完整器件/焊盘/网表 JSON（默认 false）"));
        inc.insert(QStringLiteral("default"), false);
        p.insert(QStringLiteral("includeDesign"), inc);
        result.append(tool(QStringLiteral("backlight_simulate"), QStringLiteral("运行背光驱动电路非线性 I-V、2D PCB 空间温度场热仿真（优先使用嘉立创 EDA 同步的真实 PCB 器件坐标）、电阻余量与光学均匀度仿真"), p, QJsonArray{}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("directory"), schemaProperty(QStringLiteral("string"), QStringLiteral("输出父目录（实际生成在 directory/projectName/ 下）")));
        p.insert(QStringLiteral("projectName"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：工程/文件前缀名（默认 Backlight_Driver）")));
        p.insert(QStringLiteral("pwmDutyPct"), schemaProperty(QStringLiteral("number"), QStringLiteral("可选：SPICE 与仿真所用的 PWM 占空比（5..100%，默认 100）")));
        p.insert(QStringLiteral("batteryCapacityMah"), schemaProperty(QStringLiteral("integer"), QStringLiteral("可选：续航估算所用的电池容量 mAh（默认 1000）")));
        p.insert(QStringLiteral("includeChargingHeat"), schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：2D PCB 热仿真是否计入充电芯片发热")));
        result.append(tool(QStringLiteral("backlight_export_stage2"), QStringLiteral("一键导出背光驱动板制造与仿真资料（嘉立创 SMT BOM/CPL CSV、SPICE .cir、2D PCB 热力图、光学热力图与 JSON 报告）"), p, QJsonArray{QStringLiteral("directory")}));
    }
    {
        QJsonObject p;
        p.insert(QStringLiteral("projectName"), schemaProperty(QStringLiteral("string"), QStringLiteral("可选：在嘉立创 EDA 中创建的工程名前缀（默认 PCB_Backlight_Driver）")));
        QJsonObject keep = schemaProperty(QStringLiteral("boolean"), QStringLiteral("可选：生成后是否保留可见嘉立创 EDA 窗口与会话（默认 true；自动化无头测试可传 false）"));
        keep.insert(QStringLiteral("default"), true);
        p.insert(QStringLiteral("keepWindowOpen"), keep);
        result.append(tool(QStringLiteral("backlight_open_in_eda"), QStringLiteral("步骤 ①：非阻塞调用嘉立创 EDA 专业版创建真实工程、放置立创官方原理图符号并自动连线标网、同步导入 PCB 真实封装并按物理坐标摆好器件与板框/铜柱孔，同时回读真实 PCB 坐标（配合 backlight_eda_status 轮询）"), p, QJsonArray{}));
    }
    {
        result.append(tool(QStringLiteral("backlight_sync_from_eda"), QStringLiteral("步骤 ②：非阻塞从已打开的嘉立创 EDA 专业版 PCB 窗口实时回读当前器件物理坐标与层信息（用户在 EDA 中拖动器件后可调用本工具刷新，配合 backlight_eda_status 轮询后调用 backlight_simulate 重算 2D 热仿真）"), QJsonObject()));
    }
    {
        result.append(tool(QStringLiteral("backlight_eda_status"), QStringLiteral("非阻塞查询嘉立创 EDA 驱动原理图/PCB 构建或坐标同步的实时进度与结果"), QJsonObject()));
    }
    result.append(tool(QStringLiteral("app_state"), QStringLiteral("读取应用状态"), QJsonObject()));
    return result;
}

void McpServer::onConnection()
{
    while (m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        if (m_buffers.size() >= MaxConnections) {
            // 回环端口同样可能被本机进程耗尽：限制并发连接数，超限直接拒绝。
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        m_buffers.insert(socket, QByteArray());
        m_processing.insert(socket, false);
        m_activeSockets.insert(socket);
        m_lastActivity[socket].start();
        const QMetaObject::Connection readyRead = connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        m_readyReadConnections.insert(socket, readyRead);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            const bool busy = m_processing.value(socket, false);
            m_activeSockets.remove(socket);
            removeSocket(socket);
            if (busy)
                m_closeWhenIdle.insert(socket);
            else
                socket->deleteLater();
        });
    }
}

void McpServer::disableReadyRead(QTcpSocket *socket)
{
    // 处理期间停止继续读取，避免同一连接上的后续数据触发重入。
    if (!socket) return;
    const QMetaObject::Connection connection = m_readyReadConnections.take(socket);
    if (connection) QObject::disconnect(connection);
}

void McpServer::onReadyRead(QTcpSocket *socket)
{
    if (!socket || !m_buffers.contains(socket) || m_processing.value(socket))
        return;
    m_buffers[socket].append(socket->readAll());
    m_lastActivity[socket].restart();
    if (m_buffers[socket].size() > MaxRequestBytes + MaxHeaderBytes) {
        sendResponse(socket, 431, QByteArray("{\"error\":\"request too large\"}"));
        // 必须走 finishRequest：否则 m_processing 残留 true，disconnected 会把 socket 记进
        // m_closeWhenIdle 而永不 deleteLater，形成连接/socket 泄漏并绕过连接数上限。
        finishRequest(socket);
        return;
    }
    const QByteArray &buffer = m_buffers[socket];
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (buffer.size() > MaxHeaderBytes) {
            sendResponse(socket, 431, QByteArray("{\"error\":\"headers too large\"}"));
            finishRequest(socket);
        }
        return;
    }
    if (headerEnd > MaxHeaderBytes) {
        sendResponse(socket, 431, QByteArray("{\"error\":\"headers too large\"}"));
        finishRequest(socket);
        return;
    }
    const QByteArray headers = buffer.left(headerEnd);
    const QList<QByteArray> lines = headers.split('\n');
    qint64 contentLength = -1;
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.size() > MaxLineBytes) {
            sendResponse(socket, 431, QByteArray("{\"error\":\"header line too large\"}"));
            finishRequest(socket);
            return;
        }
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (key == "content-length") {
            bool ok = false;
            contentLength = value.toLongLong(&ok);
            if (!ok || contentLength < 0 || contentLength > MaxRequestBytes) {
                sendResponse(socket, 413, QByteArray("{\"error\":\"invalid content length\"}"));
                finishRequest(socket);
                return;
            }
        }
    }
    const QByteArray requestMethod = lines.value(0).trimmed().split(' ').value(0).toUpper();
    if (contentLength < 0) {
        if (requestMethod == "GET" || requestMethod == "OPTIONS")
            contentLength = 0;
        else {
            sendResponse(socket, 411, QByteArray("{\"error\":\"Content-Length required\"}"));
            finishRequest(socket);
            return;
        }
    }
    if (buffer.size() < headerEnd + 4 + contentLength)
        return;
    const QByteArray request = buffer.left(headerEnd + 4 + contentLength);
    m_processing[socket] = true;
    disableReadyRead(socket);
    QTimer::singleShot(0, this, [this, socket, request] {
        // stop() 之后排队的请求直接丢弃，并回收被推迟销毁的连接。
        if (!m_activeSockets.contains(socket)) {
            if (m_closeWhenIdle.remove(socket))
                socket->deleteLater();
            return;
        }
        processRequest(socket, request);
    });
}

void McpServer::processRequest(QTcpSocket *socket, const QByteArray &request)
{
    if (!socket || !m_activeSockets.contains(socket))
        return;
    const int headerEnd = request.indexOf("\r\n\r\n");
    const QList<QByteArray> lines = request.left(headerEnd).split('\n');
    const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
    const QByteArray method = requestLine.value(0).toUpper();
    const QByteArray path = requestLine.value(1);
    QByteArray host;
    QByteArray origin;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0) continue;
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (key == "host") host = value;
        if (key == "origin") origin = value;
    }
    if (!isAllowedHost(host) || !isAllowedOrigin(origin)) {
        sendResponse(socket, 403, QByteArray("{\"error\":\"forbidden host or origin\"}"));
        finishRequest(socket);
        return;
    }
    if (method == "OPTIONS") {
        sendResponse(socket, 204, QByteArray(), "Allow: POST, GET, OPTIONS\r\n");
        finishRequest(socket);
        return;
    }
    if (path == "/health") {
        if (method != "GET") {
            sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"));
        } else {
            QJsonObject health;
            health.insert(QStringLiteral("ok"), true);
            health.insert(QStringLiteral("service"), QStringLiteral("mcp"));
            sendJson(socket, 200, health);
        }
        finishRequest(socket);
        return;
    }
    if (path != "/mcp") {
        sendResponse(socket, 404, QByteArray("{\"error\":\"not found\"}"));
        finishRequest(socket);
        return;
    }
    if (method == "GET") {
        sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"), "Allow: POST, OPTIONS\r\n");
        finishRequest(socket);
        return;
    }
    if (method != "POST") {
        sendResponse(socket, 405, QByteArray("{\"error\":\"method not allowed\"}"));
        finishRequest(socket);
        return;
    }
    const QByteArray body = request.mid(headerEnd + 4);
    QJsonParseError parseError;
    QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    if (document.isNull() || !document.isObject()) {
        sendJson(socket, 400, errorObject(QJsonValue(), -32700, QStringLiteral("Parse error")));
        finishRequest(socket);
        return;
    }
    const QJsonObject rpc = document.object();
    const QJsonValue id = rpc.value(QStringLiteral("id"));
    const bool hasId = rpc.contains(QStringLiteral("id"));
    const QString rpcMethod = rpc.value(QStringLiteral("method")).toString();
    const QJsonValue paramsValue = rpc.value(QStringLiteral("params"));
    const QJsonObject params = paramsValue.isUndefined() ? QJsonObject() : paramsValue.toObject();
    if (!hasId) {
        // JSON-RPC notifications never invoke a tool handler and have no JSON body.
        sendResponse(socket, 202, QByteArray());
        finishRequest(socket);
        return;
    }
    QJsonObject response;
    if (rpc.value(QStringLiteral("jsonrpc")).toString() != QStringLiteral("2.0") || rpcMethod.isEmpty() || (!paramsValue.isUndefined() && !paramsValue.isObject())) {
        response = errorObject(hasId ? id : QJsonValue(), -32600, QStringLiteral("Invalid Request"));
    } else if (!hasId) {
        // JSON-RPC notifications never invoke a tool handler and have no JSON body.
        sendResponse(socket, 202, QByteArray());
        finishRequest(socket);
        return;
    } else if (rpcMethod == QStringLiteral("notifications/initialized")) {
        response = errorObject(id, -32600, QStringLiteral("Notification must not have an id"));
    } else if (rpcMethod == QStringLiteral("initialize")) {
        QString protocol = params.value(QStringLiteral("protocolVersion")).toString();
        if (protocol != QStringLiteral("2024-11-05") && protocol != QStringLiteral("2025-03-26") && protocol != QStringLiteral("2025-06-18"))
            protocol = QStringLiteral("2025-03-26");
        QJsonObject result;
        result.insert(QStringLiteral("protocolVersion"), protocol);
        QJsonObject capabilities;
        QJsonObject toolCapability;
        toolCapability.insert(QStringLiteral("listChanged"), false);
        capabilities.insert(QStringLiteral("tools"), toolCapability);
        result.insert(QStringLiteral("capabilities"), capabilities);
        QJsonObject serverInfo;
        serverInfo.insert(QStringLiteral("name"), AppInfo::name());
        serverInfo.insert(QStringLiteral("version"), AppInfo::versionString());
        result.insert(QStringLiteral("serverInfo"), serverInfo);
        response = resultObject(id, result);
    } else if (rpcMethod == QStringLiteral("ping")) {
        response = resultObject(id, QJsonObject());
    } else if (rpcMethod == QStringLiteral("tools/list")) {
        QJsonObject result;
        result.insert(QStringLiteral("tools"), tools());
        response = resultObject(id, result);
    } else if (rpcMethod == QStringLiteral("tools/call")) {
        const QString name = params.value(QStringLiteral("name")).toString();
        const QJsonValue argumentsValue = params.value(QStringLiteral("arguments"));
        if (name.isEmpty() || (!argumentsValue.isUndefined() && !argumentsValue.isObject())) {
            response = errorObject(id, -32602, QStringLiteral("Invalid params"));
        } else if (!m_handler) {
            response = errorObject(id, -32603, QStringLiteral("Handler unavailable"));
        } else {
            const QJsonObject arguments = argumentsValue.isUndefined() ? QJsonObject() : argumentsValue.toObject();
            const QJsonObject callResult = m_handler(name, arguments);
            response = resultObject(id, callResult);
        }
    } else if (!hasId) {
        finishRequest(socket);
        return;
    } else {
        response = errorObject(id, -32601, QStringLiteral("Method not found"));
    }
    if (hasId || rpcMethod != QStringLiteral("notifications/initialized"))
        sendJson(socket, 200, response);
    finishRequest(socket);
}

void McpServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &body, const QByteArray &extraHeaders)
{
    if (!socket) return;
    QByteArray reason;
    switch (status) {
    case 200: reason = "OK"; break;
    case 202: reason = "Accepted"; break;
    case 204: reason = "No Content"; break;
    case 400: reason = "Bad Request"; break;
    case 403: reason = "Forbidden"; break;
    case 404: reason = "Not Found"; break;
    case 405: reason = "Method Not Allowed"; break;
    case 411: reason = "Length Required"; break;
    case 413: reason = "Payload Too Large"; break;
    case 431: reason = "Request Header Fields Too Large"; break;
    default: reason = "Error"; break;
    }
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + extraHeaders + "\r\n" + body;
    socket->write(response);
}

void McpServer::sendJson(QTcpSocket *socket, int status, const QJsonObject &json)
{
    sendResponse(socket, status, jsonBytes(json));
}

void McpServer::sweepIdleConnections()
{
    const QList<QTcpSocket*> sockets = m_buffers.keys();
    for (QTcpSocket* socket : sockets) {
        if (!socket) continue;
        if (m_processing.value(socket, false)) continue;      // 正在跑工具：绝不打断
        if (!m_buffers.value(socket).isEmpty()) continue;      // 半截请求：交给超时/对端关闭
        auto it = m_lastActivity.find(socket);
        if (it == m_lastActivity.end() || !it->isValid()) continue;
        if (it->elapsed() < IdleTimeoutMs) continue;
        // 走 finishRequest，保证 m_processing/m_closeWhenIdle 状态一致（见 onReadyRead 的注释）。
        socket->disconnectFromHost();
    }
}

void McpServer::removeSocket(QTcpSocket *socket)
{
    m_buffers.remove(socket);
    m_processing.remove(socket);
    m_lastActivity.remove(socket);   // 否则空闲计时表只增不减
}

void McpServer::finishRequest(QTcpSocket *socket)
{
    if (!socket) return;
    // 请求已收尾：此后对端断开可直接 deleteLater。
    if (m_processing.contains(socket))
        m_processing[socket] = false;
    socket->disconnectFromHost();
    if (m_closeWhenIdle.remove(socket))
        socket->deleteLater();
}

bool McpServer::isAllowedHost(const QByteArray &hostHeader)
{
    QByteArray host = hostHeader.trimmed().toLower();
    if (host.startsWith('[')) {
        const int end = host.indexOf(']');
        host = end >= 0 ? host.mid(1, end - 1) : host;
        return host == "::1";
    }
    const int colon = host.lastIndexOf(':');
    if (colon > 0 && host.indexOf(':') == colon)
        host = host.left(colon);
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

bool McpServer::isAllowedOrigin(const QByteArray &originHeader)
{
    if (originHeader.trimmed().isEmpty()) return true;
    QUrl origin(QString::fromLatin1(originHeader.trimmed()));
    if (!origin.isValid()) return false;
    const QString host = origin.host().toLower();
    return host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1");
}

QJsonObject McpServer::errorObject(const QJsonValue &id, int code, const QString &message, const QJsonValue &data)
{
    QJsonObject error;
    error.insert(QStringLiteral("code"), code);
    error.insert(QStringLiteral("message"), message);
    if (!data.isUndefined()) error.insert(QStringLiteral("data"), data);
    QJsonObject result;
    result.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("error"), error);
    return result;
}

QJsonObject McpServer::resultObject(const QJsonValue &id, const QJsonObject &result)
{
    QJsonObject response;
    response.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    response.insert(QStringLiteral("id"), id);
    response.insert(QStringLiteral("result"), result);
    return response;
}

QByteArray McpServer::jsonBytes(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
