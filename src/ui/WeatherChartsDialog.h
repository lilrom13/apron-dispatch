#pragma once

#include "app/RouteProfilePainter.h"
#include "app/WeatherChartPainter.h"
#include "domain/SignificantWeather.h"
#include "domain/WeatherLayers.h"

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QPagedPaintDevice;
class QPushButton;
class QTabWidget;

namespace apron {

class DispatchController;
class VerticalProfileWidget;
class RouteChartWidget;
class SignificantWeatherWidget;
class WindTempWidget;

// mission weather chart pack from X-Plane's GRIB2 forecast files:
// Route Chart, Significant Weather (SIGWX), Upper Air Wind & Temp (UAD), and Vertical Profile.
class WeatherChartsDialog : public QDialog {
    Q_OBJECT
public:
    WeatherChartsDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

    bool exportPdf(const QString& path) const; // every chart on a page of its own

private:
    void refresh();
    void refreshWindTemp();
    void triggerPrint();
    void triggerExportPdf();
    bool drawChartPack(QPagedPaintDevice& printer) const;

    DispatchController* m_controller = nullptr;
    QString m_missionId;
    QString m_missionCode;
    QString m_routeLabel;
    int m_cruiseAltitudeFt = 0;

    QLabel* m_source = nullptr;
    QTabWidget* m_tabs = nullptr;

    RouteChartWidget* m_routeWidget = nullptr;

    SignificantWeatherWidget* m_sigwxWidget = nullptr;
    QLabel* m_sigwxSummary = nullptr;

    QComboBox* m_levelCombo = nullptr;
    WindTempWidget* m_windWidget = nullptr;
    QLabel* m_windSummary = nullptr;

    QCheckBox* m_chkProfileWx = nullptr;
    VerticalProfileWidget* m_profileWidget = nullptr;
    QLabel* m_profileSummary = nullptr;

    QPushButton* m_btnPrint = nullptr;
    QPushButton* m_btnPdf = nullptr;

    // Cached chart inputs for printing/PDF export
    WeatherChartView m_chartView;
    SignificantWeather m_sigwx;
    WeatherFieldPtr m_windField;
    WeatherFieldPtr m_tempField;
    int m_selectedWindLevel = 0;
    int m_cruiseWindLevel = -1; // the level m_selectedWindLevel was set to for the cruise level
    RouteCrossSection m_section;
    RouteProfileView m_profileView;
};

} // namespace apron
