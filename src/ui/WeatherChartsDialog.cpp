#include "WeatherChartsDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolTip>
#include <QVBoxLayout>

namespace apron {

namespace {

// As the list of levels names it ("FL390", "2,000 ft"), so that the chart and the list agree. 0 for the surface.
int altitudeForWindLevel(int level) {
    QString name = weatherLayerInfo(WeatherLayer::Wind).levels.value(level);
    if (name.startsWith("FL")) return name.mid(2).toInt() * 100;
    return name.remove(',').section(' ', 0, 0).toInt();
}

QString formatSignificantAreaSummary(const SignificantArea& a) {
    const QStringList lbl = significantAreaLabel(a);
    const QString tag = a.onRoute ? tl("[ON ROUTE] ") : "";
    return tag + lbl.join("  ");
}

} // namespace

class RouteChartWidget : public QWidget {
public:
    explicit RouteChartWidget(QWidget* parent) : QWidget(parent) {
        setMinimumSize(640, 360);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void showChart(const WeatherChartView& view) {
        m_view = view;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintRouteChart(p, rect(), m_view);
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        const QString tip = describeRouteChart(help->pos(), rect(), m_view);
        if (!tip.isEmpty()) QToolTip::showText(help->globalPos(), tip, this);
        else QToolTip::hideText();
        return true;
    }

private:
    WeatherChartView m_view;
};

class SignificantWeatherWidget : public QWidget {
public:
    explicit SignificantWeatherWidget(QWidget* parent) : QWidget(parent) {
        setMinimumSize(640, 360);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void showChart(const SignificantWeather& wx, const WeatherChartView& view) {
        m_wx = wx;
        m_view = view;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintSignificantWeatherChart(p, rect(), m_wx, m_view);
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        const QString tip = describeSignificantWeatherChart(help->pos(), rect(), m_wx, m_view);
        if (!tip.isEmpty()) QToolTip::showText(help->globalPos(), tip, this);
        else QToolTip::hideText();
        return true;
    }

private:
    SignificantWeather m_wx;
    WeatherChartView m_view;
};

class WindTempWidget : public QWidget {
public:
    explicit WindTempWidget(QWidget* parent) : QWidget(parent) {
        setMinimumSize(640, 360);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void showChart(const WeatherFieldPtr& wind, const WeatherFieldPtr& temp, int altitudeFt, const WeatherChartView& view) {
        m_wind = wind;
        m_temp = temp;
        m_altitudeFt = altitudeFt;
        m_view = view;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintWindTempChart(p, rect(), m_wind.data(), m_temp.data(), m_altitudeFt, m_view);
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        const QString tip = describeWindTempChart(help->pos(), rect(), m_wind.data(), m_temp.data(), m_altitudeFt, m_view);
        if (!tip.isEmpty()) QToolTip::showText(help->globalPos(), tip, this);
        else QToolTip::hideText();
        return true;
    }

private:
    WeatherFieldPtr m_wind;
    WeatherFieldPtr m_temp;
    int m_altitudeFt = 0;
    WeatherChartView m_view;
};

class VerticalProfileWidget : public QWidget {
public:
    explicit VerticalProfileWidget(QWidget* parent) : QWidget(parent) {
        setMinimumSize(640, 360);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void showProfile(const RouteCrossSection& section, const RouteProfileView& profile, const WeatherChartView& view, bool showWx) {
        m_section = section;
        m_profile = profile;
        m_view = view;
        m_showWx = showWx;
        update();
    }
    void setShowWeatherOverlay(bool on) {
        m_showWx = on;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintVerticalProfileChart(p, rect(), m_section, m_profile, m_view, m_showWx);
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        const QString tip = describeVerticalProfileChart(help->pos(), rect(), m_section);
        if (!tip.isEmpty()) QToolTip::showText(help->globalPos(), tip, this);
        else QToolTip::hideText();
        return true;
    }

private:
    RouteCrossSection m_section;
    RouteProfileView m_profile;
    WeatherChartView m_view;
    bool m_showWx = true;
};

WeatherChartsDialog::WeatherChartsDialog(DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_missionId(missionId) {
    setWindowTitle(tl("Weather Charts"));
    resize(1120, 720);

    auto* root = new QVBoxLayout(this);
    m_source = new QLabel(this);
    m_source->setFont(monoFont(10, true));
    root->addWidget(m_source);

    m_tabs = new QTabWidget(this);

    // Tab 1: Route Chart
    auto* routePage = new QWidget(this);
    auto* routeLayout = new QVBoxLayout(routePage);
    m_routeWidget = new RouteChartWidget(routePage);
    routeLayout->addWidget(m_routeWidget, 1);
    m_tabs->addTab(routePage, "Route");

    // Tab 2: Significant Weather / SIGWX
    auto* sigwxPage = new QWidget(this);
    auto* sigwxLayout = new QVBoxLayout(sigwxPage);
    m_sigwxWidget = new SignificantWeatherWidget(sigwxPage);
    sigwxLayout->addWidget(m_sigwxWidget, 1);
    m_sigwxSummary = new QLabel(sigwxPage);
    m_sigwxSummary->setFont(monoFont(9.5));
    m_sigwxSummary->setWordWrap(true);
    m_sigwxSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sigwxLayout->addWidget(m_sigwxSummary);
    m_tabs->addTab(sigwxPage, tl("Significant Weather"));

    // Tab 3: Upper Air Wind & Temp / UAD
    auto* windPage = new QWidget(this);
    auto* windLayout = new QVBoxLayout(windPage);
    auto* windBar = new QHBoxLayout();
    windBar->addWidget(new QLabel(tl("Flight level:"), windPage));
    m_levelCombo = new QComboBox(windPage);
    const QStringList levels = weatherLayerInfo(WeatherLayer::Wind).levels;
    for (int i = 0; i < levels.size(); ++i) m_levelCombo->addItem(levels[i], i);
    windBar->addWidget(m_levelCombo);
    windBar->addStretch(1);
    windLayout->addLayout(windBar);
    m_windWidget = new WindTempWidget(windPage);
    windLayout->addWidget(m_windWidget, 1);
    m_windSummary = new QLabel(windPage);
    m_windSummary->setFont(monoFont(9.5));
    m_windSummary->setWordWrap(true);
    m_windSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    windLayout->addWidget(m_windSummary);
    m_tabs->addTab(windPage, tl("Wind && Temperature"));

    // Tab 4: Vertical Profile
    auto* profilePage = new QWidget(this);
    auto* profileLayout = new QVBoxLayout(profilePage);
    auto* profBar = new QHBoxLayout();
    m_chkProfileWx = new QCheckBox(tl("Overlay clouds, storms and turbulence"), profilePage);
    m_chkProfileWx->setChecked(true);
    profBar->addWidget(m_chkProfileWx);
    profBar->addStretch(1);
    profileLayout->addLayout(profBar);
    m_profileWidget = new VerticalProfileWidget(profilePage);
    profileLayout->addWidget(m_profileWidget, 1);
    m_profileSummary = new QLabel(profilePage);
    m_profileSummary->setFont(monoFont(9.5));
    m_profileSummary->setWordWrap(true);
    m_profileSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    profileLayout->addWidget(m_profileSummary);
    m_tabs->addTab(profilePage, tl("Vertical Profile"));

    // Open on SIGWX by default (the main briefing weather chart)
    m_tabs->setCurrentIndex(1);
    root->addWidget(m_tabs, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_btnPrint = buttons->addButton(tl("Print..."), QDialogButtonBox::ActionRole);
    m_btnPdf = buttons->addButton(tl("Export PDF..."), QDialogButtonBox::ActionRole);
    connect(m_btnPrint, &QPushButton::clicked, this, &WeatherChartsDialog::triggerPrint);
    connect(m_btnPdf, &QPushButton::clicked, this, &WeatherChartsDialog::triggerExportPdf);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_levelCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) {
            m_selectedWindLevel = m_levelCombo->itemData(idx).toInt();
            refreshWindTemp();
        }
    });
    connect(m_chkProfileWx, &QCheckBox::toggled, m_profileWidget, &VerticalProfileWidget::setShowWeatherOverlay);
    connect(m_controller, &DispatchController::weatherUpdated, this, &WeatherChartsDialog::refresh);

    refresh();
}

void WeatherChartsDialog::refresh() {
    const auto mission = m_controller->findMission(m_missionId);
    if (!mission) return;

    const MissionMetrics metrics = m_controller->computeMetrics(*mission);
    m_missionCode = mission->missionCode;
    m_cruiseAltitudeFt = metrics.cruiseAltitudeFt;

    m_section = m_controller->routeCrossSection(*mission);
    m_profileView = m_controller->routeProfileView(*mission, metrics);
    m_chartView = m_controller->weatherChartView(*mission, metrics, 1.55);
    m_sigwx = m_controller->significantWeather(*mission, m_chartView.area, m_cruiseAltitudeFt);

    m_routeLabel = QString("%1: %2 -> %3").arg(mission->missionCode, m_profileView.departure, m_profileView.arrival);
    const QDateTime validUtc = m_section.validUtc.isValid() ? m_section.validUtc : m_chartView.validUtc;
    const bool hasAnyForecast = m_section.isValid() || m_sigwx.hasForecast();
    if (!hasAnyForecast) {
        m_source->setText(m_routeLabel + tl("  |  NO X-PLANE FORECAST FOR THIS TIME"));
    } else {
        m_source->setText(tl("%1  |  X-PLANE FORECAST FOR %2Z  |  CRUISE %3")
                              .arg(m_routeLabel, validUtc.toUTC().toString("yyyy-MM-dd HH:mm"), formatLevel(m_cruiseAltitudeFt)));
    }

    // 1. Route tab
    m_routeWidget->showChart(m_chartView);

    // 2. SIGWX tab
    m_sigwxWidget->showChart(m_sigwx, m_chartView);
    if (!m_sigwx.hasForecast()) {
        m_sigwxSummary->setText(tl("X-Plane has no forecast files for this time. They appear when X-Plane has used its real weather within the last hours."));
    } else {
        QStringList lines;
        int onRouteCount = 0;
        for (const SignificantArea& a : m_sigwx.areas) {
            if (!a.onRoute) continue;
            ++onRouteCount;
            if (onRouteCount <= 4) lines << formatSignificantAreaSummary(a);
        }
        if (onRouteCount == 0) {
            lines << tl("No storms, icing or turbulence near the cruise level on the route.");
        } else if (onRouteCount > 4) {
            lines << tl("and %1 more on the route.").arg(onRouteCount - 4);
        }
        if (!m_sigwx.missing.isEmpty()) {
            lines << tl("Missing X-Plane forecast files: ") + m_sigwx.missing.join(", ") + ".";
        }
        lines << tl("Wavy line: storm clouds. Black dashes: turbulence within 2,000 ft of the cruise level. Blue dashes: cloud with icing. "
                 "The numbers stand for top and base in hundreds of feet.");
        m_sigwxSummary->setText(lines.join("\n"));
    }

    // 3. Wind & Temperature (UAD) tab
    const int defaultLevel = m_cruiseAltitudeFt > 0 ? nearestAltitudeLevel(m_cruiseAltitudeFt) : weatherLayerInfo(WeatherLayer::Wind).defaultLevel;
    if (defaultLevel != m_cruiseWindLevel) { // new weather leaves the level that was chosen
        const QSignalBlocker blocker(m_levelCombo);
        m_cruiseWindLevel = m_selectedWindLevel = defaultLevel;
        m_levelCombo->setCurrentIndex(m_levelCombo->findData(defaultLevel));
    }
    refreshWindTemp();

    // 4. Vertical Profile tab
    m_profileWidget->showProfile(m_section, m_profileView, m_chartView, m_chkProfileWx->isChecked());
    if (!m_section.isValid()) {
        m_profileSummary->setText(tl("X-Plane has no forecast files for this time. They are there when X-Plane has used its real weather within the last hours."));
    } else {
        const RouteForecast forecast = summarizeRoute(m_section, routeKeyOf(*mission));
        QStringList lines{routeWindText(forecast, m_profileView.cruiseAltitudeFt)};
        const QList<RouteHazard> hazards = hazardsAlong(forecast, metrics.path);
        for (const RouteHazard& h : hazards) lines << hazardText(h);
        if (hazards.isEmpty()) lines << tl("No storms or turbulence on the way.");
        if (!metrics.cruiseWind) lines << tl("Fetch the weather in the mission form (Weather) to count this wind in the flight time and the fuel.");
        m_profileSummary->setText(lines.join("\n"));
    }

    const bool hasRoute = m_chartView.route.size() >= 2;
    m_btnPrint->setEnabled(hasRoute);
    m_btnPdf->setEnabled(hasRoute);
}

void WeatherChartsDialog::refreshWindTemp() {
    m_windField = m_controller->xplaneWeatherField(WeatherLayer::Wind, m_selectedWindLevel, m_chartView.validUtc);
    m_tempField = m_controller->xplaneWeatherField(WeatherLayer::Temperature, m_selectedWindLevel, m_chartView.validUtc);
    const int altFt = altitudeForWindLevel(m_selectedWindLevel);
    m_windWidget->showChart(m_windField, m_tempField, altFt, m_chartView);

    if (!m_windField && !m_tempField) {
        m_windSummary->setText(tl("No X-Plane wind or temperature files for this level."));
        return;
    }
    const QString lvlName = m_levelCombo->currentText();
    QString line = tl("Wind and temperature at %1.").arg(lvlName);
    if (m_section.isValid() && altFt > 0) {
        if (const auto mission = m_controller->findMission(m_missionId)) {
            const RouteForecast forecast = summarizeRoute(m_section, routeKeyOf(*mission));
            const QString avg = routeWindText(forecast, altFt);
            if (!avg.isEmpty()) line += tl("  Route average: ") + avg;
        }
    }
    m_windSummary->setText(line);
}

void WeatherChartsDialog::triggerPrint() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(QPageLayout::Landscape);
    printer.setPageSize(QPageSize(QPageSize::A4));
    QPrintDialog dlg(&printer, this);
    dlg.setWindowTitle(tl("Print Weather Chart Pack"));
    if (dlg.exec() == QDialog::Accepted) drawChartPack(printer);
}

void WeatherChartsDialog::triggerExportPdf() {
    const QString suggested = QString("%1-weather-charts.pdf").arg(m_missionCode.isEmpty() ? "mission" : m_missionCode);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, tl("Export Weather Charts"), folder + "/" + suggested, tl("PDF Files (*.pdf)"));
    if (path.isEmpty()) return;
    if (!exportPdf(path)) QMessageBox::warning(this, tl("Not Exported"), tl("The file could not be written:\n") + path);
}

bool WeatherChartsDialog::exportPdf(const QString& path) const {
    // Not a QPrinter: that asks Windows about its printers first, which can take most of a minute
    QPdfWriter writer(path);
    writer.setTitle(m_missionCode + tl(" weather charts"));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageOrientation(QPageLayout::Landscape);
    return drawChartPack(writer);
}

bool WeatherChartsDialog::drawChartPack(QPagedPaintDevice& printer) const {
    printer.setPageMargins(QMarginsF(12, 10, 12, 12), QPageLayout::Millimeter);
    QPainter p(&printer);
    if (!p.isActive()) return false;

    const QSizeF pagePx = printer.pageLayout().paintRectPixels(printer.logicalDpiX()).size();
    const QSizeF logical(1040.0, 1040.0 * pagePx.height() / std::max(1.0, pagePx.width()));
    p.scale(pagePx.width() / logical.width(), pagePx.height() / logical.height());

    const QRectF chartRect(0, 0, logical.width(), logical.height() - 22);
    const QRectF footRect(0, logical.height() - 18, logical.width(), 16);

    const QList<int> uadLevels = uadLevelsAroundCruise(m_cruiseAltitudeFt);
    const int totalPages = 3 + uadLevels.size();
    int page = 1;

    auto drawPageFooter = [&](int num) {
        p.save();
        QFont small("Arial");
        small.setPixelSize(11);
        p.setFont(small);
        p.setPen(QColor(60, 60, 60));
        p.drawText(footRect, Qt::AlignCenter, tl("- Not for real world navigation -"));
        p.drawText(footRect, Qt::AlignRight | Qt::AlignVCenter, QString("%1 / %2").arg(num).arg(totalPages));
        p.restore();
    };

    // Page 1: Route Chart
    paintRouteChart(p, chartRect, m_chartView);
    drawPageFooter(page++);

    // Page 2: SIGWX Chart
    printer.newPage();
    paintSignificantWeatherChart(p, chartRect, m_sigwx, m_chartView);
    drawPageFooter(page++);

    // Pages 3..5: Multi-level UAD Wind & Temp charts around cruise level
    for (int lvl : uadLevels) {
        printer.newPage();
        const WeatherFieldPtr w = m_controller->xplaneWeatherField(WeatherLayer::Wind, lvl, m_chartView.validUtc);
        const WeatherFieldPtr t = m_controller->xplaneWeatherField(WeatherLayer::Temperature, lvl, m_chartView.validUtc);
        paintWindTempChart(p, chartRect, w.data(), t.data(), altitudeForWindLevel(lvl), m_chartView);
        drawPageFooter(page++);
    }

    // Final Page: Vertical Profile
    printer.newPage();
    paintVerticalProfileChart(p, chartRect, m_section, m_profileView, m_chartView, m_chkProfileWx->isChecked());
    drawPageFooter(page++);
    return true;
}

} // namespace apron
