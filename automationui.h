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
};

#endif
