#ifndef REGIONMODEL_H
#define REGIONMODEL_H

#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QSize>
#include <QString>
#include <QVector>
#include <array>

namespace Regions {
// 金色/银色判定、丝印阈值、敷铜层较深阈值专用偏移：
// ForceAllOffset(-1000) / FullOpenOffset：该区域强制全部触发，不受全局阈值变化影响。
// ForceNoneOffset(+1000) / NoMetalOffset：该区域强制全部不触发，不受全局阈值变化影响。
constexpr int ForceAllOffset = -1000;
constexpr int ForceNoneOffset = 1000;
constexpr int FullOpenOffset = ForceAllOffset;
constexpr int NoMetalOffset = ForceNoneOffset;
constexpr int NoMetalThreshold = 360;
constexpr int SilkDisableThreshold = 256;
constexpr int CopperDisableThreshold = 256;
enum Parameter { Gold, Silk, Trans, Copper, BareMin, BareMax, BareSimilarity, EdgeMin, EdgeMax, Speck, ParameterCount };
enum class Tool { Select, Rectangle, Lasso, Brush, Wand, SmartLasso };
enum class Operation { New, Add, Subtract };
struct Parameters {
    std::array<int, ParameterCount> values;
    Parameters() : values{{45, 180, 120, 150, 20, 65, 80, 50, 200, 0}} {}
    int& operator[](int key) { return values.at(key); }
    int operator[](int key) const { return values.at(key); }
    bool operator==(const Parameters& other) const { return values == other.values; }
};
// 网孔灰度丝印：把区域内的灰度用带孔洞的丝印网格表示，孔洞大小随亮度变化。
struct Mesh {
    bool enabled = false;
    int shape = 0;        // 0=圆形孔洞，1=方形孔洞，2=不规则圆点，3=不规则方块
    int arrangement = 1;  // 0=自适应灰度，1=网格排列（默认），2=交错排列，3=散乱排列
    int pitch = 8;        // 网孔间距（像素）
    int angle = 0;        // 排列旋转角度（度）
    int jitter = 0;       // 抖动灰度：带正负的曝光补偿（-100..100，正=更实）
    int grayMin = 0;      // 网点灰度窗口下限（%）：更暗的像素不进入网点处理
    int grayMax = 100;    // 网点灰度窗口上限（%）
    int polarity = 0;     // 0=越亮越实心，1=反转（点与背景互换）
    int variation = 0;    // 斑点起伏（0..100）：有的地方大斑点、有的地方小斑点
    bool excludeMesh = false; // 独立于全局继承：勾选后本区域彻底关闭网点渲染
    Mesh resolvedAgainst(const Mesh& global) const {
        if (excludeMesh) {
            Mesh off;
            off.enabled = false;
            off.excludeMesh = true;
            return off;
        }
        return enabled ? *this : global;
    }
    bool operator==(const Mesh& other) const {
        return enabled == other.enabled && excludeMesh == other.excludeMesh && shape == other.shape &&
            arrangement == other.arrangement && polarity == other.polarity && variation == other.variation &&
            pitch == other.pitch && angle == other.angle && jitter == other.jitter &&
            grayMin == other.grayMin && grayMax == other.grayMax;
    }
};

struct Span {
    int y = 0, begin = 0, end = 0;
    Span() = default;
    Span(int row, int first, int last) : y(row), begin(first), end(last) {}
    bool operator==(const Span& other) const { return y == other.y && begin == other.begin && end == other.end; }
};
// 边缘操作（描边/边缘增强/金属勾线/曲线边缘）的区域级覆盖。
// overrideGlobal=false 表示该区域沿用全局边缘设置。
struct Edge {
    bool overrideGlobal = false;
    bool enabled = false;
    int mode = 0;             // 0=描边，1=边缘增强
    bool useMetal = false;    // 使用金属勾线
    int width = 1;            // 金属勾线线宽（像素）
    bool exposeMetal = true;  // 裸露金属勾线
    int smoothRadius = 0;     // 曲线边缘半径（像素，0=关闭）
    bool excludeStroke = false; // 独立于参数继承，只关闭此区域的描边/增强
    Edge resolvedAgainst(const Edge& global) const {
        Edge result = overrideGlobal ? *this : global;
        if (excludeStroke) result.enabled = false;
        return result;
    }
    bool operator==(const Edge& other) const {
        return overrideGlobal == other.overrideGlobal && enabled == other.enabled && mode == other.mode &&
            useMetal == other.useMetal && width == other.width && exposeMetal == other.exposeMetal &&
            smoothRadius == other.smoothRadius && excludeStroke == other.excludeStroke;
    }
};
struct Region {
    quint32 id = 0;
    QString name;
    QVector<Span> spans;
    Parameters offsets;
    Mesh mesh;
    Edge edge;
    bool autoCreated = false; // true=自动分区生成，false=手动创建
    Region() { offsets.values.fill(0); }
    bool operator==(const Region& other) const {
        return id == other.id && name == other.name && spans == other.spans && offsets == other.offsets &&
            mesh == other.mesh && edge == other.edge && autoCreated == other.autoCreated;
    }
};
struct Snapshot {
    QVector<Region> items;
    quint32 selected = 0;
    Parameters globals;
    bool operator==(const Snapshot& other) const {
        return items == other.items && selected == other.selected && globals == other.globals;
    }
};
struct RenderContext {
    QVector<quint32> owners;
    QMap<quint32, Parameters> parameters;
    QMap<quint32, Mesh> meshes;
    QMap<quint32, Edge> edges;
    quint64 revision = 0;
};
int minimum(int parameter);
int maximum(int parameter);
QString key(int parameter);
QString title(int parameter);
Parameters effective(const Parameters& globals, const Region& region);
QVector<Span> unite(const QVector<Span>& a, const QVector<Span>& b);
QVector<Span> subtract(const QVector<Span>& a, const QVector<Span>& b);

class Model {
public:
    QSize size;
    QVector<Region> items;
    quint32 selected = 0;
    quint64 revision = 1;
    quint64 maskRevision = 1;
    const Region* current() const;
    Region* current();
    quint32 nextId() const;
    Snapshot snapshot(const Parameters& globals) const;
    bool record(const Snapshot& before, const Parameters& globals, bool geometry = false);
    bool restoreHistory(bool redo, Parameters& globals);
    void clear(const QSize& newSize);
    void clearHistory();
    int undoCount() const { return m_undo.size(); }
    int redoCount() const { return m_redo.size(); }
    const QVector<quint32>& owners(const QSize& target);
    void invalidateMasks();
    bool hasOffsets() const;
    bool hasMesh() const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonValue& value, const QSize& size, QVector<Region>& result, QString* error = nullptr);

private:
    QVector<Snapshot> m_undo, m_redo;
    QVector<quint32> m_originalOwners, m_previewOwners;
    QSize m_previewSize;
};
}
#endif
