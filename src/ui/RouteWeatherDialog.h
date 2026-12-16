#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QPushButton;

namespace apron {

class DispatchController;
class RouteProfileWidget;

// The weather along the route of a mission from the side, from X-Plane's forecast files.
class RouteWeatherDialog : public QDialog {
    Q_OBJECT
public:
    RouteWeatherDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

private:
    void refresh();

    DispatchController* m_controller;
    QString m_missionId;
    RouteProfileWidget* m_picture = nullptr;
    QLabel* m_source = nullptr;
    QLabel* m_summary = nullptr;
};

} // namespace apron
