#pragma once

#include "domain/FlightTracking.h"

#include <QDialog>
#include <QTimer>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

namespace apron {

class AltitudeStrip;
class DispatchController;
class FlightWeatherMapWidget;

// Plays the recorded track of a finished flight on the map, above its altitude and speed over time.
class ReplayDialog : public QDialog {
    Q_OBJECT
public:
    ReplayDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

    void showTime(qint64 epochSec);

private:
    void play(bool on);
    void step();
    void saveTrack();

    QList<TrackPoint> m_track;
    QString m_name;        // of the flight, for a file
    QString m_description;
    FlightWeatherMapWidget* m_map = nullptr;
    AltitudeStrip* m_strip = nullptr;
    QSlider* m_time = nullptr;
    QComboBox* m_speed = nullptr;
    QPushButton* m_play = nullptr;
    QLabel* m_values = nullptr;
    QTimer m_timer;
};

} // namespace apron
