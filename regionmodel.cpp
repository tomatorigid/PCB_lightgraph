#include "regionmodel.h"
#include "applang.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Regions {
int minimum(int p) { return (p == Gold || p == Silk || p == Copper) ? -1 : 0; }
int maximum(int p) {
    if (p == Speck) return 200;
    if (p == Gold) return NoMetalThreshold;
    if (p == Silk) return SilkDisableThreshold;
    if (p == Copper) return CopperDisableThreshold;
    if (p >= BareMin && p <= BareSimilarity) return 100;
    return 255;
}
QString key(int p) {
    static const char* keys[] = {"goldThresh", "silkThresh", "transThresh", "copperDepth", "bareGrayMin", "bareGrayMax", "bareSim", "edgeMin", "edgeMax", "speckArea"};
    return QString::fromLatin1(keys[p]);
}
QString title(int p) {
    struct Pair { const char* zh; const char* en; };
    static const Pair names[] = {
        {"金色/银色判定", "Gold / Silver Threshold"},
        {"丝印阈值", "Silkscreen Threshold"},
        {"基材透光阈值", "Bottom Light Threshold"},
        {"敷铜层较深阈值", "Copper Depth Threshold"},
        {"灰度下限A (%)", "Gray Min A (%)"},
        {"灰度上限B (%)", "Gray Max B (%)"},
        {"颜色相似度C (%)", "Color Similarity C (%)"},
        {"强边缘阈值/边缘下限阈值", "Strong Edge / Min Threshold"},
        {"弱边缘阈值/边缘上限阈值", "Weak Edge / Max Threshold"},
        {"细碎小点面积 (像素)", "Speck Min Area (px)"}
    };
    return AppLang::tr(names[p].zh, names[p].en);
}
Parameters effective(const Parameters& globals, const Region& r) {
    Parameters result;
    for (int p = 0; p < ParameterCount; ++p) {
        // 金属/丝印/敷铜阈值显式拖到 -1（全部触发）或最右端（全部不触发）用专用偏移记录，
        // 普通偏移钳制在正常区间内，避免全局阈值变化把已有偏移的区域误推入特殊模式。
        const bool hasForceModes = (p == Gold || p == Silk || p == Copper);
        const int disableVal = maximum(p);
        const bool forceAll = hasForceModes && (r.offsets[p] == ForceAllOffset
            || (r.offsets[p] == 0 && globals[p] < 0));
        const bool forceNone = hasForceModes && !forceAll && (r.offsets[p] == ForceNoneOffset
            || (r.offsets[p] == 0 && globals[p] >= disableVal));
        const int upper = hasForceModes ? (disableVal - 1) : maximum(p);
        result[p] = forceAll ? -1 : (forceNone ? disableVal : qBound(0, globals[p] + r.offsets[p], upper));
    }
    return result;
}
static bool spanLess(const Span& a, const Span& b) { return a.y != b.y ? a.y < b.y : a.begin < b.begin; }
QVector<Span> unite(const QVector<Span>& a, const QVector<Span>& b) {
    QVector<Span> ordered;
    ordered.reserve(a.size() + b.size());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(ordered), spanLess);
    QVector<Span> result;
    for (const Span& span : ordered) {
        if (!result.isEmpty() && result.last().y == span.y && result.last().end >= span.begin)
            result.last().end = qMax(result.last().end, span.end);
        else result.append(span);
    }
    return result;
}
QVector<Span> subtract(const QVector<Span>& a, const QVector<Span>& b) {
    QVector<Span> result;
    int j = 0;
    for (const Span& s : a) {
        int x = s.begin;
        while (j < b.size() && (b[j].y < s.y || (b[j].y == s.y && b[j].end <= x))) ++j;
        for (int k = j; k < b.size() && b[k].y == s.y && b[k].begin < s.end; ++k) {
            if (b[k].begin > x) result.append(Span(s.y, x, qMin(b[k].begin, s.end)));
            x = qMax(x, b[k].end);
            if (x >= s.end) break;
        }
        if (x < s.end) result.append(Span(s.y, x, s.end));
    }
    return result;
}
const Region* Model::current() const {
    for (const Region& r : items) if (r.id == selected) return &r;
    return nullptr;
}
Region* Model::current() {
    // 可写访问必须触发 QVector 分离，不能通过 const_cast 改坏历史快照。
    for (Region& r : items) if (r.id == selected) return &r;
    return nullptr;
}
quint32 Model::nextId() const {
    QSet<quint32> used;
    for (const Region& r : items) used.insert(r.id);
    for (quint32 id = 1; id != 0; ++id) if (!used.contains(id)) return id;
    return 0;
}
Snapshot Model::snapshot(const Parameters& globals) const { Snapshot s; s.items = items; s.selected = selected; s.globals = globals; return s; }
bool Model::record(const Snapshot& before, const Parameters& globals, bool geometry) {
    if (before == snapshot(globals)) return false;
    m_undo.append(before);
    if (m_undo.size() > 50) m_undo.removeFirst();
    m_redo.clear();
    ++revision;
    if (geometry) invalidateMasks();
    return true;
}
bool Model::restoreHistory(bool redo, Parameters& globals) {
    QVector<Snapshot>& source = redo ? m_redo : m_undo;
    QVector<Snapshot>& destination = redo ? m_undo : m_redo;
    if (source.isEmpty()) return false;
    destination.append(snapshot(globals));
    const Snapshot old = source.takeLast();
    items = old.items; selected = old.selected; globals = old.globals;
    ++revision; invalidateMasks();
    return true;
}
void Model::clearHistory() { m_undo.clear(); m_redo.clear(); }
void Model::clear(const QSize& newSize) { size = newSize; items.clear(); selected = 0; clearHistory(); ++revision; invalidateMasks(); }
void Model::invalidateMasks() { ++maskRevision; m_originalOwners.clear(); m_previewOwners.clear(); m_previewSize = QSize(); }
const QVector<quint32>& Model::owners(const QSize& target) {
    if (target == size && !m_originalOwners.isEmpty()) return m_originalOwners;
    if (target == m_previewSize && !m_previewOwners.isEmpty()) return m_previewOwners;
    if (m_originalOwners.isEmpty() && size.isValid() && !size.isEmpty()) {
        m_originalOwners.fill(0, size.width() * size.height());
        for (const Region& r : items) for (const Span& s : r.spans)
            std::fill(m_originalOwners.begin() + s.y * size.width() + s.begin, m_originalOwners.begin() + s.y * size.width() + s.end, r.id);
    }
    if (target == size) { m_previewOwners.clear(); m_previewSize = QSize(); return m_originalOwners; }
    m_previewSize = target;
    m_previewOwners.fill(0, target.width() * target.height());
    if (size.isEmpty() || target.isEmpty()) return m_previewOwners;
    for (int y = 0; y < target.height(); ++y) {
        const int sy = qMin(size.height() - 1, int((y + 0.5) * size.height() / target.height()));
        for (int x = 0; x < target.width(); ++x) {
            const int sx = qMin(size.width() - 1, int((x + 0.5) * size.width() / target.width()));
            m_previewOwners[y * target.width() + x] = m_originalOwners[sy * size.width() + sx];
        }
    }
    return m_previewOwners;
}
bool Model::hasOffsets() const {
    for (const Region& r : items) for (int p : r.offsets.values) if (p != 0) return true;
    return false;
}
bool Model::hasMesh() const {
    for (const Region& r : items) if (r.mesh.enabled || r.mesh.excludeMesh) return true;
    return false;
}
QJsonObject Model::toJson() const {
    QJsonArray array;
    for (const Region& r : items) {
        QJsonArray spans; QJsonObject offsets;
        for (const Span& s : r.spans) spans.append(QJsonArray{s.y, s.begin, s.end});
        for (int p = 0; p < ParameterCount; ++p) if (r.offsets[p]) offsets[key(p)] = r.offsets[p];
        QJsonObject meshItem;
        meshItem["enabled"] = r.mesh.enabled;
        if (r.mesh.excludeMesh) meshItem["excludeMesh"] = true;
        meshItem["shape"] = r.mesh.shape;
        meshItem["arrangement"] = r.mesh.arrangement;
        meshItem["pitch"] = r.mesh.pitch;
        meshItem["angle"] = r.mesh.angle;
        meshItem["jitter"] = r.mesh.jitter;
        meshItem["grayMin"] = r.mesh.grayMin;
        meshItem["grayMax"] = r.mesh.grayMax;
        meshItem["polarity"] = r.mesh.polarity;
        meshItem["variation"] = r.mesh.variation;
        QJsonObject item; item["id"] = double(r.id); item["name"] = r.name; item["spans"] = spans; item["offsets"] = offsets; item["mesh"] = meshItem; item["auto"] = r.autoCreated;
        if (!(r.edge == Edge{})) {
            QJsonObject edgeItem;
            edgeItem["overrideGlobal"] = r.edge.overrideGlobal;
            edgeItem["enabled"] = r.edge.enabled;
            if (r.edge.excludeStroke) edgeItem["excludeStroke"] = true;
            edgeItem["mode"] = r.edge.mode;
            edgeItem["useMetal"] = r.edge.useMetal;
            edgeItem["width"] = r.edge.width;
            edgeItem["exposeMetal"] = r.edge.exposeMetal;
            edgeItem["smoothRadius"] = r.edge.smoothRadius;
            item["edge"] = edgeItem;
        }
        array.append(item);
    }
    QJsonObject root; root["schemaVersion"] = 1; root["width"] = size.width(); root["height"] = size.height(); root["items"] = array;
    return root;
}
static bool integer(const QJsonValue& value, double lo, double hi) {
    const double number = value.toDouble(std::numeric_limits<double>::quiet_NaN());
    return value.isDouble() && std::isfinite(number) && number >= lo && number <= hi && std::floor(number) == number;
}
bool Model::fromJson(const QJsonValue& value, const QSize& size, QVector<Region>& result, QString* error) {
    auto fail = [error]() { if (error) *error = AppLang::tr("工程区域数据损坏或与图片尺寸不符。", "Region data is corrupted or does not match image dimensions."); return false; };
    QVector<Region> parsed;
    if (value.isUndefined()) { result.clear(); return true; }
    if (!value.isObject() || size.isEmpty() || qint64(size.width()) * size.height() >= 16000000) return fail();
    const QJsonObject root = value.toObject();
    if (!integer(root["schemaVersion"], 1, 1) || !integer(root["width"], size.width(), size.width()) ||
        !integer(root["height"], size.height(), size.height()) || !root["items"].isArray()) return fail();
    QSet<quint32> ids;
    QMap<int, QVector<Span>> rows;
    for (const QJsonValue& v : root["items"].toArray()) {
        if (!v.isObject()) return fail();
        const QJsonObject item = v.toObject();
        if (!integer(item["id"], 1, 4294967295.0) || !item["name"].isString() || item["name"].toString().trimmed().isEmpty() ||
            item["name"].toString().size() > 100 || !item["spans"].isArray() || item["spans"].toArray().isEmpty() || !item["offsets"].isObject()) return fail();
        Region r; r.id = quint32(item["id"].toDouble()); r.name = item["name"].toString();
        if (ids.contains(r.id)) return fail();
        ids.insert(r.id);
        const QJsonObject offsets = item["offsets"].toObject();
        for (auto it = offsets.begin(); it != offsets.end(); ++it) {
            int p = 0; while (p < ParameterCount && key(p) != it.key()) ++p;
            if (p == ParameterCount) return fail();
            const bool hasForceModes = (p == Gold || p == Silk || p == Copper);
            if (hasForceModes && integer(it.value(), ForceAllOffset, ForceAllOffset)) { r.offsets[p] = ForceAllOffset; continue; }
            if (hasForceModes && integer(it.value(), ForceNoneOffset, ForceNoneOffset)) { r.offsets[p] = ForceNoneOffset; continue; }
            if (!integer(it.value(), minimum(p) - maximum(p), maximum(p) - minimum(p))) return fail();
            r.offsets[p] = it.value().toInt();
        }
        Mesh mesh;
        if (item.contains("mesh")) {
            if (!item["mesh"].isObject()) return fail();
            const QJsonObject mo = item["mesh"].toObject();
            if (mo.contains("enabled") && !mo["enabled"].isBool()) return fail();
            if (mo.contains("excludeMesh") && !mo["excludeMesh"].isBool()) return fail();
            const struct { const char* key; int lo, hi; } fields[] = {
                {"shape", 0, 3}, {"arrangement", 0, 3}, {"pitch", 1, 128}, {"angle", 0, 359},
                {"jitter", -100, 100}, {"grayMin", 0, 100}, {"grayMax", 0, 100}, {"polarity", 0, 1}, {"variation", 0, 100}};
            for (const auto& f : fields) if (mo.contains(f.key) && !integer(mo[f.key], f.lo, f.hi)) return fail();
            mesh.enabled = mo.value("enabled").toBool(false);
            mesh.excludeMesh = mo.value("excludeMesh").toBool(false);
            mesh.shape = mo.value("shape").toInt(0);
            mesh.arrangement = mo.value("arrangement").toInt(0);
            mesh.pitch = mo.value("pitch").toInt(8);
            mesh.angle = mo.value("angle").toInt(0);
            mesh.jitter = mo.value("jitter").toInt(0);
            mesh.grayMin = mo.value("grayMin").toInt(0);
            mesh.grayMax = mo.value("grayMax").toInt(100);
            mesh.polarity = mo.value("polarity").toInt(0);
            mesh.variation = mo.value("variation").toInt(0);
        }
        r.mesh = mesh;
        if (item.contains("auto")) {
            if (!item["auto"].isBool()) return fail();
            r.autoCreated = item["auto"].toBool();
        }
        if (item.contains("edge")) {
            if (!item["edge"].isObject()) return fail();
            const QJsonObject eo = item["edge"].toObject();
            Edge edge;
            if (eo.contains("overrideGlobal") && !eo["overrideGlobal"].isBool()) return fail();
            edge.overrideGlobal = eo.value("overrideGlobal").toBool(true);
            if (eo.contains("enabled") && !eo["enabled"].isBool()) return fail();
            if (eo.contains("useMetal") && !eo["useMetal"].isBool()) return fail();
            if (eo.contains("exposeMetal") && !eo["exposeMetal"].isBool()) return fail();
            const struct { const char* key; int lo, hi; } edgeFields[] = {
                {"mode", 0, 1}, {"width", 1, 20}, {"smoothRadius", 0, 12}};
            for (const auto& f : edgeFields)
                if (eo.contains(f.key) && !integer(eo[f.key], f.lo, f.hi)) return fail();
            if (eo.contains("excludeStroke") && !eo["excludeStroke"].isBool()) return fail();
            edge.excludeStroke = eo.value("excludeStroke").toBool(false);
            edge.enabled = eo.value("enabled").toBool(false);
            edge.mode = eo.value("mode").toInt(0);
            edge.useMetal = eo.value("useMetal").toBool(false);
            edge.width = eo.value("width").toInt(1);
            edge.exposeMetal = eo.value("exposeMetal").toBool(true);
            edge.smoothRadius = eo.value("smoothRadius").toInt(0);
            r.edge = edge;
        }
        Span previous(-1, 0, 0);
        for (const QJsonValue& spanValue : item["spans"].toArray()) {
            if (!spanValue.isArray()) return fail();
            const QJsonArray a = spanValue.toArray();
            if (a.size() != 3 || !integer(a[0], 0, size.height() - 1) || !integer(a[1], 0, size.width() - 1) || !integer(a[2], 1, size.width())) return fail();
            const Span s(a[0].toInt(), a[1].toInt(), a[2].toInt());
            if (s.begin >= s.end || s.y < previous.y || (s.y == previous.y && s.begin < previous.end)) return fail();
            r.spans.append(s); rows[s.y].append(s); previous = s;
        }
        parsed.append(r);
    }
    for (auto it = rows.begin(); it != rows.end(); ++it) {
        std::sort(it.value().begin(), it.value().end(), spanLess);
        int end = 0;
        for (const Span& s : it.value()) { if (s.begin < end) return fail(); end = s.end; }
    }
    result = parsed;
    return true;
}
}
