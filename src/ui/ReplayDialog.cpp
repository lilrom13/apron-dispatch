#include "ReplayDialog.h"
#include "FlightWeatherMapWidget.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/PostFlight.h"
#include "services/TrackExport.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QTimeZone>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

namespace {
constexpr int kFrameMs = 50;
}

// Altitude (filled) and ground speed (line) over the time of the flight. A click goes to that time.
class AltitudeStrip : public QWidget {
public:
    AltitudeStrip(const QList<TrackPoint>& track, std::function<void(qint64)> chosen, QWidget* parent)
        : QWidget(parent), m_track(track), m_chosen(std::move(chosen)) {
        setFixedHeight(130);
        for (const TrackPoint& p : m_track) {
            m_topFt = std::max(m_topFt, p.altitudeMslFt);
            m_topKts = std::max(m_topKts, p.groundSpeedKts);
        }
    }
    void setTime(qint64 epochSec) {
        m_now = epochSec;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), paper(Qt::white));
        const QRectF plot = area();
        QPainterPath altitude(QPointF(x(m_track.first().epochSec), plot.bottom())), speed;
        for (qsizetype i = 0; i < m_track.size(); ++i) {
            const TrackPoint& t = m_track[i];
            altitude.lineTo(x(t.epochSec), plot.bottom() - plot.height() * std::max(0.0, t.altitudeMslFt) / m_topFt);
            const QPointF s(x(t.epochSec), plot.bottom() - plot.height() * t.groundSpeedKts / m_topKts);
            i == 0 ? speed.moveTo(s) : speed.lineTo(s);
        }
        altitude.lineTo(x(m_track.last().epochSec), plot.bottom());
        p.fillPath(altitude, QColor(10, 36, 106, 60));
        p.setPen(QPen(ink(QColor("#b45309")), 1.5));
        p.drawPath(speed);

        p.setPen(ink(QColor("#0a246a")));
        p.drawText(QRectF(4, plot.top() - 4, 62, 16), Qt::AlignLeft, QString("%1 ft").arg(qRound(m_topFt)));
        p.setPen(ink(QColor("#b45309")));
        p.drawText(QRectF(4, plot.top() + 13, 62, 16), Qt::AlignLeft, QString("%1 kt").arg(qRound(m_topKts)));
        p.setPen(ink(QColor("#444444")));
        const auto clock = [](qint64 s) { return QDateTime::fromSecsSinceEpoch(s, QTimeZone::utc()).toString("HH:mm") + "Z"; };
        p.drawText(QRectF(plot.left(), plot.bottom() + 2, 60, 16), Qt::AlignLeft, clock(m_track.first().epochSec));
        p.drawText(QRectF(plot.right() - 60, plot.bottom() + 2, 60, 16), Qt::AlignRight, clock(m_track.last().epochSec));
        p.setPen(QPen(ink(QColor("#a80000")), 1.5));
        p.drawLine(QPointF(x(m_now), plot.top()), QPointF(x(m_now), plot.bottom()));
    }
    void mousePressEvent(QMouseEvent* e) override { choose(e->position().x()); }
    void mouseMoveEvent(QMouseEvent* e) override { choose(e->position().x()); }

private:
    QRectF area() const { return QRectF(rect()).adjusted(66, 8, -8, -20); }
    qint64 duration() const { return std::max<qint64>(1, m_track.last().epochSec - m_track.first().epochSec); }
    double x(qint64 epochSec) const {
        return area().left() + area().width() * static_cast<double>(epochSec - m_track.first().epochSec) / static_cast<double>(duration());
    }
    void choose(double px) {
        const double part = std::clamp((px - area().left()) / area().width(), 0.0, 1.0);
        m_chosen(m_track.first().epochSec + static_cast<qint64>(part * static_cast<double>(duration())));
    }

    QList<TrackPoint> m_track;
    std::function<void(qint64)> m_chosen;
    double m_topFt = 1000.0;
    double m_topKts = 100.0;
    qint64 m_now = 0;
};

ReplayDialog::ReplayDialog(DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_track(controller->savedTrack(missionId)) {
    setWindowTitle(tl("Replay Flight"));
    resize(1080, 760);
    auto* root = new QVBoxLayout(this);
    m_values = new QLabel(this);
    m_values->setFont(monoFont(10, true));
    root->addWidget(m_values);
    if (m_track.size() < 2) {
        m_values->setText(tl("This flight has no recorded track."));
        return;
    }

    m_map = new FlightWeatherMapWidget(controller->osmTileProvider(), this);
    if (const auto m = controller->findMission(missionId)) {
        const Aircraft* ac = controller->findAircraft(m->aircraftId);
        m_map->setMissionRoute(m->missionCode, ac ? ac->tailNumber : QString(),
                               buildRouteNodes(&*m, controller->findAirport(m->departureAirportId), controller->findAirport(m->arrivalAirportId)),
                               nullptr, RouteProgress{});
        setWindowTitle(tl("Replay Flight ") + m->missionCode);
        const Airport *dep = controller->findAirport(m->departureAirportId), *arr = controller->findAirport(endAirportId(*m));
        m_name = m->missionCode;
        m_description = tl("%1 to %2, %3%4").arg(dep ? dep->icao : "----", arr ? arr->icao : "----", m->departureDateTimeUtc.left(10), ac ? ", " + ac->tailNumber : "");
    }
    m_map->setReplay(true);
    m_map->setShowForecast(false);
    m_map->setFollowAircraft(false);
    root->addWidget(m_map, 1);

    m_strip = new AltitudeStrip(m_track, [this](qint64 t) { m_time->setValue(static_cast<int>(t - m_track.first().epochSec)); }, this);
    root->addWidget(m_strip);

    auto* bar = new QHBoxLayout();
    m_play = new QPushButton(tl("Play"), this);
    m_play->setCheckable(true);
    m_play->setStyleSheet(themed("font-weight:bold;"));
    m_speed = new QComboBox(this);
    for (int factor : {10, 30, 60, 120, 300}) m_speed->addItem(QString("%1 x").arg(factor), factor);
    m_speed->setCurrentIndex(2);
    m_time = new QSlider(Qt::Horizontal, this);
    m_time->setRange(0, static_cast<int>(std::min<qint64>(m_track.last().epochSec - m_track.first().epochSec, 7 * 86400)));
    auto* save = new QPushButton(tl("Save Track..."), this);
    save->setToolTip(tl("As a KML file for Google Earth, or as a GPX file for map programs"));
    auto* close = new QPushButton(tl("Close"), this);
    bar->addWidget(m_play);
    bar->addWidget(m_speed);
    bar->addWidget(m_time, 1);
    bar->addWidget(save);
    bar->addWidget(close);
    root->addLayout(bar);

    m_timer.setInterval(kFrameMs);
    connect(&m_timer, &QTimer::timeout, this, &ReplayDialog::step);
    connect(m_play, &QPushButton::toggled, this, &ReplayDialog::play);
    connect(m_time, &QSlider::valueChanged, this, [this](int s) { showTime(m_track.first().epochSec + s); });
    connect(save, &QPushButton::clicked, this, &ReplayDialog::saveTrack);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    showTime(m_track.first().epochSec);
    QTimer::singleShot(0, m_map, &FlightWeatherMapWidget::fitToRoute);
}

void ReplayDialog::saveTrack() {
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString kml = "Google Earth (*.kml)", gpx = tl("GPX, for map programs (*.gpx)");
    QString chosen = kml;
    QString path = QFileDialog::getSaveFileName(this, tl("Save Track"), docs + "/Track-" + m_name + ".kml", kml + ";;" + gpx, &chosen);
    if (path.isEmpty()) return;
    if (chosen == gpx && path.endsWith(".kml", Qt::CaseInsensitive)) path = path.chopped(4) + ".gpx"; // the name was made for the other one
    QString error;
    if (!exportTrack(path, m_track, m_name, m_description, &error)) QMessageBox::warning(this, tl("Track Not Saved"), error);
}

void ReplayDialog::showTime(qint64 epochSec) {
    if (m_track.size() < 2) return;
    {
        const QSignalBlocker quiet(m_time);
        m_time->setValue(static_cast<int>(epochSec - m_track.first().epochSec));
    }
    const XPlaneAircraftState state = stateOnTrack(m_track, epochSec);
    const auto end = std::upper_bound(m_track.cbegin(), m_track.cend(), epochSec, [](qint64 t, const TrackPoint& p) { return t < p.epochSec; });
    m_map->setFlightTrack(m_track.first(end - m_track.cbegin()));
    m_map->setAircraftState(state);
    m_strip->setTime(epochSec);
    m_values->setText(tl("%1Z  |  %2 FT  |  %3 KT  |  %4 FPM  |  WIND %5/%6 KT")
                          .arg(QDateTime::fromSecsSinceEpoch(epochSec, QTimeZone::utc()).toString("yyyy-MM-dd HH:mm:ss"))
                          .arg(qRound(state.altitudeMslFt)).arg(qRound(state.groundSpeedKts)).arg(qRound(state.verticalSpeedFpm / 100.0) * 100)
                          .arg(qRound(state.windDirTrueDeg), 3, 10, QChar('0')).arg(qRound(state.windSpeedKts)));
}

void ReplayDialog::play(bool on) {
    m_play->setText(on ? tl("Pause") : tl("Play"));
    if (!on) return m_timer.stop();
    if (m_time->value() >= m_time->maximum()) m_time->setValue(0);
    m_timer.start();
}

void ReplayDialog::step() {
    m_time->setValue(m_time->value() + std::max(1, m_speed->currentData().toInt() * kFrameMs / 1000));
    if (m_time->value() >= m_time->maximum()) m_play->setChecked(false);
}

} // namespace apron
