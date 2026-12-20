#include "automationui.h"

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QStatusBar>
#include <QDoubleSpinBox>
#include <QEasingCurve>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QTableView>
#include <QTreeView>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPropertyAnimation>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QColorDialog>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QMetaProperty>
#include <QStandardItemModel>
#include <QVariant>
#include <QWidget>
#include <QWindow>
#include <cmath>
#include <limits>

namespace {
QJsonObject failure(const QString& error)
{
    return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
}

QJsonObject success()
{
    return QJsonObject{{QStringLiteral("ok"), true}};
}

bool integer(const QJsonValue& value, int* result)
{
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number
        || number < std::numeric_limits<int>::min()
        || number > std::numeric_limits<int>::max()) return false;
    *result = static_cast<int>(number);
    return true;
}

QObject* objectProperty(QObject* object, const char* key)
{
    if (!object) return nullptr;
    const QVariant value = object->property(key);
    QObject* result = value.value<QObject*>();
    if (!result) result = value.value<QWidget*>();
    if (!result) result = value.value<QLabel*>();
    return result;
}

QString plainName(QString text)
{
    text.replace(QStringLiteral("&&"), QString(QChar(0x1f)));
    text.remove(QLatin1Char('&'));
    text.replace(QChar(0x1f), QLatin1Char('&'));
    return text.trimmed();
}

QList<QObject*> associatedObjects(QAction* action)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return action->associatedObjects();
#else
    QList<QObject*> objects;
    for (QWidget* widget : action->associatedWidgets()) objects.append(widget);
    return objects;
#endif
}

bool ancestor(QObject* object, QObject* root)
{
    for (QObject* current = object; current; current = current->parent()) {
        if (current == root) return true;
    }
    return false;
}

QLabel* layoutLabel(QLayout* layout, QWidget* widget)
{
    if (!layout) return nullptr;
    if (QFormLayout* form = qobject_cast<QFormLayout*>(layout)) {
        if (QLabel* label = qobject_cast<QLabel*>(form->labelForField(widget))) return label;
    }
    for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem* item = layout->itemAt(i);
        if (item->widget() == widget && i > 0) {
            if (QLabel* label = qobject_cast<QLabel*>(layout->itemAt(i - 1)->widget())) return label;
        }
        if (QLabel* label = layoutLabel(item->layout(), widget)) return label;
    }
    return nullptr;
}

bool sensitiveProperty(const QString& name)
{
    const QString key = name.toLower();
    return key.contains(QStringLiteral("password")) || key.contains(QStringLiteral("passwd"))
        || key.contains(QStringLiteral("secret")) || key.contains(QStringLiteral("credential"));
}

QJsonValue safeJsonValue(const QVariant& value, int depth = 0)
{
    if (!value.isValid() || depth > 8) return QJsonValue(QJsonValue::Null);
    const int type = value.userType();
    if (type == QMetaType::QObjectStar) return QJsonValue(QJsonValue::Null);
    if (type == QMetaType::QVariantMap || type == QMetaType::QVariantHash) {
        QJsonObject object;
        const QVariantMap map = value.toMap();
        for (auto it = map.constBegin(); it != map.constEnd(); ++it)
            if (!sensitiveProperty(it.key())) object.insert(it.key(), safeJsonValue(it.value(), depth + 1));
        return object;
    }
    if (type == QMetaType::QVariantList || type == QMetaType::QStringList) {
        QJsonArray array;
        const QVariantList list = value.toList();
        for (const QVariant& item : list) array.append(safeJsonValue(item, depth + 1));
        return array;
    }
    const QJsonValue json = QJsonValue::fromVariant(value);
    return json.isUndefined() ? QJsonValue(value.toString()) : json;
}

QJsonObject readableProperties(QObject* object)
{
    QJsonObject properties;
    if (!object) return properties;
    const QMetaObject* meta = object->metaObject();
    for (int i = 0; i < meta->propertyCount(); ++i) {
        const QMetaProperty property = meta->property(i);
        if (!property.isReadable()) continue;
        const QString key = QString::fromLatin1(property.name());
        if (sensitiveProperty(key)) continue;
        properties.insert(key, safeJsonValue(property.read(object)));
    }
    const QList<QByteArray> dynamicNames = object->dynamicPropertyNames();
    for (const QByteArray& rawName : dynamicNames) {
        const QString key = QString::fromUtf8(rawName);
        if (!sensitiveProperty(key)) properties.insert(key, safeJsonValue(object->property(rawName.constData())));
    }
    return properties;
}

QJsonObject modelSnapshot(QAbstractItemView* view)
{
    QJsonObject snapshot;
    if (!view || !view->model()) return snapshot;
    QAbstractItemModel* model = view->model();
    constexpr int maxRows = 200;
    constexpr int maxColumns = 40;
    const QModelIndex root = view->rootIndex();
    const int rows = qMin(model->rowCount(root), maxRows);
    const int columns = qMin(model->columnCount(root), maxColumns);
    QJsonArray headers;
    for (int column = 0; column < columns; ++column)
        headers.append(model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString());
    QJsonArray data;
    for (int row = 0; row < rows; ++row) {
        QJsonArray cells;
        for (int column = 0; column < columns; ++column) {
            const QModelIndex index = model->index(row, column, root);
            QJsonObject cell{{QStringLiteral("text"), model->data(index, Qt::DisplayRole).toString()},
                             {QStringLiteral("tooltip"), model->data(index, Qt::ToolTipRole).toString()},
                             {QStringLiteral("enabled"), bool(model->flags(index) & Qt::ItemIsEnabled)},
                             {QStringLiteral("selectable"), bool(model->flags(index) & Qt::ItemIsSelectable)}};
            if (model->flags(index) & Qt::ItemIsUserCheckable)
                cell.insert(QStringLiteral("checked"), model->data(index, Qt::CheckStateRole).toInt() == Qt::Checked);
            cells.append(cell);
        }
        data.append(cells);
    }
    snapshot.insert(QStringLiteral("rowCount"), model->rowCount(root));
    snapshot.insert(QStringLiteral("columnCount"), model->columnCount(root));
    snapshot.insert(QStringLiteral("headers"), headers);
    snapshot.insert(QStringLiteral("rows"), data);
    snapshot.insert(QStringLiteral("truncated"), model->rowCount(root) > maxRows || model->columnCount(root) > maxColumns);
    return snapshot;
}
}

AutomationUi::AutomationUi(QWidget* root) : QObject(root), m_root(root)
{
}

AutomationUi::~AutomationUi()
{
    // 动画被中止时同样发出 sliderReleased，保持业务拖动状态一致。
    const QList<QObject*> sliders = m_animations.keys();
    for (QObject* slider : sliders) stopSlider(slider);
}

bool AutomationUi::supported(QObject* object) const
{
    return object == m_root || qobject_cast<QAbstractButton*>(object)
        || qobject_cast<QAbstractSlider*>(object) || qobject_cast<QComboBox*>(object)
        || qobject_cast<QLineEdit*>(object) || qobject_cast<QTextEdit*>(object)
        || qobject_cast<QPlainTextEdit*>(object) || qobject_cast<QAbstractSpinBox*>(object)
        || qobject_cast<QListWidget*>(object) || qobject_cast<QTabWidget*>(object)
        || qobject_cast<QGroupBox*>(object) || qobject_cast<QStatusBar*>(object)
        || qobject_cast<QMenu*>(object)
        || qobject_cast<QMenuBar*>(object) || qobject_cast<QAction*>(object)
        || qobject_cast<QLabel*>(object) || qobject_cast<QDialog*>(object);
}

bool AutomationUi::belongs(QObject* object) const
{
    if (!object || !m_root) return false;
    if (ancestor(object, m_root)) return true;
    if (QWidget* widget = qobject_cast<QWidget*>(object)) {
        QWidget* top = widget->window();
        if (ancestor(top, m_root)) return true;
        // 原生临时窗口可通过 transientParent 归属到 root。
        QWindow* rootWindow = m_root->window()->windowHandle();
        QWindow* window = top->windowHandle();
        for (QWindow* current = window; current; current = current->transientParent()) {
            if (rootWindow && current == rootWindow) return true;
        }
    }
    if (QAction* action = qobject_cast<QAction*>(object)) {
        for (QObject* associated : associatedObjects(action)) {
            if (qobject_cast<QWidget*>(associated) && belongs(associated)) return true;
        }
    }
    return false;
}

QString AutomationUi::ensureId(QObject* object)
{
    for (auto it = m_objects.constBegin(); it != m_objects.constEnd(); ++it) {
        if (it.value() == object) {
            object->setProperty("automationId", it.key());
            return it.key();
        }
    }
    QString base = object->objectName().trimmed();
    if (base.isEmpty()) base = QString::fromLatin1(object->metaObject()->className());
    QString id = base;
    if (object->objectName().trimmed().isEmpty() || m_usedIds.contains(id)) {
        do {
            id = base + QLatin1Char('_') + QString::number(++m_counters[base]);
        } while (m_usedIds.contains(id));
    }
    m_usedIds.insert(id);
    m_objects.insert(id, object);
    object->setProperty("automationId", id);
    connect(object, &QObject::destroyed, this, [this, id, object]() {
        m_objects.remove(id);
        m_current.remove(object);
        m_actionOwners.remove(object);
        QPointer<QPropertyAnimation> animation = m_animations.take(object);
        if (animation) {
            animation->stop();
            animation->deleteLater();
        }
    });
    return id;
}

void AutomationUi::visit(QObject* object)
{
    if (!object || m_current.contains(object)) return;
    m_current.insert(object);
    if (supported(object)) {
        ensureId(object);
        m_order.append(object);
    }
    // actions 可由其它 QObject 持有，必须从菜单和菜单栏显式枚举。
    if (QWidget* widget = qobject_cast<QWidget*>(object)) {
        for (QAction* action : widget->actions()) {
            if (!m_actionOwners.value(action)) m_actionOwners.insert(action, widget);
            visit(action);
            if (action->menu()) visit(action->menu());
        }
    }
    const QObjectList children = object->children();
    for (QObject* child : children) {
        // AutomationUi 自身及动画无需遍历。
        if (child != this && !qobject_cast<QPropertyAnimation*>(child)) visit(child);
    }
}

void AutomationUi::refresh()
{
    m_current.clear();
    m_order.clear();
    m_actionOwners.clear();
    if (!m_root) return;
    visit(m_root);
    for (QWidget* top : QApplication::topLevelWidgets()) {
        if (belongs(top) && (qobject_cast<QDialog*>(top) || qobject_cast<QMenu*>(top))) visit(top);
    }
}

QObject* AutomationUi::actionOwner(QObject* object) const
{
    if (QObject* owner = m_actionOwners.value(object)) return owner;
    if (QAction* action = qobject_cast<QAction*>(object)) {
        for (QObject* associated : associatedObjects(action)) {
            if (belongs(associated)) return associated;
        }
    }
    return object ? object->parent() : nullptr;
}

QObject* AutomationUi::content(QObject* group) const
{
    return objectProperty(group, "automationContent");
}

bool AutomationUi::expanded(QObject* group) const
{
    QObject* body = content(group);
    if (!body) {
        if (QGroupBox* box = qobject_cast<QGroupBox*>(group)) return !box->isCheckable() || box->isChecked();
        return false;
    }
    const QVariant state = body->property("automationExpanded");
    if (state.isValid()) return state.toBool();
    if (QWidget* widget = qobject_cast<QWidget*>(body)) return !widget->isHidden();
    return true;
}

bool AutomationUi::visible(QObject* object) const
{
    if (QAction* action = qobject_cast<QAction*>(object)) {
        if (!action->isVisible()) return false;
        QObject* owner = actionOwner(action);
        if (QMenu* menu = qobject_cast<QMenu*>(owner)) return menu->isVisible();
        if (QWidget* widget = qobject_cast<QWidget*>(owner)) return widget->isVisible();
        return true;
    }
    if (QWidget* widget = qobject_cast<QWidget*>(object)) return widget->isVisible();
    return false;
}

bool AutomationUi::enabled(QObject* object) const
{
    if (QAction* action = qobject_cast<QAction*>(object)) {
        if (!action->isEnabled()) return false;
        if (QWidget* owner = qobject_cast<QWidget*>(actionOwner(object))) return owner->isEnabled();
        return true;
    }
    if (QWidget* widget = qobject_cast<QWidget*>(object)) return widget->isEnabled();
    return false;
}

bool AutomationUi::modalAllowed(QObject* object) const
{
    QWidget* modal = QApplication::activeModalWidget();
    if (!modal) return true;
    if (ancestor(object, modal)) return true;
    if (QAction* action = qobject_cast<QAction*>(object)) {
        for (QObject* associated : associatedObjects(action)) {
            if (ancestor(associated, modal)) return true;
            if (QWidget* widget = qobject_cast<QWidget*>(associated)) {
                if (ancestor(widget->window(), modal)) return true;
            }
        }
    }
    if (QWidget* widget = qobject_cast<QWidget*>(object)) {
        QWidget* top = widget->window();
        if (ancestor(top, modal)) return true;
        QWindow* modalWindow = modal->windowHandle();
        for (QWindow* window = top->windowHandle(); window; window = window->transientParent()) {
            if (modalWindow && window == modalWindow) return true;
        }
    }
    return false;
}

bool AutomationUi::hiddenToggle(QObject* object) const
{
    QAbstractButton* button = qobject_cast<QAbstractButton*>(object);
    if (!button || !button->isCheckable()) return false;
    for (const QPointer<QObject>& candidate : m_order) {
        QGroupBox* group = qobject_cast<QGroupBox*>(candidate.data());
        if (!group || !content(group)) continue;
        if (objectProperty(group, "automationToggle") == object || ancestor(object, group)) return true;
    }
    return false;
}

QString AutomationUi::permissionError(QObject* object) const
{
    if (!object || !m_current.contains(object)) return QStringLiteral("Object is no longer in the root UI");
    if (!enabled(object)) return QStringLiteral("Control is disabled");
    if (!modalAllowed(object)) return QStringLiteral("Control is outside the active modal dialog");
    if (visible(object)) return QString();
    if (QAction* action = qobject_cast<QAction*>(object)) {
        if (action->isVisible() && qobject_cast<QMenu*>(actionOwner(action))) return QString();
    }
    if (hiddenToggle(object)) return QString();
    return QStringLiteral("Control is hidden");
}

QString AutomationUi::name(QObject* object) const
{
    QString text;
    if (QAbstractButton* button = qobject_cast<QAbstractButton*>(object)) text = button->text();
    else if (QAction* action = qobject_cast<QAction*>(object)) text = action->text();
    else if (QGroupBox* group = qobject_cast<QGroupBox*>(object)) text = group->title();
    else if (QMenu* menu = qobject_cast<QMenu*>(object)) text = menu->title();
    else if (QLabel* label = qobject_cast<QLabel*>(object)) text = label->text();
    else if (QDialog* dialog = qobject_cast<QDialog*>(object)) text = dialog->windowTitle();
    if (!text.trimmed().isEmpty()) return plainName(text);
    QWidget* widget = qobject_cast<QWidget*>(object);
    if (widget && !widget->accessibleName().trimmed().isEmpty()) return widget->accessibleName();
    if (QLineEdit* edit = qobject_cast<QLineEdit*>(object)) text = edit->placeholderText();
    else if (QTextEdit* edit = qobject_cast<QTextEdit*>(object)) text = edit->placeholderText();
    else if (QPlainTextEdit* edit = qobject_cast<QPlainTextEdit*>(object)) text = edit->placeholderText();
    if (!text.trimmed().isEmpty()) return text;
    if (QLabel* label = qobject_cast<QLabel*>(objectProperty(object, "valueLabel"))) return label->text();
    if (widget && widget->parentWidget()) {
        const QList<QLabel*> labels = widget->parentWidget()->findChildren<QLabel*>();
        for (QLabel* label : labels) {
            if (label->buddy() == widget) return plainName(label->text());
        }
        if (QLabel* label = layoutLabel(widget->parentWidget()->layout(), widget)) return plainName(label->text());
    }
    return object->objectName();
}

QJsonObject AutomationUi::describe(QObject* object)
{
    QJsonObject result{{QStringLiteral("id"), ensureId(object)},
                       {QStringLiteral("name"), name(object)},
                       {QStringLiteral("className"), QString::fromLatin1(object->metaObject()->className())},
                       {QStringLiteral("enabled"), enabled(object)},
                       {QStringLiteral("visible"), visible(object)}};
    if (QWidget* widget = qobject_cast<QWidget*>(object)) {
        result.insert(QStringLiteral("windowTitle"), widget->windowTitle());
        result.insert(QStringLiteral("toolTip"), widget->toolTip());
        result.insert(QStringLiteral("statusTip"), widget->statusTip());
        result.insert(QStringLiteral("whatsThis"), widget->whatsThis());
        result.insert(QStringLiteral("accessibleName"), widget->accessibleName());
        result.insert(QStringLiteral("accessibleDescription"), widget->accessibleDescription());
        result.insert(QStringLiteral("geometry"), QJsonObject{{QStringLiteral("x"), widget->geometry().x()}, {QStringLiteral("y"), widget->geometry().y()}, {QStringLiteral("width"), widget->width()}, {QStringLiteral("height"), widget->height()}});
        result.insert(QStringLiteral("screenVisible"), widget->isVisible() && !widget->isMinimized() && widget->window()->isVisible());
    }
    if (QStatusBar* status = qobject_cast<QStatusBar*>(object)) {
        result.insert(QStringLiteral("message"), status->currentMessage());
    }
    if (QMenu* menu = qobject_cast<QMenu*>(object)) {
        result.insert(QStringLiteral("open"), menu->isVisible());
    }
    if (QAction* action = qobject_cast<QAction*>(object)) {
        result.insert(QStringLiteral("shortcut"), action->shortcut().toString());
        result.insert(QStringLiteral("separator"), action->isSeparator());
        result.insert(QStringLiteral("menuRole"), int(action->menuRole()));
        result.insert(QStringLiteral("toolTip"), action->toolTip());
        result.insert(QStringLiteral("statusTip"), action->statusTip());
        result.insert(QStringLiteral("whatsThis"), action->whatsThis());
        result.insert(QStringLiteral("checkable"), action->isCheckable());
    }
    QObject* parent = qobject_cast<QAction*>(object) ? actionOwner(object) : object->parent();
    while (parent && (!supported(parent) || !m_current.contains(parent))) parent = parent->parent();
    result.insert(QStringLiteral("parentId"), parent ? ensureId(parent) : QString());
    QJsonArray actions;
    if (QAbstractButton* button = qobject_cast<QAbstractButton*>(object)) {
        actions.append(QStringLiteral("click"));
        result.insert(QStringLiteral("text"), button->text());
        if (button->isCheckable()) {
            actions.append(QStringLiteral("set"));
            result.insert(QStringLiteral("checked"), button->isChecked());
            result.insert(QStringLiteral("value"), button->isChecked());
        }
    } else if (QAction* action = qobject_cast<QAction*>(object)) {
        if (!action->isSeparator()) actions.append(QStringLiteral("click"));
        result.insert(QStringLiteral("text"), action->text());
        if (action->isCheckable()) {
            actions.append(QStringLiteral("set"));
            result.insert(QStringLiteral("checked"), action->isChecked());
            result.insert(QStringLiteral("value"), action->isChecked());
        }
        if (action->menu()) actions.append(QStringLiteral("open"));
    } else if (QAbstractSlider* slider = qobject_cast<QAbstractSlider*>(object)) {
        actions.append(QStringLiteral("set"));
        result.insert(QStringLiteral("value"), slider->value());
        result.insert(QStringLiteral("range"), QJsonObject{{QStringLiteral("min"), slider->minimum()},
                      {QStringLiteral("max"), slider->maximum()}, {QStringLiteral("step"), slider->singleStep()}});
        result.insert(QStringLiteral("animating"), bool(m_animations.value(slider)));
        if (QLabel* label = qobject_cast<QLabel*>(objectProperty(slider, "valueLabel"))) result.insert(QStringLiteral("text"), label->text());
    } else if (QComboBox* combo = qobject_cast<QComboBox*>(object)) {
        actions.append(QStringLiteral("set"));
        actions.append(QStringLiteral("select"));
        QJsonArray options;
        for (int i = 0; i < combo->count(); ++i) options.append(combo->itemText(i));
        result.insert(QStringLiteral("options"), options);
        result.insert(QStringLiteral("value"), combo->currentIndex());
        result.insert(QStringLiteral("text"), combo->currentText());
    } else if (QAbstractSpinBox* spin = qobject_cast<QAbstractSpinBox*>(object)) {
        if (!spin->isReadOnly() && (qobject_cast<QSpinBox*>(spin) || qobject_cast<QDoubleSpinBox*>(spin))) actions.append(QStringLiteral("set"));
        if (QSpinBox* box = qobject_cast<QSpinBox*>(spin)) {
            result.insert(QStringLiteral("value"), box->value());
            result.insert(QStringLiteral("range"), QJsonObject{{QStringLiteral("min"), box->minimum()}, {QStringLiteral("max"), box->maximum()}, {QStringLiteral("step"), box->singleStep()}});
        } else if (QDoubleSpinBox* box = qobject_cast<QDoubleSpinBox*>(spin)) {
            result.insert(QStringLiteral("value"), box->value());
            result.insert(QStringLiteral("range"), QJsonObject{{QStringLiteral("min"), box->minimum()}, {QStringLiteral("max"), box->maximum()}, {QStringLiteral("step"), box->singleStep()}});
            result.insert(QStringLiteral("decimals"), box->decimals());
        }
        result.insert(QStringLiteral("text"), spin->text());
    } else if (QLineEdit* edit = qobject_cast<QLineEdit*>(object)) {
        if (!edit->isReadOnly()) actions.append(QStringLiteral("set"));
        result.insert(QStringLiteral("value"), edit->text());
        result.insert(QStringLiteral("text"), edit->text());
    } else if (QTextEdit* edit = qobject_cast<QTextEdit*>(object)) {
        if (!edit->isReadOnly()) actions.append(QStringLiteral("set"));
        result.insert(QStringLiteral("value"), edit->toPlainText());
        result.insert(QStringLiteral("text"), edit->toPlainText());
    } else if (QPlainTextEdit* edit = qobject_cast<QPlainTextEdit*>(object)) {
        if (!edit->isReadOnly()) actions.append(QStringLiteral("set"));
        result.insert(QStringLiteral("value"), edit->toPlainText());
        result.insert(QStringLiteral("text"), edit->toPlainText());
    } else if (QListWidget* list = qobject_cast<QListWidget*>(object)) {
        if (list->selectionMode() != QAbstractItemView::NoSelection) {
            actions.append(QStringLiteral("set"));
            actions.append(QStringLiteral("select"));
        }
        QJsonArray options;
        QJsonArray selected;
        for (int row = 0; row < list->count(); ++row) {
            options.append(list->item(row)->text());
            if (list->item(row)->isSelected()) selected.append(row);
        }
        const bool multiple = list->selectionMode() == QAbstractItemView::MultiSelection
            || list->selectionMode() == QAbstractItemView::ExtendedSelection
            || list->selectionMode() == QAbstractItemView::ContiguousSelection;
        result.insert(QStringLiteral("multiSelection"), multiple);
        result.insert(QStringLiteral("options"), options);
        result.insert(QStringLiteral("selectedRows"), selected);
        result.insert(QStringLiteral("value"), multiple ? QJsonValue(selected) : QJsonValue(selected.isEmpty() ? -1 : selected.at(0).toInt()));
    } else if (QTabWidget* tab = qobject_cast<QTabWidget*>(object)) {
        actions.append(QStringLiteral("set"));
        actions.append(QStringLiteral("select"));
        QJsonArray options;
        for (int i = 0; i < tab->count(); ++i) options.append(tab->tabText(i));
        result.insert(QStringLiteral("options"), options);
        result.insert(QStringLiteral("value"), tab->currentIndex());
    } else if (QGroupBox* group = qobject_cast<QGroupBox*>(object)) {
        result.insert(QStringLiteral("text"), group->title());
        if (content(group)) {
            actions.append(QStringLiteral("expand"));
            actions.append(QStringLiteral("collapse"));
            result.insert(QStringLiteral("expanded"), expanded(group));
        }
        if (group->isCheckable()) {
            actions.append(QStringLiteral("set"));
            result.insert(QStringLiteral("checked"), group->isChecked());
            result.insert(QStringLiteral("value"), group->isChecked());
        }
    } else if (QLabel* label = qobject_cast<QLabel*>(object)) {
        result.insert(QStringLiteral("text"), label->text());
        result.insert(QStringLiteral("value"), label->text());
    }
    if (qobject_cast<QMenu*>(object)) {
        actions.append(QStringLiteral("open"));
        actions.append(QStringLiteral("close"));
    } else if (object != m_root && qobject_cast<QDialog*>(object)) {
        actions.append(QStringLiteral("close"));
    }
    result.insert(QStringLiteral("actions"), actions);
    result.insert(QStringLiteral("modalAllowed"), modalAllowed(object));
    return result;
}

QJsonObject AutomationUi::list(bool includeHidden)
{
    if (!m_root) return failure(QStringLiteral("Root widget was destroyed"));
    refresh();
    QJsonArray items;
    for (const QPointer<QObject>& object : m_order) {
        if (object && (includeHidden || visible(object))) items.append(describe(object));
    }
    QJsonObject result = success();
    result.insert(QStringLiteral("items"), items);
    result.insert(QStringLiteral("busy"), busy());
    return result;
}

QJsonObject AutomationUi::get(QString id)
{
    refresh();
    QObject* object = m_objects.value(id);
    if (!object || !m_current.contains(object)) return failure(QStringLiteral("Unknown control id"));
    QJsonObject result = describe(object);
    // 单控件查询额外提供完整 Qt 可读属性，覆盖 GUI 自身能读取的全部状态。
    result.insert(QStringLiteral("properties"), readableProperties(object));
    if (QAbstractItemView* view = qobject_cast<QAbstractItemView*>(object))
        result.insert(QStringLiteral("model"), modelSnapshot(view));
    result.insert(QStringLiteral("ok"), true);
    return result;
}

bool AutomationUi::busy() const
{
    if (m_queued > 0) return true;
    for (auto it = m_animations.constBegin(); it != m_animations.constEnd(); ++it) {
        if (it.value() && it.value()->state() == QAbstractAnimation::Running) return true;
    }
    if (!m_root) return false;
    const QList<QPropertyAnimation*> animations = m_root->findChildren<QPropertyAnimation*>();
    for (QPropertyAnimation* animation : animations) {
        if (animation->state() == QAbstractAnimation::Running) return true;
    }
    for (const QPointer<QObject>& object : m_order) {
        if (!object) continue;
        QObject* body = content(object);
        if (body && (body->property("automationBusy").toBool() || body->property("automationAnimating").toBool())) return true;
    }
    return false;
}

QJsonObject AutomationUi::queue(QObject* object, const std::function<void(QObject*)>& operation)
{
    const QPointer<QObject> guard(object);
    ++m_queued;
    QTimer::singleShot(0, this, [this, guard, operation]() {
        --m_queued;
        refresh();
        if (guard && permissionError(guard).isEmpty()) {
            operation(guard);
            recordApplied(guard);
        } else {
            recordRejected(guard, guard ? permissionError(guard) : QStringLiteral("Control was destroyed"));
        }
    });
    QJsonObject result = success();
    result.insert(QStringLiteral("id"), ensureId(object));
    result.insert(QStringLiteral("accepted"), true);
    result.insert(QStringLiteral("queued"), true);
    // accepted/queued 只代表已入队，不代表已生效；实际应用在下一轮事件循环发生。
    result.insert(QStringLiteral("applied"), QStringLiteral("pending"));
    return result;
}

QJsonObject AutomationUi::lastRejected() const
{
    return m_lastRejected;
}

void AutomationUi::recordRejected(QObject* object, const QString& error)
{
    // 入队后被禁用/隐藏/销毁的操作会被丢弃，记录下来以便调用方通过 app_state 发现。
    QJsonObject rej;
    rej.insert(QStringLiteral("id"), object ? ensureId(object) : QString());
    rej.insert(QStringLiteral("error"), error);
    rej.insert(QStringLiteral("serial"), double(++m_opSerial));
    m_lastRejected = rej;
}

void AutomationUi::recordApplied(QObject* object)
{
    QJsonObject done;
    done.insert(QStringLiteral("id"), object ? ensureId(object) : QString());
    done.insert(QStringLiteral("serial"), double(++m_opSerial));
    m_lastApplied = done;
}

QJsonObject AutomationUi::lastApplied() const
{
    return m_lastApplied;
}

QWidget* AutomationUi::widgetForId(const QString& id) const
{
    return qobject_cast<QWidget*>(m_objects.value(id));
}

void AutomationUi::stopSlider(QObject* object)
{
    const QPointer<QObject> guard(object);
    QPointer<QPropertyAnimation> animation = m_animations.take(object);
    if (!animation) return;
    animation->stop();
    if (animation) animation->deleteLater();
    if (QAbstractSlider* slider = qobject_cast<QAbstractSlider*>(guard.data())) slider->setSliderDown(false);
}

QJsonObject AutomationUi::animateSlider(QAbstractSlider* slider, int value, int durationMs)
{
    const QPointer<QAbstractSlider> guard(slider);
    stopSlider(slider);
    if (!guard) return failure(QStringLiteral("Slider was destroyed"));
    QPropertyAnimation* animation = new QPropertyAnimation(slider, "value", this);
    m_animations.insert(slider, animation);
    animation->setDuration(durationMs);
    animation->setEasingCurve(QEasingCurve::InOutCubic);
    animation->setStartValue(slider->value());
    animation->setEndValue(value);
    const QPointer<QPropertyAnimation> animationGuard(animation);
    connect(animation, &QPropertyAnimation::finished, this, [this, guard, animationGuard]() {
        if (!guard) return;
        if (m_animations.value(guard) != animationGuard) return;
        m_animations.remove(guard);
        guard->setSliderDown(false);
        if (animationGuard) animationGuard->deleteLater();
    });
    const QString id = ensureId(slider);
    slider->setSliderDown(true);
    if (guard && animationGuard && m_animations.value(guard) == animationGuard) animation->start();
    if (guard) recordApplied(guard);
    QJsonObject result = success();
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("accepted"), true);
    result.insert(QStringLiteral("targetValue"), value);
    result.insert(QStringLiteral("animating"), true);
    result.insert(QStringLiteral("applied"), QStringLiteral("pending"));
    return result;
}

QJsonObject AutomationUi::act(QJsonObject args)
{
    if (!args.value(QStringLiteral("id")).isString() || !args.value(QStringLiteral("action")).isString())
        return failure(QStringLiteral("id and action must be strings"));
    refresh();
    QObject* object = m_objects.value(args.value(QStringLiteral("id")).toString());
    const QString action = args.value(QStringLiteral("action")).toString();
    if (!object || !m_current.contains(object)) return failure(QStringLiteral("Unknown control id"));
    // 未打开的菜单仍可通过 open 展示，close 可以幂等地关闭隐藏对话框。
    QString error = permissionError(object);
    const bool windowOperation = (action == QStringLiteral("open") && qobject_cast<QMenu*>(object))
        || (action == QStringLiteral("close") && (qobject_cast<QMenu*>(object) || qobject_cast<QDialog*>(object)));
    if (windowOperation && enabled(object) && modalAllowed(object)) error.clear();
    if (!error.isEmpty()) return failure(error);

    if (action == QStringLiteral("click")) {
        if (qobject_cast<QAbstractButton*>(object)) {
            return queue(object, [](QObject* target) { qobject_cast<QAbstractButton*>(target)->animateClick(); });
        }
        if (QAction* menuAction = qobject_cast<QAction*>(object)) {
            if (menuAction->isSeparator()) return failure(QStringLiteral("Separators cannot be triggered"));
            return queue(object, [](QObject* target) { qobject_cast<QAction*>(target)->trigger(); });
        }
        return failure(QStringLiteral("Control does not support click"));
    }
    if (action == QStringLiteral("open")) {
        QMenu* menu = qobject_cast<QMenu*>(object);
        if (QAction* menuAction = qobject_cast<QAction*>(object)) menu = menuAction->menu();
        if (!menu) return failure(QStringLiteral("Only menus support open"));
        // popup 必须排队，且不能因菜单尚隐藏而被执行前复查拒绝。
        QPointer<QMenu> guard(menu);
        QPointer<QObject> source(object);
        ++m_queued;
        QTimer::singleShot(0, this, [this, guard, source]() {
            --m_queued;
            refresh();
            if (!guard || !source || !m_current.contains(source) || !enabled(source) || !modalAllowed(source)) {
                recordRejected(source, !source ? QStringLiteral("Control was destroyed")
                                               : (!m_current.contains(source) ? QStringLiteral("Object is no longer in the root UI")
                                                                              : (!enabled(source) ? QStringLiteral("Control is disabled")
                                                                                                  : QStringLiteral("Control is outside the active modal dialog"))));
                return;
            }
            QWidget* owner = qobject_cast<QWidget*>(actionOwner(guard));
            if (!owner) owner = guard->parentWidget();
            if (!owner) owner = m_root;
            if (!owner) return;
            const QPoint position = owner->mapToGlobal(QPoint(0, owner->height()));
            guard->popup(position);
            recordApplied(source);
        });
        QJsonObject result = success();
        result.insert(QStringLiteral("id"), ensureId(object));
        result.insert(QStringLiteral("accepted"), true);
        result.insert(QStringLiteral("queued"), true);
        result.insert(QStringLiteral("applied"), QStringLiteral("pending"));
        return result;
    }
    if (action == QStringLiteral("close")) {
        if (object == m_root || (!qobject_cast<QDialog*>(object) && !qobject_cast<QMenu*>(object)))
            return failure(QStringLiteral("Only child dialogs and menus can be closed"));
        QPointer<QWidget> guard(qobject_cast<QWidget*>(object));
        ++m_queued;
        QTimer::singleShot(0, this, [this, guard]() {
            --m_queued;
            refresh();
            if (guard && m_current.contains(guard) && enabled(guard) && modalAllowed(guard)) {
                guard->close();
                recordApplied(guard);
            } else {
                recordRejected(guard, !guard ? QStringLiteral("Control was destroyed")
                                             : (!m_current.contains(guard) ? QStringLiteral("Object is no longer in the root UI")
                                                                           : (!enabled(guard) ? QStringLiteral("Control is disabled")
                                                                                              : QStringLiteral("Control is outside the active modal dialog"))));
            }
        });
        QJsonObject result = success();
        result.insert(QStringLiteral("accepted"), true);
        result.insert(QStringLiteral("queued"), true);
        result.insert(QStringLiteral("applied"), QStringLiteral("pending"));
        return result;
    }
    if (action == QStringLiteral("expand") || action == QStringLiteral("collapse")) {
        if (!qobject_cast<QGroupBox*>(object) || !content(object)) return failure(QStringLiteral("Control is not a collapsible group"));
        const bool expand = action == QStringLiteral("expand");
        QObject* toggle = objectProperty(object, "automationToggle");
        if (toggle) {
            QAbstractButton* button = qobject_cast<QAbstractButton*>(toggle);
            if (!button || !button->isCheckable()) return failure(QStringLiteral("automationToggle must be a checkable button"));
            if (!enabled(button) || !modalAllowed(button)) return failure(QStringLiteral("Group toggle is disabled or outside the active modal dialog"));
            QPointer<QAbstractButton> guard(button);
            QJsonObject result = queue(object, [guard, expand](QObject*) { if (guard) guard->setChecked(expand); });
            result.insert(QStringLiteral("targetValue"), expand);
            result.insert(QStringLiteral("animating"), true);
            return result;
        }
        // 无 automationToggle 的分组：同样排队并在执行前复查权限；被丢弃时记录到 lastRejected。
        QPointer<QObject> guard(object);
        QPointer<QWidget> root = m_root;
        ++m_queued;
        QTimer::singleShot(0, this, [this, guard, root, expand]() {
            --m_queued;
            refresh();
            if (!guard || !root || !m_current.contains(guard) || !enabled(guard) || !modalAllowed(guard)) {
                recordRejected(guard, !guard ? QStringLiteral("Control was destroyed")
                                             : (!root ? QStringLiteral("Root was destroyed")
                                                      : (!m_current.contains(guard) ? QStringLiteral("Object is no longer in the root UI")
                                                                                    : (!enabled(guard) ? QStringLiteral("Control is disabled")
                                                                                                       : QStringLiteral("Control is outside the active modal dialog")))));
                return;
            }
            if (!QMetaObject::invokeMethod(root, "automationSetExpanded", Qt::DirectConnection,
                                           Q_ARG(QObject*, guard.data()), Q_ARG(bool, expand))) {
                recordRejected(guard, QStringLiteral("Root has no invokable automationSetExpanded(QObject*, bool)"));
            } else {
                recordApplied(guard);
            }
        });
        QJsonObject result = success();
        result.insert(QStringLiteral("accepted"), true);
        result.insert(QStringLiteral("queued"), true);
        result.insert(QStringLiteral("applied"), QStringLiteral("pending"));
        result.insert(QStringLiteral("targetValue"), expand);
        result.insert(QStringLiteral("animating"), true);
        return result;
    }
    if (action != QStringLiteral("set") && action != QStringLiteral("select")) return failure(QStringLiteral("Unsupported action"));
    const QJsonValue value = args.value(QStringLiteral("value"));
    if (value.isUndefined() || value.isNull()) return failure(QStringLiteral("value is required"));
    if (action == QStringLiteral("select") && !qobject_cast<QComboBox*>(object)
        && !qobject_cast<QListWidget*>(object) && !qobject_cast<QTabWidget*>(object))
        return failure(QStringLiteral("Control does not support select"));

    if (QAbstractSlider* slider = qobject_cast<QAbstractSlider*>(object)) {
        int target = 0;
        if (!integer(value, &target)) return failure(QStringLiteral("Slider value must be an integer"));
        if (target < slider->minimum() || target > slider->maximum()) return failure(QStringLiteral("Slider value is out of range"));
        int durationMs = 240;
        if (args.contains(QStringLiteral("durationMs"))
            && (!integer(args.value(QStringLiteral("durationMs")), &durationMs) || durationMs < 0 || durationMs > 5000))
            return failure(QStringLiteral("durationMs must be an integer from 0 to 5000"));
        return animateSlider(slider, target, durationMs);
    }
    std::function<void(QObject*)> setter;
    if (QComboBox* combo = qobject_cast<QComboBox*>(object)) {
        int index = -1;
        if (value.isString()) index = combo->findText(value.toString(), Qt::MatchExactly | Qt::MatchCaseSensitive);
        else if (!integer(value, &index)) return failure(QStringLiteral("Combo value must be an integer index or exact text"));
        if (index < 0 || index >= combo->count()) return failure(QStringLiteral("Combo option does not exist"));
        if (!(combo->model()->flags(combo->model()->index(index, combo->modelColumn(), combo->rootModelIndex())) & Qt::ItemIsEnabled))
            return failure(QStringLiteral("Combo option is disabled"));
        setter = [index](QObject* target) { qobject_cast<QComboBox*>(target)->setCurrentIndex(index); };
    } else if (QSpinBox* spin = qobject_cast<QSpinBox*>(object)) {
        int target = 0;
        if (spin->isReadOnly()) return failure(QStringLiteral("Spin box is read-only"));
        if (!integer(value, &target)) return failure(QStringLiteral("Spin value must be an integer"));
        if (target < spin->minimum() || target > spin->maximum()) return failure(QStringLiteral("Spin value is out of range"));
        setter = [target](QObject* control) { qobject_cast<QSpinBox*>(control)->setValue(target); };
    } else if (QDoubleSpinBox* spin = qobject_cast<QDoubleSpinBox*>(object)) {
        if (spin->isReadOnly()) return failure(QStringLiteral("Spin box is read-only"));
        if (!value.isDouble() || !std::isfinite(value.toDouble())) return failure(QStringLiteral("Spin value must be a finite number"));
        const double target = value.toDouble();
        if (target < spin->minimum() || target > spin->maximum()) return failure(QStringLiteral("Spin value is out of range"));
        const double rounded = QString::number(target, 'f', spin->decimals()).toDouble();
        if (std::abs(rounded - target) > std::numeric_limits<double>::epsilon() * qMax(1.0, std::abs(target)) * 4)
            return failure(QStringLiteral("Spin value exceeds the supported decimal precision"));
        setter = [target](QObject* control) { qobject_cast<QDoubleSpinBox*>(control)->setValue(target); };
    } else if (QLineEdit* edit = qobject_cast<QLineEdit*>(object)) {
        if (edit->isReadOnly()) return failure(QStringLiteral("Text control is read-only"));
        if (!value.isString()) return failure(QStringLiteral("Text value must be a string"));
        const QString text = value.toString();
        if (text.size() > edit->maxLength()) return failure(QStringLiteral("Text exceeds maxLength"));
        if (!edit->inputMask().isEmpty()) {
            QLineEdit probe;
            probe.setInputMask(edit->inputMask());
            probe.setText(text);
            if (probe.text() != text || !probe.hasAcceptableInput())
                return failure(QStringLiteral("Text is rejected by the input mask"));
        }
        if (edit->validator()) {
            QString checked = text;
            int position = checked.size();
            if (edit->validator()->validate(checked, position) != QValidator::Acceptable || checked != text)
                return failure(QStringLiteral("Text is rejected by the validator"));
        }
        setter = [text](QObject* control) { qobject_cast<QLineEdit*>(control)->setText(text); };
    } else if (QTextEdit* edit = qobject_cast<QTextEdit*>(object)) {
        if (edit->isReadOnly()) return failure(QStringLiteral("Text control is read-only"));
        if (!value.isString()) return failure(QStringLiteral("Text value must be a string"));
        setter = [value](QObject* control) { qobject_cast<QTextEdit*>(control)->setPlainText(value.toString()); };
    } else if (QPlainTextEdit* edit = qobject_cast<QPlainTextEdit*>(object)) {
        if (edit->isReadOnly()) return failure(QStringLiteral("Text control is read-only"));
        if (!value.isString()) return failure(QStringLiteral("Text value must be a string"));
        setter = [value](QObject* control) { qobject_cast<QPlainTextEdit*>(control)->setPlainText(value.toString()); };
    } else if (QTabWidget* tab = qobject_cast<QTabWidget*>(object)) {
        int index = 0;
        if (!integer(value, &index)) return failure(QStringLiteral("Tab value must be an integer index"));
        if (index < 0 || index >= tab->count()) return failure(QStringLiteral("Tab index is out of range"));
        if (!tab->isTabEnabled(index)) return failure(QStringLiteral("Tab is disabled"));
        setter = [index](QObject* control) { qobject_cast<QTabWidget*>(control)->setCurrentIndex(index); };
    } else if (QListWidget* list = qobject_cast<QListWidget*>(object)) {
        if (list->selectionMode() == QAbstractItemView::NoSelection) return failure(QStringLiteral("List selection is disabled"));
        QJsonArray rows;
        if (value.isArray()) rows = value.toArray();
        else {
            int row = 0;
            if (!integer(value, &row)) return failure(QStringLiteral("List value must be an integer row or array of rows"));
            rows.append(row);
        }
        if (list->selectionMode() == QAbstractItemView::SingleSelection && rows.size() > 1)
            return failure(QStringLiteral("List only supports single selection"));
        QSet<int> seen;
        QVector<int> selected;
        for (const QJsonValue& entry : rows) {
            int row = 0;
            if (!integer(entry, &row)) return failure(QStringLiteral("List rows must be integers"));
            if (row < 0 || row >= list->count()) return failure(QStringLiteral("List row is out of range"));
            if (seen.contains(row)) return failure(QStringLiteral("List rows must be unique"));
            const Qt::ItemFlags flags = list->item(row)->flags();
            if (!(flags & Qt::ItemIsEnabled) || !(flags & Qt::ItemIsSelectable)) return failure(QStringLiteral("List row is disabled or not selectable"));
            seen.insert(row);
            selected.append(row);
        }
        if (list->selectionMode() == QAbstractItemView::ContiguousSelection && !selected.isEmpty()) {
            int minimum = selected.first();
            int maximum = minimum;
            for (int row : selected) { minimum = qMin(minimum, row); maximum = qMax(maximum, row); }
            if (maximum - minimum + 1 != selected.size()) return failure(QStringLiteral("List requires contiguous selection"));
        }
        setter = [selected](QObject* control) {
            QPointer<QListWidget> guard(qobject_cast<QListWidget*>(control));
            guard->clearSelection();
            for (int row : selected) {
                if (!guard || row >= guard->count()) return;
                guard->item(row)->setSelected(true);
            }
            if (guard && !selected.isEmpty()) guard->setCurrentRow(selected.first(), QItemSelectionModel::NoUpdate);
        };
    } else if (QAbstractButton* button = qobject_cast<QAbstractButton*>(object)) {
        if (!button->isCheckable() || !value.isBool()) return failure(QStringLiteral("Checkable button value must be a boolean"));
        setter = [value](QObject* control) { qobject_cast<QAbstractButton*>(control)->setChecked(value.toBool()); };
    } else if (QAction* targetAction = qobject_cast<QAction*>(object)) {
        if (!targetAction->isCheckable() || !value.isBool()) return failure(QStringLiteral("Checkable action value must be a boolean"));
        setter = [value](QObject* control) { qobject_cast<QAction*>(control)->setChecked(value.toBool()); };
    } else if (QGroupBox* group = qobject_cast<QGroupBox*>(object)) {
        if (!group->isCheckable() || !value.isBool()) return failure(QStringLiteral("Checkable group value must be a boolean"));
        setter = [value](QObject* control) { qobject_cast<QGroupBox*>(control)->setChecked(value.toBool()); };
    } else return failure(QStringLiteral("Control does not support set"));

    // set 同样排队，toggled/currentIndexChanged 等信号可能打开模态对话框。
    QJsonObject result = queue(object, setter);
    result.insert(QStringLiteral("targetValue"), value);
    result.insert(QStringLiteral("animating"), false);
    return result;
}
