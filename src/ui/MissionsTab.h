#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;

namespace apron {

class DispatchController;
class MissionActions;
class MissionFilterProxyModel;
class RecordTable;
class RefreshWhenShown;

class MissionsTab : public QWidget {
    Q_OBJECT
public:
    explicit MissionsTab(DispatchController* controller, QWidget* parent = nullptr);

    MissionActions* actions() const { return m_actions; }

private:
    DispatchController* m_controller = nullptr;
    MissionFilterProxyModel* m_proxy = nullptr;

    QLineEdit* m_search = nullptr;
    QComboBox* m_statusFilter = nullptr;
    QCheckBox* m_payloadOnly = nullptr;
    RecordTable* m_table = nullptr;
    MissionActions* m_actions = nullptr;
    RefreshWhenShown* m_refresh = nullptr;
};

} // namespace apron
