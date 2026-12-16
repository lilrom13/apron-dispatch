#include "RouteWeatherDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/RouteProfilePainter.h"

#include <QDialogButtonBox>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QToolTip>
#include <QVBoxLayout>

namespace apron {

class RouteProfileWidget : public QWidget {
public:
    explicit RouteProfileWidget(QWidget* parent) : QWidget(parent) {
        setMinimumSize(640, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void show(const RouteCrossSection& section, const RouteProfileView& view) {
        m_section = section;
        m_view = view;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintRouteProfile(p, rect(), m_section, m_view);
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        QToolTip::showText(help->globalPos(), describeRouteProfile(help->pos(), rect(), m_section), this);
        return true;
    }

private:
    RouteCrossSection m_section;
    RouteProfileView m_view;
};

RouteWeatherDialog::RouteWeatherDialog(DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_missionId(missionId) {
    setWindowTitle("Weather Along the Route");
    resize(1080, 560);
    auto* root = new QVBoxLayout(this);
    m_source = new QLabel(this);
    m_source->setFont(monoFont(10, true));
    root->addWidget(m_source);
    m_picture = new RouteProfileWidget(this);
    root->addWidget(m_picture, 1);
    m_summary = new QLabel(this);
    m_summary->setFont(monoFont(10));
    m_summary->setWordWrap(true);
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(m_summary);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
    connect(m_controller, &DispatchController::weatherUpdated, this, &RouteWeatherDialog::refresh);
    refresh();
}

void RouteWeatherDialog::refresh() {
    const auto mission = m_controller->findMission(m_missionId);
    if (!mission) return;
    const MissionMetrics metrics = m_controller->computeMetrics(*mission);
    const RouteCrossSection section = m_controller->routeCrossSection(*mission);
    const RouteProfileView view = m_controller->routeProfileView(*mission, metrics);
    m_picture->show(section, view);

    const QString route = QString("%1: %2 -> %3").arg(mission->missionCode, view.departure, view.arrival);
    if (!section.isValid()) {
        m_source->setText(route);
        m_summary->setText("X-Plane has no forecast files for this time. They are there when X-Plane has used its real weather within the last hours.");
        return;
    }
    m_source->setText(QString("%1  |  X-PLANE FORECAST FOR %2Z  |  CRUISE %3")
                          .arg(route, section.validUtc.toUTC().toString("yyyy-MM-dd HH:mm"), formatLevel(view.cruiseAltitudeFt)));
    const RouteForecast forecast = summarizeRoute(section, routeKeyOf(*mission));
    QStringList lines{routeWindText(forecast, view.cruiseAltitudeFt)};
    const QList<RouteHazard> hazards = hazardsAlong(forecast, metrics.path);
    for (const RouteHazard& h : hazards) lines << hazardText(h);
    if (hazards.isEmpty()) lines << "No storms or turbulence on the way.";
    if (!metrics.cruiseWind) lines << "Use Fetch Weather to count this wind in the flight time and the fuel.";
    m_summary->setText(lines.join("\n"));
}

} // namespace apron
