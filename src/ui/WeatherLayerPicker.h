#pragma once

#include "domain/WeatherLayers.h"

#include <QDateTime>
#include <QWidget>
#include <optional>

class QComboBox;

namespace apron {

class DispatchController;
class FlightWeatherMapWidget;

// Chooses what a map shows from X-Plane's forecast files: the weather layer, and its altitude or cloud
// layer where there is a choice.
class WeatherLayerPicker : public QWidget {
    Q_OBJECT
public:
    WeatherLayerPicker(const DispatchController* controller, FlightWeatherMapWidget* map, QWidget* parent = nullptr);

    std::optional<WeatherLayer> layer() const; // none: "Off"
    void showOnMap();                          // again, when there are newer files
    void setTime(const QDateTime& at) { m_at = at; } // of the forecast; none: now

signals:
    void layerChanged();

private:
    void fillLevels();

    const DispatchController* m_controller = nullptr;
    FlightWeatherMapWidget* m_map = nullptr;
    QComboBox* m_layers = nullptr;
    QComboBox* m_levels = nullptr;
    QDateTime m_at;
};

} // namespace apron
