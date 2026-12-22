#ifndef AUTOMATIONUI_H
#define AUTOMATIONUI_H

#include <QObject>
#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QVector>
#include <functional>

class QWidget;
class QAbstractSlider;
class QPropertyAnimation;

// 所有入口在 root 所在线程调用。实例随 root 销毁。
class AutomationUi : public QObject
{
    Q_OBJECT
public:
    explicit AutomationUi(QWidget* root);
    ~AutomationUi() override;

    QJsonObject list(bool includeHidden = true);
    QJsonObject get(QString id);
    QJsonObject act(QJsonObject args);
    bool busy() const;
    // 按自动化 ID 取控件（支持自动生成的 "foo_1" 这类 ID；findChild 按 objectName 找不到它们）。
    QWidget* widgetForId(const QString& id) const;
    // 最近一次被丢弃的排队操作（AUD-13）：accepted/queued 只表示已入队，
    // 真正执行时还会复检权限；被拒时记录在此，供调用方在 app_state 中查看。
    QJsonObject lastRejected() const;
    // 最近一次成功生效的异步操作（AUD-13/R-21）。与 lastRejected 共用单调递增 serial，
    // 调用方比较两者 serial 即可判断哪个更新，不再有“读到更早拒绝”的歧义。
    QJsonObject lastApplied() const;

private:
    void refresh();
    void visit(QObject* object);
    QString ensureId(QObject* object);
    bool belongs(QObject* object) const;
    bool supported(QObject* object) const;
    QObject* actionOwner(QObject* object) const;
    QObject* content(QObject* group) const;
    bool expanded(QObject* group) const;
    bool visible(QObject* object) const;
    bool enabled(QObject* object) const;
    bool modalAllowed(QObject* object) const;
    bool hiddenToggle(QObject* object) const;
    QString permissionError(QObject* object) const;
    QString name(QObject* object) const;
    QJsonObject describe(QObject* object);
    QJsonObject queue(QObject* object, const std::function<void(QObject*)>& operation);
    void recordRejected(QObject* object, const QString& error);
    void recordApplied(QObject* object);
    void stopSlider(QObject* object);
    QJsonObject animateSlider(QAbstractSlider* slider, int value, int durationMs);

    QPointer<QWidget> m_root;
    QHash<QString, QPointer<QObject>> m_objects;
    QHash<QObject*, QPointer<QPropertyAnimation>> m_animations;
    QHash<QString, quint64> m_counters;
    QSet<QString> m_usedIds;
    QSet<QObject*> m_current;
    QVector<QPointer<QObject>> m_order;
    QHash<QObject*, QPointer<QObject>> m_actionOwners;
    int m_queued = 0;
    QJsonObject m_lastRejected;
    QJsonObject m_lastApplied;
    quint64 m_opSerial = 0;
};

#endif
