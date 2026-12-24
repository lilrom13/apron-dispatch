#include "WeatherLayerPicker.h"
#include "FlightWeatherMapWidget.h"
#include "app/DispatchController.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <algorithm>

namespace apron {

WeatherLayerPicker::WeatherLayerPicker(const DispatchController* controller, FlightWeatherMapWidget* map, QWidget* parent)
    : QWidget(parent), m_controller(controller), m_map(map) {
    m_layers = new QComboBox(this);
    m_layers->setToolTip(tl("Weather for the whole world from X-Plane's real weather forecast files"));
    for (const WeatherLayerInfo& info : weatherLayers()) m_layers->addItem(info.name, static_cast<int>(info.layer));
    m_layers->addItem(tl("Off", "layer"));
    m_levels = new QComboBox(this);
    m_levels->setToolTip(tl("Cloud layer or altitude"));
    m_levels->setMinimumWidth(84);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    row->addWidget(new QLabel(tl("Weather:"), this));
    row->addWidget(m_layers);
    row->addWidget(m_levels);

    fillLevels();
    connect(m_layers, &QComboBox::currentIndexChanged, this, [this]() {
        fillLevels();
        showOnMap();
        emit layerChanged();
    });
    connect(m_levels, &QComboBox::currentIndexChanged, this, &WeatherLayerPicker::showOnMap);
}

std::optional<WeatherLayer> WeatherLayerPicker::layer() const {
    const QVariant data = m_layers->currentData();
    return data.isValid() ? std::optional(static_cast<WeatherLayer>(data.toInt())) : std::nullopt;
}

void WeatherLayerPicker::fillLevels() {
    const QSignalBlocker quiet(m_levels);
    m_levels->clear();
    if (const auto chosen = layer()) {
        const WeatherLayerInfo& info = weatherLayerInfo(*chosen);
        m_levels->addItems(info.levels);
        if (!info.levels.isEmpty()) m_levels->setCurrentIndex(info.defaultLevel);
    }
    m_levels->setEnabled(m_levels->count() > 0);
}

void WeatherLayerPicker::showOnMap() {
    const auto chosen = layer();
    m_map->setShowForecast(chosen.has_value());
    if (!chosen) return;
    const int level = std::max(0, m_levels->currentIndex());
    const bool isField = !weatherLayerInfo(*chosen).continuesRadar();
    m_map->setWeatherLayer(*chosen, level, isField ? m_controller->xplaneWeatherField(*chosen, level, m_at) : WeatherFieldPtr{});
}

} // namespace apron
