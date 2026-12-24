#include "MissionDialog.h"
#include "DepartureTimesDialog.h"
#include "FlightWeatherMapWidget.h"
#include "PassengerItemDelegate.h"
#include "PerformanceTablesDialog.h"
#include "PlanningLaunch.h"
#include "UiHelpers.h"
#include "WeatherLayerPicker.h"
#include "app/DispatchController.h"
#include "app/PassengerTableModel.h"
#include "app/Theme.h"
#include "services/PassengerList.h"
#include "printing/LoadingGraph.h"
#include "domain/AirportNotices.h"
#include "domain/Daylight.h"
#include "domain/Economy.h"
#include "domain/LittleNavmapLink.h"
#include "domain/RunwayPlanning.h"
#include "domain/SimBriefLink.h"
#include "domain/AviationCalc.h"
#include "domain/PerformanceTables.h"
#include "domain/RouteWeather.h"
#include "domain/WeatherSection.h"
#include "services/LnmPlanParser.h"
#include "domain/Language.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QRandomGenerator>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <QTimeZone>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <type_traits>
#include <utility>
#include <QRegularExpression>

namespace apron {

namespace {
constexpr int kDetailsPage = 0;
constexpr int kPlanningPage = 1;
constexpr int kPlanningColumnWidth = 600; // the sections beside the map
constexpr auto kInfoStyle = "font-family:'Courier New',monospace; font-size:12px; color:#000000;";

QString runwayEndLabel(const RunwayEnd& e) {
    return QString("%1  (%2 ft%3, %4°T%5)")
        .arg(e.ident)
        .arg(e.lengthFt)
        .arg(e.surface.isEmpty() ? QString() : " " + e.surface)
        .arg(static_cast<int>(std::lround(e.headingTrue)), 3, 10, QChar('0'))
        .arg(e.headingEstimated ? tl(" est.") : "");
}

// After typing in an airport field: take the airport typed, else go back to the one chosen before.
void resolveTypedAirport(QComboBox* combo) {
    QStringList labels;
    for (int i = 0; i < combo->count(); ++i) labels << combo->itemText(i);
    const QString typed = combo->currentText().trimmed();
    int idx = matchTypedAirport(labels, typed);
    if (typed.isEmpty()) idx = combo->findData(QString()); // "None" where the field has one
    if (idx >= 0 && idx != combo->currentIndex()) combo->setCurrentIndex(idx);
    combo->setEditText(combo->itemText(combo->currentIndex()));
}
} // namespace

int matchTypedAirport(const QStringList& labels, const QString& typed) {
    const QString t = typed.trimmed();
    if (t.isEmpty()) return -1;
    const auto first = [&](auto matches) {
        for (int i = 0; i < labels.size(); ++i) {
            if (matches(labels[i])) return i;
        }
        return -1;
    };
    // A whole label, then a whole code ("LFML" in "LFML/MRS - ..."), then the start of one, then any part
    for (const auto& test : std::initializer_list<std::function<bool(const QString&)>>{
             [&](const QString& l) { return l.compare(t, Qt::CaseInsensitive) == 0; },
             [&](const QString& l) {
                 static const QRegularExpression code("^([A-Z0-9]+)(?:/([A-Z0-9]+))?\\s");
                 const auto m = code.match(l);
                 return m.hasMatch() && (m.captured(1).compare(t, Qt::CaseInsensitive) == 0 ||
                                         m.captured(2).compare(t, Qt::CaseInsensitive) == 0);
             },
             [&](const QString& l) { return l.startsWith(t, Qt::CaseInsensitive); },
             [&](const QString& l) { return l.contains(t, Qt::CaseInsensitive); }}) {
        if (const int i = first(test); i >= 0) return i;
    }
    return -1;
}

namespace {
// Empty stand choice. The old label is still accepted when typed.
QString anyStand() { return tl("Any available stand"); }
bool isAnyStandText(const QString& text) {
    const QString t = text.trimmed();
    return t.compare(anyStand(), Qt::CaseInsensitive) == 0 || t.compare("None (Any Stand)", Qt::CaseInsensitive) == 0;
}
} // namespace

MissionDialog::MissionDialog(
    const std::optional<Mission>& initial,
    DispatchController* controller,
    const QList<Airport>& pendingAirports,
    QWidget* parent
)
    : QDialog(parent),
      m_controller(controller),
      m_airports(controller->data().airports),
      m_aircraft(controller->data().aircraft),
      m_pendingAirports(pendingAirports),
      m_initial(initial) {
    m_airports.append(pendingAirports);
    m_editsExisting = !isNew();

    if (initial) {
        m_existingId = initial->id;
        m_proposedRoute = initial->proposedRoute;
    }

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 8, 8, 8);
    outer->setSpacing(6);

    m_summaryBanner = new QLabel(this);
    m_summaryBanner->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_summaryBanner->setWordWrap(true);
    m_summaryBanner->setStyleSheet(themed("background:#0a246a; color:#ffffff; font-family:'Courier New',monospace; font-weight:bold; padding:4px 8px;"));
    outer->addWidget(m_summaryBanner);

    m_alertBanner = new QLabel(this);
    m_alertBanner->setWordWrap(true);
    m_alertBanner->setVisible(false);
    m_alertBanner->setStyleSheet(themed("background:#ffffcc; color:#663300; border:1px solid #997a00; padding:4px 6px;"));
    outer->addWidget(m_alertBanner);

    // Page 1: what is flown, for whom and with what. Page 2: the weather and the route, next to a map.
    const auto scrolled = [this](const QList<QWidget*>& groups) {
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto* content = new QWidget(scroll);
        auto* body = new QVBoxLayout(content);
        body->setContentsMargins(0, 0, 4, 0);
        body->setSpacing(8);
        for (QWidget* group : groups) body->addWidget(group);
        body->addStretch(1);
        scroll->setWidget(content);
        return scroll;
    };
    QScrollArea* details = scrolled({buildIdentificationGroup(this), buildPassengerGroup(this), buildLoadGroup(this),
                                     buildCrewGroup(this)});
    auto* planning = new QSplitter(Qt::Horizontal, this);
    planning->setChildrenCollapsible(false);
    planning->addWidget(scrolled({buildWeatherGroup(this), buildRoutingGroup(this), buildFuelGroup(this)}));
    planning->addWidget(buildMapPanel(planning));
    planning->setStretchFactor(1, 1);
    planning->setSizes({kPlanningColumnWidth, kPlanningColumnWidth});
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(details);
    m_pages->addWidget(planning);
    outer->addWidget(m_pages, 1);
    outer->addLayout(buildFooter());

    if (initial) showMission(*initial);
    refillRunwayCombo(m_depRunway, findAirport(m_depAirport->currentData().toString()),
                      initial ? initial->departureRunway : QString());
    refillRunwayCombo(m_arrRunway, findAirport(m_arrAirport->currentData().toString()),
                      initial ? initial->arrivalRunway : QString());
    refillParkingCombo(m_depParking, findAirport(m_depAirport->currentData().toString()),
                       initial ? initial->departureParking : QString());
    refillParkingCombo(m_arrParking, findAirport(m_arrAirport->currentData().toString()),
                       initial ? initial->arrivalParking : QString());
    if (initial) refillSurfaceCombos(nullptr, initial->departureSurface, initial->arrivalSurface);
    refillFlapCombos(nullptr, initial ? initial->takeoffFlaps : QString(), initial ? initial->landingFlaps : QString());
    m_antiIce->setChecked(initial && initial->antiIce);
    m_extraFuelBefore = initial ? initial->extraFuelLbs : 0;
    m_extraFuel->setValue(shownWeight(m_extraFuelBefore));
    connectInputs(); // only now: filling in the fields must not count as editing
    updateRouteBanner();
    updateLiveSummary();
    sizeToContent(details->widget()->sizeHint());
    showPage(kDetailsPage);
}

void MissionDialog::showPage(int page) {
    const bool details = page == kDetailsPage;
    m_pages->setCurrentIndex(page);
    m_btnBack->setVisible(!details);
    m_btnNext->setVisible(details);
    // An existing mission can be saved from both pages: a new captain does not need the planning page
    m_btnGenerate->setVisible(!details || m_editsExisting);
    (details ? m_btnNext : m_btnGenerate)->setDefault(true);
    setWindowTitle(tl("%1 - Step %2 of 2: %3")
                       .arg(m_editsExisting ? tl("Edit Mission ") + m_code->text().trimmed() : tl("New Mission Dispatch Entry"))
                       .arg(page + 1)
                       .arg(details ? tl("Flight Details") : tl("Flight Planning")));
    updateLiveSummary(); // the map is filled only while it shows
    if (details) return;
    QTimer::singleShot(0, m_map, &FlightWeatherMapWidget::fitToRoute); // it has its size only then
}

void MissionDialog::onGoToPlanning() {
    if (detailsAreComplete()) showPage(kPlanningPage);
}

bool MissionDialog::isNew() const {
    return !m_initial || m_initial->id.isEmpty();
}

void MissionDialog::setPayloadEnabled(bool on) {
    m_payloadDesc->setEnabled(on);
    m_payloadWeight->setEnabled(on);
    m_specialHandling->setEnabled(on);
}

QWidget* MissionDialog::buildIdentificationGroup(QWidget* parent) {
    auto* routeGroup = new QGroupBox(tl("1. Mission Identification"), parent);
    auto* rg = new QGridLayout(routeGroup);
    rg->setSpacing(6);

    m_code = new QLineEdit(routeGroup);
    m_code->setText(m_initial && !m_initial->missionCode.isEmpty() ? m_initial->missionCode : m_controller->nextMissionCode());
    m_type = new QComboBox(routeGroup);
    addChoices(m_type, flightTypeList());
    m_status = new QComboBox(routeGroup);
    if (isNew()) {
        m_status->addItem(statusText(MissionStatus::Draft), static_cast<int>(MissionStatus::Draft));
        m_status->addItem(statusText(MissionStatus::Scheduled), static_cast<int>(MissionStatus::Scheduled));
        m_status->setToolTip(tl("New missions start as Draft or Scheduled. Brief and release them from the Briefing tab."));
    } else {
        m_status->addItem(statusText(m_initial->status), static_cast<int>(m_initial->status));
        m_status->setEnabled(false);
        m_status->setToolTip(tl("Change the status from the Mission Briefing tab (Status button)."));
    }

    rg->addWidget(new QLabel(tl("Mission Code *:"), routeGroup), 0, 0);
    rg->addWidget(m_code, 0, 1);
    rg->addWidget(new QLabel(tl("Flight Type:"), routeGroup), 0, 2);
    rg->addWidget(m_type, 0, 3);
    rg->addWidget(new QLabel(tl("Status:"), routeGroup), 0, 4);
    rg->addWidget(m_status, 0, 5);

    m_title = new QLineEdit(routeGroup);
    m_title->setPlaceholderText(tl("Client / Trip Reference (optional)"));
    rg->addWidget(new QLabel(tl("Title / Ref:"), routeGroup), 1, 0);
    m_price = new QSpinBox(routeGroup);
    m_price->setRange(0, 100000000);
    m_price->setSingleStep(100);
    m_price->setGroupSeparatorShown(true);
    m_price->setSpecialValueText(tl("By the hour"));
    m_price->setSuffix(" " + m_controller->data().settings.economy.currency);
    m_price->setToolTip(tl("The price agreed for this flight. Otherwise the charter price of the aircraft counts for the planned hours."));
    auto* priceLabel = new QLabel(tl("Price:"), routeGroup);
    if (m_controller->data().settings.economy.enabled) {
        rg->addWidget(m_title, 1, 1, 1, 3);
        rg->addWidget(priceLabel, 1, 4);
        rg->addWidget(m_price, 1, 5);
    } else {
        rg->addWidget(m_title, 1, 1, 1, 5);
        priceLabel->hide();
        m_price->hide();
    }
    connect(m_price, &QSpinBox::valueChanged, this, &MissionDialog::updateLiveSummary);

    m_depAirport = new QComboBox(routeGroup);
    m_arrAirport = new QComboBox(routeGroup);
    m_altAirport = new QComboBox(routeGroup);
    auto configureAirportCombo = [](QComboBox* combo) {
        // Type an ICAO, IATA, name or city: the matching airports of the directory are suggested as you type.
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->lineEdit()->setPlaceholderText(tl("Type an ICAO, name or city..."));
        if (QCompleter* c = combo->completer()) {
            c->setCompletionMode(QCompleter::PopupCompletion);
            c->setFilterMode(Qt::MatchContains);
            c->setCaseSensitivity(Qt::CaseInsensitive);
            c->setMaxVisibleItems(15);
        }
        connect(combo->lineEdit(), &QLineEdit::editingFinished, combo, [combo]() { resolveTypedAirport(combo); });
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(22);
        combo->setMaxVisibleItems(25);
        if (auto* v = combo->view()) {
            v->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            v->setMinimumWidth(460);
        }
    };
    configureAirportCombo(m_depAirport);
    configureAirportCombo(m_arrAirport);
    configureAirportCombo(m_altAirport);
    m_altAirport->addItem(tl("None (No Alternate)"), QString{});

    for (const auto& a : m_airports) {
        const QString loc = !a.countryCode.isEmpty()
            ? QString("%1, %2").arg(a.city, a.countryCode)
            : a.city;
        const QString label = QString("%1%2 - %3 (%4)")
                                  .arg(a.icao, a.iata.isEmpty() ? "" : "/" + a.iata, a.name, loc);
        m_depAirport->addItem(label, a.id);
        m_arrAirport->addItem(label, a.id);
        m_altAirport->addItem(label, a.id);
    }
    if (m_airports.size() > 1) m_arrAirport->setCurrentIndex(1);

    auto* btnSwap = new QPushButton("<->", routeGroup);
    btnSwap->setToolTip(tl("Swap Departure and Arrival airports"));
    btnSwap->setFixedWidth(34);
    connect(btnSwap, &QPushButton::clicked, this, [this]() {
        const int depIdx = m_depAirport->currentIndex();
        const int arrIdx = m_arrAirport->currentIndex();
        m_depAirport->setCurrentIndex(arrIdx);
        m_arrAirport->setCurrentIndex(depIdx);
    });

    auto* routeRow = new QHBoxLayout();
    routeRow->setSpacing(6);
    routeRow->addWidget(m_depAirport, 1);
    routeRow->addWidget(btnSwap);
    routeRow->addWidget(new QLabel(tl("Arrival *:"), routeGroup));
    routeRow->addWidget(m_arrAirport, 1);

    rg->addWidget(new QLabel(tl("Departure *:"), routeGroup), 2, 0);
    rg->addLayout(routeRow, 2, 1, 1, 5);

    rg->addWidget(new QLabel(tl("Alternate (Opt):"), routeGroup), 3, 0);
    m_btnAlternates = new QPushButton(tl("Suggest..."), routeGroup);
    m_btnAlternates->setToolTip(tl("Airports around the destination with a runway that is long enough for the aircraft"));
    m_btnAlternates->setAutoDefault(false);
    connect(m_btnAlternates, &QPushButton::clicked, this, &MissionDialog::suggestAlternates);
    auto* alternateRow = new QHBoxLayout();
    alternateRow->setSpacing(6);
    alternateRow->addWidget(m_altAirport, 1);
    alternateRow->addWidget(m_btnAlternates);
    rg->addLayout(alternateRow, 3, 1, 1, 5);

    m_etd = new QDateTimeEdit(routeGroup);
    m_etd->setDisplayFormat("yyyy-MM-dd HH:mm");
    m_etd->setCalendarPopup(true);
    m_etd->setTimeZone(QTimeZone::utc());
    // A new mission departs now: X-Plane's weather files and the weather online are for today
    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_etd->setDateTime(QDateTime(now.date(), QTime(now.time().hour(), now.time().minute()), QTimeZone::utc()));

    m_aircraftCombo = new QComboBox(routeGroup);
    m_aircraftCombo->addItem(tl("UNASSIGNED"), QString{});
    for (const auto& ac : m_aircraft) {
        m_aircraftCombo->addItem(
            QString("%1 - %2 (%3 PAX)").arg(ac.tailNumber, ac.model)
                .arg(effectiveAircraft(ac, m_controller ? m_controller->performanceTablesFor(&ac) : nullptr).maxPassengers),
            ac.id);
    }
    if (!m_aircraft.isEmpty()) m_aircraftCombo->setCurrentIndex(1);

    m_eteOverride = new QSpinBox(routeGroup);
    m_eteOverride->setRange(0, 1440);
    m_eteOverride->setSpecialValueText("Auto");
    m_eteOverride->setSuffix(" min");

    rg->addWidget(new QLabel(tl("ETD (UTC):"), routeGroup), 4, 0);
    auto* etdRow = new QHBoxLayout();
    etdRow->setSpacing(6);
    etdRow->addWidget(m_etd, 1);
    auto* compareTimes = new QPushButton(tl("Compare..."), routeGroup);
    compareTimes->setToolTip(tl("The alerts for other times of departure: weather, opening hours, night, crew and aircraft"));
    connect(compareTimes, &QPushButton::clicked, this, &MissionDialog::compareTimes);
    etdRow->addWidget(compareTimes);
    rg->addLayout(etdRow, 4, 1);
    rg->addWidget(new QLabel(tl("Aircraft:"), routeGroup), 4, 2);
    rg->addWidget(m_aircraftCombo, 4, 3);
    rg->addWidget(new QLabel(tl("ETE Override:"), routeGroup), 4, 4);
    rg->addWidget(m_eteOverride, 4, 5);
    m_localTimes = new QLabel(routeGroup);
    m_localTimes->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:12px;"));
    rg->addWidget(m_localTimes, 5, 0, 1, 6);
    return routeGroup;
}

// Runways, stands, route and planning come last, once the load is known
QWidget* MissionDialog::buildRoutingGroup(QWidget* parent) {
    auto* group = new QGroupBox(tl("6. Routing && Planning"), parent);
    auto* grid = new QGridLayout(group);
    grid->setSpacing(6);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    const auto infoLabel = [group]() {
        auto* l = new QLabel(group);
        l->setTextFormat(Qt::PlainText);
        l->setStyleSheet(themed(kInfoStyle));
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum); // a long line must not widen the form
        l->setWordWrap(true);
        return l;
    };
    int row = 0;
    for (const auto& [column, title] : {std::pair(1, tl("Departure")), std::pair(2, tl("Arrival"))}) {
        auto* l = new QLabel(title, group);
        l->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
        grid->addWidget(l, row, column);
    }
    const auto addPair = [&](const QString& name, QComboBox*& departure, QComboBox*& arrival, const QString& toolTip) {
        ++row;
        grid->addWidget(new QLabel(name, group), row, 0);
        int column = 1;
        for (QComboBox** combo : {&departure, &arrival}) {
            *combo = new QComboBox(group);
            (*combo)->setMinimumContentsLength(16);
            (*combo)->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            (*combo)->setToolTip(toolTip);
            grid->addWidget(*combo, row, column++);
        }
    };
    const auto addWide = [&](const QString& name, auto* item) {
        ++row;
        if (!name.isEmpty()) grid->addWidget(new QLabel(name, group), row, 0);
        if constexpr (std::is_base_of_v<QLayout, std::remove_pointer_t<decltype(item)>>) grid->addLayout(item, row, 1, 1, 2);
        else grid->addWidget(item, row, 1, 1, 2);
    };

    addPair(tl("Runway:"), m_depRunway, m_arrRunway,
            tl("Auto: the runway named in the Little Navmap plan, else best headwind from the METAR, else the longest runway."));
    m_runwayInfo = infoLabel();
    addWide({}, m_runwayInfo);

    addPair(tl("Stand:"), m_depParking, m_arrParking,
            tl("Optional departure/arrival parking stand from X-Plane apt.dat (or type a stand name)."));
    for (auto* c : {m_depParking, m_arrParking}) {
        c->setEditable(true);
        c->setInsertPolicy(QComboBox::NoInsert);
    }
    m_arrParking->setToolTip(tl("Planned arrival stand from X-Plane apt.dat (or type a stand name). After landing, any stand "
                             "of the arrival airport completes the mission, since the planned one can be taken; "
                             "the logbook records the stand you parked at."));

    addPair(tl("Surface:"), m_depSurface, m_arrSurface,
            tl("Auto: wet when the METAR reports rain or snow, else dry. Choose the surface from the runway report "
            "when the runway is covered. Used with the tables of the aircraft file."));
    addPair(tl("Flaps:"), m_takeoffFlaps, m_landingFlaps,
            tl("Standard: the first setting in the aircraft file. The others are there when the file has figures for them."));
    m_performanceInfo = infoLabel();
    addWide({}, m_performanceInfo);

    m_antiIce = new QCheckBox(tl("Anti-Ice ON"), group);
    m_antiIce->setToolTip(tl("On for the whole flight: counted in the takeoff, the climb with one engine, and the fuel, "
                          "with the figures of the aircraft file."));
    m_btnLoadParking = new QPushButton(tl("Load XP Stands"), group);
    m_btnLoadParking->setToolTip(tl("Import parking stands for the selected departure & arrival airports from X-Plane 12 apt.dat"));
    connect(m_btnLoadParking, &QPushButton::clicked, this, &MissionDialog::onLoadXPlaneParkingForMission);
    auto* extrasRow = new QHBoxLayout();
    extrasRow->addWidget(m_antiIce);
    extrasRow->addStretch(1);
    extrasRow->addWidget(m_btnLoadParking);
    addWide({}, extrasRow);

    m_routeText = new QLineEdit(group);
    m_routeText->setPlaceholderText(tl("Type a route, for example NOVAN UM133 ABUDA"));
    m_routeText->setToolTip(tl("Points and airways of X-Plane's navigation data, positions such as 47N005E, and the names of a departure\n"
                            "and an arrival. Between two points without an airway it goes direct."));
    m_routeText->installEventFilter(this); // Enter takes the route and does not press a button of the window
    auto* btnUse = new QPushButton(tl("Use"), group);
    connect(btnUse, &QPushButton::clicked, this, [this]() { takeOwnRoute(m_routeText->text().trimmed()); });
    auto* btnFind = new QPushButton(tl("Find a Route"), group);
    btnFind->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    btnFind->setToolTip(tl("The shortest way along the airways at the cruise level, with a departure and an arrival for the runways above,\n"
                        "from X-Plane's navigation data. No other program and no account needed."));
    connect(btnFind, &QPushButton::clicked, this, [this]() { takeOwnRoute({}); });
    m_routeText->setEnabled(m_controller);
    btnUse->setEnabled(m_controller);
    btnFind->setEnabled(m_controller);
    auto* ownRow = new QHBoxLayout();
    ownRow->addWidget(btnFind);
    ownRow->addWidget(m_routeText, 1);
    ownRow->addWidget(btnUse);
    addWide(tl("Planning:"), ownRow);

    // Or it is made in Little Navmap or SimBrief and brought back here
    auto* btnLnm = new QPushButton(tl("Plan in Little Navmap"), group);
    btnLnm->setToolTip(tl("Opens Little Navmap with the airports, the runways above and the route. Calculate the route\n"
                       "there, save it, then bring it here with Open LNM Flight Plan."));
    auto* btnSimBrief = new QPushButton(tl("Plan in SimBrief"), group);
    btnSimBrief->setToolTip(tl("Opens SimBrief in your browser, filled in from this form. Generate the plan there,\n"
                            "then bring it here with Get SimBrief Plan."));
    auto* btnGetSimBrief = new QPushButton(tl("Get SimBrief Plan"), group);
    btnGetSimBrief->setToolTip(tl("Takes your latest SimBrief plan into this form: route, level, runways, alternate,\n"
                               "departure time and SimBrief's figures. Refused when it is for other airports."));
    m_btnLoadLnm = new QPushButton(tl("Open LNM Flight Plan (.lnmpln)..."), group);
    for (auto* b : {m_btnLoadLnm, btnGetSimBrief}) b->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    connect(btnLnm, &QPushButton::clicked, this, &MissionDialog::onPlanInLittleNavmap);
    connect(btnSimBrief, &QPushButton::clicked, this, &MissionDialog::onPlanInSimBrief);
    connect(btnGetSimBrief, &QPushButton::clicked, this, &MissionDialog::onGetSimBriefPlan);
    connect(m_btnLoadLnm, &QPushButton::clicked, this, &MissionDialog::onLoadLnmPlan);
    auto* planButtons = new QGridLayout();
    planButtons->setSpacing(6);
    planButtons->addWidget(btnLnm, 0, 0);
    planButtons->addWidget(m_btnLoadLnm, 0, 1);
    planButtons->addWidget(btnSimBrief, 1, 0);
    planButtons->addWidget(btnGetSimBrief, 1, 1);
    addWide({}, planButtons);
    m_planState = infoLabel();
    m_planState->setVisible(false);
    addWide({}, m_planState);

    m_btnClearLnm = new QPushButton(tl("Clear Route"), group);
    m_btnClearLnm->setEnabled(false);
    connect(m_btnClearLnm, &QPushButton::clicked, this, &MissionDialog::onClearLnmPlan);
    m_routeSummary = new QLabel(group);
    m_routeSummary->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_routeSummary->setTextFormat(Qt::PlainText);
    m_routeSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    m_routeSummary->setWordWrap(true);
    auto* routeRow = new QHBoxLayout();
    routeRow->setSpacing(6);
    routeRow->addWidget(m_routeSummary, 1);
    routeRow->addWidget(m_btnClearLnm, 0, Qt::AlignTop);
    addWide(tl("Route:"), routeRow);
    return group;
}

QWidget* MissionDialog::buildMapPanel(QWidget* parent) {
    auto* panel = new QWidget(parent);
    auto* frame = new QFrame(panel);
    frame->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_map = new FlightWeatherMapWidget(m_controller->osmTileProvider(), frame);
    m_map->setPlanning(true);
    m_map->setFollowAircraft(false);
    m_map->setShowRadarLayer(false);
    auto* mapLay = new QVBoxLayout(frame);
    mapLay->setContentsMargins(0, 0, 0, 0);
    mapLay->addWidget(m_map);

    m_layerPicker = new WeatherLayerPicker(m_controller, m_map, panel);
    auto* btnFit = new QPushButton(tl("Fit Route"), panel);
    auto* btnZoomIn = new QPushButton("+", panel);
    btnZoomIn->setToolTip(tl("Zoom in"));
    auto* btnZoomOut = new QPushButton("-", panel);
    btnZoomOut->setToolTip(tl("Zoom out"));
    connect(btnFit, &QPushButton::clicked, m_map, &FlightWeatherMapWidget::fitToRoute);
    connect(btnZoomIn, &QPushButton::clicked, m_map, &FlightWeatherMapWidget::zoomIn);
    connect(btnZoomOut, &QPushButton::clicked, m_map, &FlightWeatherMapWidget::zoomOut);
    for (auto* b : {btnZoomIn, btnZoomOut}) b->setFixedWidth(30);
    auto* showMenu = new QMenu(panel);
    addMapToggles(showMenu, m_map);
    showMenu->addSeparator();
    addMapStyles(showMenu, m_map);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    bar->addWidget(m_layerPicker);
    bar->addStretch(1);
    bar->addWidget(btnFit);
    bar->addWidget(btnZoomIn);
    bar->addWidget(btnZoomOut);
    bar->addWidget(makeMenuButton(tl("Show on Map"), showMenu, panel));

    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);
    lay->addLayout(bar);
    lay->addWidget(frame, 1);
    return panel;
}

void MissionDialog::updateMap(const Mission& preview, const MissionInputs& inputs, const MissionMetrics& met) {
    if (m_pages->currentIndex() != kPlanningPage) return;
    const auto icao = [](const Airport* a) { return a ? a->icao : QString("----"); };
    m_map->setMissionRoute(QString("%1  %2 -> %3%4")
                               .arg(preview.missionCode, icao(inputs.dep), icao(inputs.arr),
                                    inputs.alt ? tl(" (ALT %1)").arg(inputs.alt->icao) : QString()),
                           inputs.ac ? inputs.ac->tailNumber : QString(), buildRouteNodes(&preview, inputs.dep, inputs.arr),
                           inputs.alt, {});
    QList<RouteWeatherStation> stations; // also without weather: they mark both ends of the route
    const std::pair<const char*, const Airport*> airports[] = {{"DEP", inputs.dep}, {"ARR", inputs.arr}, {"ALT", inputs.alt}};
    for (const auto& [role, airport] : airports) {
        if (!airport) continue;
        RouteWeatherStation st;
        st.icao = airport->icao;
        st.name = airport->name;
        st.role = role;
        st.latitude = airport->latitude;
        st.longitude = airport->longitude;
        if (const StationWeather* wx = preview.weather.find(airport->icao)) st.weather = *wx;
        stations << st;
    }
    m_map->setWeatherStations(stations);
    m_map->setLinkStatus(XPlaneLinkState::Disconnected,
                         preview.weather.stations.isEmpty() ? QString() : weatherSourceLine(preview.weather));
    QString note;
    const WeatherForecastPtr forecast = m_controller->xplaneForecastFor(preview, met.estimatedMinutes, &note);
    m_map->setForecast(forecast, note);
    m_layerPicker->setTime(forecast ? forecast->validUtc : QDateTime());
    m_layerPicker->showOnMap();
}

QWidget* MissionDialog::buildPassengerGroup(QWidget* parent) {
    auto* paxGroup = new QGroupBox(tl("2. Passenger Manifest"), parent);
    auto* paxLay = new QVBoxLayout(paxGroup);
    paxLay->setSpacing(5);

    auto* paxBtns = new QHBoxLayout();
    auto* btnAddPax = new QPushButton(tl("+ Add Passenger"), paxGroup);
    auto* btnRandPax = new QPushButton(tl("+ Random Passenger"), paxGroup);
    btnRandPax->setToolTip(tl("Generate a random passenger with role, passport ref, carry-on/baggage, and cabin notes"));
    auto* btnCsv = new QPushButton(tl("Import CSV..."), paxGroup);
    btnCsv->setToolTip(tl("Add the passengers of a list saved from a spreadsheet: name, role, document, baggage, weight, notes"));
    auto* btnDelPax = new QPushButton(tl("Remove Selected"), paxGroup);
    paxBtns->addWidget(btnAddPax);
    paxBtns->addWidget(btnRandPax);
    paxBtns->addWidget(btnCsv);
    paxBtns->addWidget(btnDelPax);
    paxBtns->addStretch();
    paxLay->addLayout(paxBtns);

    m_paxModel = new PassengerTableModel(this);
    m_paxModel->setKnownPassengers(knownPassengers(m_controller->data().missions));
    m_paxView = new QTableView(paxGroup);
    m_paxView->setModel(m_paxModel);
    m_paxView->setItemDelegate(new PassengerItemDelegate(m_paxView));
    m_paxView->setEditTriggers(QAbstractItemView::DoubleClicked |
                               QAbstractItemView::SelectedClicked |
                               QAbstractItemView::EditKeyPressed);
    m_paxView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_paxView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_paxView->setAlternatingRowColors(true);
    m_paxView->setShowGrid(true);
    m_paxView->verticalHeader()->setVisible(false);
    m_paxView->verticalHeader()->setDefaultSectionSize(26);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColName, QHeaderView::Interactive);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColRole, QHeaderView::ResizeToContents);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColDocument, QHeaderView::ResizeToContents);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColCarryOn, QHeaderView::ResizeToContents);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColBaggage, QHeaderView::ResizeToContents);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColWeight, QHeaderView::ResizeToContents);
    m_paxView->horizontalHeader()->setSectionResizeMode(PassengerTableModel::ColNotes, QHeaderView::Stretch);
    m_paxView->setColumnWidth(PassengerTableModel::ColName, 160);
    m_paxView->setMinimumHeight(120);
    m_paxView->setMaximumHeight(165);
    paxLay->addWidget(m_paxView);

    auto* paxNoteRow = new QHBoxLayout();
    paxNoteRow->addWidget(new QLabel(tl("Boarding / PAX Notes:"), paxGroup));
    m_paxNotes = new QLineEdit(paxGroup);
    paxNoteRow->addWidget(m_paxNotes, 1);
    paxLay->addLayout(paxNoteRow);

    connect(btnAddPax, &QPushButton::clicked, this, &MissionDialog::addPassengerRow);
    connect(btnRandPax, &QPushButton::clicked, this, &MissionDialog::addRandomPassenger);
    connect(btnCsv, &QPushButton::clicked, this, &MissionDialog::importPassengers);
    connect(btnDelPax, &QPushButton::clicked, this, &MissionDialog::removeSelectedPassengerRow);
    return paxGroup;
}

QWidget* MissionDialog::buildLoadGroup(QWidget* parent) {
    auto* plGroup = new QGroupBox(tl("3. Payload && Baggage"), parent);
    auto* plGrid = new QGridLayout(plGroup);
    plGrid->setSpacing(6);

    m_hasPayload = new QCheckBox(tl("Include dedicated cargo / payload"), plGroup);
    m_autoSumBaggage = new QCheckBox(tl("Auto-sum baggage weight from passengers"), plGroup);
    m_autoSumBaggage->setChecked(true);
    plGrid->addWidget(m_hasPayload, 0, 0, 1, 2);
    plGrid->addWidget(m_autoSumBaggage, 0, 2, 1, 2);

    m_payloadDesc = new QLineEdit(plGroup);
    m_payloadDesc->setPlaceholderText(tl("e.g. 4x Sealed Pelican Crates"));
    m_payloadWeight = new QSpinBox(plGroup);
    m_payloadWeight->setRange(0, shownLoad(50000));
    m_payloadWeight->setSuffix(" " + loadUnitName());

    m_specialHandling = new QLineEdit(plGroup);
    m_specialHandling->setPlaceholderText(tl("Fragile, climate-controlled, security handoff..."));
    m_baggageWeight = new QSpinBox(plGroup);
    m_baggageWeight->setRange(0, shownLoad(10000));
    m_baggageWeight->setSuffix(" " + loadUnitName());
    m_baggageWeight->setEnabled(false);

    plGrid->addWidget(new QLabel(tl("Cargo Description:"), plGroup), 1, 0);
    plGrid->addWidget(m_payloadDesc, 1, 1);
    plGrid->addWidget(new QLabel(tl("Cargo Weight:"), plGroup), 1, 2);
    plGrid->addWidget(m_payloadWeight, 1, 3);

    plGrid->addWidget(new QLabel(tl("Special Handling:"), plGroup), 2, 0);
    plGrid->addWidget(m_specialHandling, 2, 1);
    plGrid->addWidget(new QLabel(tl("Total Baggage Weight:"), plGroup), 2, 2);
    plGrid->addWidget(m_baggageWeight, 2, 3);

    m_loadLine = new QLabel(plGroup);
    m_loadLine->setTextFormat(Qt::PlainText);
    m_loadLine->setWordWrap(true);
    m_loadLine->setStyleSheet(themed(kInfoStyle));
    plGrid->addWidget(m_loadLine, 3, 0, 1, 4);

    setPayloadEnabled(false);
    return plGroup;
}

// On the planning page: only the route gives the distance that the fuel is for.
QWidget* MissionDialog::buildFuelGroup(QWidget* parent) {
    auto* group = new QGroupBox(tl("7. Fuel && Weights"), parent);
    auto* lay = new QVBoxLayout(group);
    lay->setSpacing(4);
    m_loadingGraph = new QLabel(group);
    for (QLabel** l : {&m_fuelBasis, &m_fuelTotal, &m_fuelParts, &m_uplift, &m_towLine, &m_wbLine, &m_moneyLine}) {
        *l = new QLabel(group);
        (*l)->setTextFormat(Qt::PlainText);
        (*l)->setStyleSheet(themed(kInfoStyle));
        (*l)->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        (*l)->setWordWrap(true);
        lay->addWidget(*l);
    }
    lay->addWidget(m_loadingGraph, 0, Qt::AlignLeft); // only for an aircraft with arms and limits
    m_loadingGraph->hide();
    auto* extraRow = new QHBoxLayout();
    extraRow->addWidget(new QLabel(tl("Extra Fuel:"), group));
    m_extraFuel = new QSpinBox(group);
    m_extraFuel->setRange(0, 50000);
    m_extraFuel->setSingleStep(50);
    m_extraFuel->setSuffix(" " + weightUnitName());
    m_extraFuel->setToolTip(tl("On top of the plan, for example for expected holding, a circuit or weather to fly around"));
    extraRow->addWidget(m_extraFuel);
    extraRow->addStretch(1);
    lay->addLayout(extraRow);
    return group;
}

QWidget* MissionDialog::buildCrewGroup(QWidget* parent) {
    auto* opsGroup = new QGroupBox(tl("4. Crew, FBO && Dispatch Notes"), parent);
    auto* og = new QGridLayout(opsGroup);
    og->setSpacing(6);

    auto* capRow = new QHBoxLayout();
    capRow->setSpacing(4);
    const auto crewBox = [&](const QString& placeholder) { // a name from the crew list, or any other
        auto* box = new QComboBox(opsGroup);
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        for (const CrewMember& c : m_controller->data().crew) {
            if (c.position != "Cabin Crew") box->addItem(c.name);
        }
        box->clearEditText();
        box->lineEdit()->setPlaceholderText(placeholder);
        return box;
    };
    m_captain = crewBox(tl("Name or SimBrief pilot ID"));
    if (isNew() && (!m_initial || m_initial->captainName.isEmpty())) {
        m_captain->setEditText(m_controller->data().defaultCaptain);
    }
    auto* btnSavePic = new QPushButton(tl("Save Default"), opsGroup);
    btnSavePic->setToolTip(tl("Save this SimBrief Pilot ID / Captain as default PIC for all new missions"));
    connect(btnSavePic, &QPushButton::clicked, this, [this]() {
        const QString pic = m_captain->currentText().trimmed();
        if (pic.isEmpty()) {
            QMessageBox::information(this, tl("Default PIC"), tl("Enter your SimBrief Pilot ID or Captain name first."));
            return;
        }
        emit defaultCaptainSaved(pic);
        QMessageBox::information(this, tl("Default PIC Saved"),
                                 tl("Default Captain (PIC) set to: ") + pic);
    });
    capRow->addWidget(m_captain, 1);
    capRow->addWidget(btnSavePic);

    m_firstOfficer = crewBox(tl("Solo / Single-Pilot (leave blank)"));

    m_depFbo = new QLineEdit(opsGroup);
    m_arrFbo = new QLineEdit(opsGroup);
    m_catering = new QLineEdit(opsGroup);
    m_groundTrans = new QLineEdit(opsGroup);
    m_opsNotes = new QPlainTextEdit(opsGroup);
    m_opsNotes->setMaximumHeight(68);

    auto* randOpsRow = new QHBoxLayout();
    auto* btnRandOps = new QPushButton(tl("Randomize FBO && Dispatch"), opsGroup);
    btnRandOps->setToolTip(tl("Randomize Departure/Arrival FBO, Catering, Ground Transport, and Dispatch Notes"));
    connect(btnRandOps, &QPushButton::clicked, this, &MissionDialog::randomizeDispatchDetails);
    randOpsRow->addWidget(btnRandOps);
    randOpsRow->addStretch();

    og->addLayout(randOpsRow, 0, 0, 1, 4);

    og->addWidget(new QLabel(tl("Captain (PIC):"), opsGroup), 1, 0);
    og->addLayout(capRow, 1, 1);
    og->addWidget(new QLabel(tl("First Officer (SIC):"), opsGroup), 1, 2);
    og->addWidget(m_firstOfficer, 1, 3);

    og->addWidget(new QLabel(tl("Departure FBO:"), opsGroup), 2, 0);
    og->addWidget(m_depFbo, 2, 1);
    og->addWidget(new QLabel(tl("Arrival FBO:"), opsGroup), 2, 2);
    og->addWidget(m_arrFbo, 2, 3);

    og->addWidget(new QLabel(tl("Catering Notes:"), opsGroup), 3, 0);
    og->addWidget(m_catering, 3, 1);
    og->addWidget(new QLabel(tl("Ground Transport:"), opsGroup), 3, 2);
    og->addWidget(m_groundTrans, 3, 3);

    og->addWidget(new QLabel(tl("Ops / Dispatch Notes:"), opsGroup), 4, 0);
    og->addWidget(m_opsNotes, 4, 1, 1, 3);
    return opsGroup;
}

QWidget* MissionDialog::buildWeatherGroup(QWidget* parent) {
    auto* wxGroup = new QGroupBox(tl("5. Weather"), parent);
    auto* wg = new QGridLayout(wxGroup);
    wg->setSpacing(6);
    wg->setColumnStretch(1, 1);

    m_btnWxXPlane = new QPushButton(tl("Fetch X-Plane Weather"), wxGroup);
    m_btnWxXPlane->setToolTip(tl("Saves the mission as it is, then takes the weather X-Plane flies in, for its time.\n"
                              "When X-Plane does not answer: its weather files for the departure time.\n"
                              "The runways on Auto are then chosen for the wind."));
    m_btnWxReal = new QPushButton(tl("Fetch Real-World Weather"), wxGroup);
    m_btnWxReal->setToolTip(tl("Saves the mission as it is, then takes the real METARs and TAFs of now from\n"
                            "aviationweather.gov, whatever X-Plane is set to."));
    connect(m_btnWxXPlane, &QPushButton::clicked, this, &MissionDialog::onFetchWeather);
    connect(m_btnWxReal, &QPushButton::clicked, this, &MissionDialog::onFetchRealWorldWeather);

    const auto infoLabel = [wxGroup](bool wrap = true) {
        auto* l = new QLabel(wxGroup);
        l->setTextFormat(Qt::PlainText);
        l->setStyleSheet(themed(kInfoStyle));
        // Long lines must not widen the form: they wrap, or are cut and shown whole in the tooltip.
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        l->setMinimumWidth(0);
        l->setWordWrap(wrap);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return l;
    };
    m_wxStatus = infoLabel();
    m_wxSource = infoLabel();
    m_wxStations = infoLabel(false); // a table
    m_wxHazards = infoLabel();
    m_wxLevel = infoLabel();

    auto* fetchRow = new QHBoxLayout();
    fetchRow->setSpacing(6);
    fetchRow->addWidget(m_btnWxXPlane);
    fetchRow->addWidget(m_btnWxReal);
    fetchRow->addStretch(1);
    wg->addLayout(fetchRow, 0, 0, 1, 2);
    m_wxStatus->setVisible(false); // until weather is fetched
    wg->addWidget(m_wxStatus, 1, 0, 1, 2);

    const std::pair<QString, QLabel*> rows[] = {
        {tl("Source:"), m_wxSource}, {tl("Airports:"), m_wxStations}, {tl("Hazards:"), m_wxHazards}, {tl("Cruise Level:"), m_wxLevel}};
    int row = 2;
    for (const auto& [name, value] : rows) {
        wg->addWidget(new QLabel(name, wxGroup), row, 0, Qt::AlignTop);
        wg->addWidget(value, row++, 1);
    }
    return wxGroup;
}

void MissionDialog::updateWeatherSection(const Mission& preview, const MissionInputs& inputs, const MissionMetrics& met) {
    if (!m_wxSource) return;
    const auto show = [](QLabel* label, const QStringList& lines) {
        const QString text = lines.join('\n');
        label->setText(text);
        label->setToolTip(text);
    };
    const WeatherBriefing& wx = preview.weather;
    show(m_wxSource, {weatherSourceLine(wx)});

    const std::optional<Aircraft> ac = effectiveAircraft(inputs.ac, inputs.tables);
    const int minRwy = ac ? ac->minRunwayFt : 0;
    const auto plannedIdent = [](const RunwayPlan& rp) {
        const bool chosen = rp.source == RunwaySource::Planned || rp.source == RunwaySource::FlightPlan;
        return chosen && rp.end ? rp.end->ident : QString();
    };
    QStringList stations;
    QString reports; // in plain words
    const struct { const char* role; QString when; const Airport* apt; bool landing; QString planned; } rows[] = {
        {"DEP", tl("AT ETD"), inputs.dep, false, plannedIdent(met.depRunway)},
        {"ARR", tl("AT ETA"), inputs.arr, true, plannedIdent(met.arrRunway)},
        {"ALT", tl("IF DIVERTED"), inputs.alt, true, QString()},
    };
    for (const auto& r : rows) {
        if (!r.apt) continue;
        const StationWeather* st = wx.find(r.apt->icao);
        stations << stationWeatherLine(r.role, *r.apt, st, recommendedRunwayText(*r.apt, st, r.landing, minRwy, r.planned));
        if (st) reports += reportToolTip(*st);
        for (const QString& line : met.forecastLines(r.apt->icao)) {
            if (line.startsWith(r.when)) stations << "      " + line;
        }
    }
    show(m_wxStations, stations.isEmpty() ? QStringList{tl("Choose the departure and the arrival.")} : stations);
    m_wxStations->setToolTip(reports);

    QStringList hazards;
    const bool otherRoute = wx.route.isValid() && wx.route.routeKey != routeKeyOf(preview);
    if (otherRoute) {
        hazards << tl("The forecast is for the route before your change: fetch the weather again.");
    } else if (!wx.route.isValid()) {
        hazards << (wx.stations.isEmpty() ? tl("Not fetched.") : tl("No route forecast: X-Plane's forecast files are needed for the hazards."));
    } else if (met.routeHazards.isEmpty()) {
        hazards << tl("None along the planned path.");
    } else {
        for (const RouteHazard& h : met.routeHazards) {
            hazards << hazardLocationText(h, inputs.dep ? inputs.dep->icao : QString(), preview.proposedRoute.waypoints);
        }
    }
    show(m_wxHazards, hazards);

    int maxAltitude = 0;
    if (inputs.tables) {
        const QList<int> levels = inputs.tables->cruiseAltitudes();
        if (!levels.isEmpty()) maxAltitude = *std::max_element(levels.cbegin(), levels.cend());
    }
    const auto advice = recommendCruiseLevel(otherRoute ? RouteForecast{} : wx.route, met.path, met.initialBearing, maxAltitude);
    show(m_wxLevel, {advice ? levelAdviceText(*advice)
                            : (wx.route.isValid() && !otherRoute ? tl("No level: choose the departure and the arrival.")
                                                  : tl("Planned %1. A recommendation needs X-Plane's wind forecast.")
                                                        .arg(formatLevel(met.cruiseAltitudeFt)))});
}

void MissionDialog::showMission(const Mission& m) {
    const auto selectData = [](QComboBox* combo, const QVariant& value) {
        const int index = combo->findData(value);
        if (index >= 0) combo->setCurrentIndex(index);
    };
    selectChoice(m_type, m.flightType);
    selectData(m_status, static_cast<int>(m.status));
    m_title->setText(m.title);
    m_price->setValue(m.agreedPrice);
    selectData(m_depAirport, m.departureAirportId);
    selectData(m_arrAirport, m.arrivalAirportId);
    selectData(m_altAirport, m.alternateAirportId);
    const QDateTime dt = parseUtcDateTime(m.departureDateTimeUtc);
    if (dt.isValid()) m_etd->setDateTime(dt);
    selectData(m_aircraftCombo, m.aircraftId);
    if (m.estimatedFlightMinutes.has_value()) {
        m_eteOverride->setValue(*m.estimatedFlightMinutes);
    }
    m_paxModel->setPassengers(m.passengers);
    m_paxNotes->setText(m.passengerNotes);
    m_hasPayload->setChecked(m.payload.hasPayload);
    setPayloadEnabled(m.payload.hasPayload);
    m_payloadDesc->setText(m.payload.description);
    m_payloadWeight->setValue(shownLoad(m.payload.weightKg));

    const double paxBagSum = m_paxModel->totalBaggageKg();
    const bool matchesSum = (m.passengers.isEmpty() && m.payload.baggageWeightKg == 0) ||
                            (std::abs(m.payload.baggageWeightKg - paxBagSum) < 0.01);
    m_autoSumBaggage->setChecked(matchesSum);
    m_baggageWeight->setEnabled(!matchesSum);
    m_baggageWeight->setValue(shownLoad(m.payload.baggageWeightKg));
    m_specialHandling->setText(m.payload.specialHandling);
    if (!m.captainName.isEmpty()) m_captain->setEditText(m.captainName);
    m_firstOfficer->setEditText(m.firstOfficerName);
    m_depFbo->setText(m.departureFbo);
    m_arrFbo->setText(m.arrivalFbo);
    m_catering->setText(m.cateringNotes);
    m_groundTrans->setText(m.groundTransportNotes);
    m_opsNotes->setPlainText(m.operationalNotes);
}

// Offers the terminals of earlier missions while typing; a field left empty means the airport's own one
void MissionDialog::suggestTerminals(QLineEdit* field, const Airport* airport) {
    QStringList known = airport && m_controller ? knownTerminals(m_controller->data().missions, airport->id) : QStringList();
    const QString own = airport ? airport->fboName.trimmed() : QString();
    if (!own.isEmpty() && !known.contains(own, Qt::CaseInsensitive)) known.prepend(own);
    field->setPlaceholderText(own.isEmpty() ? QString() : own + tl(", if left empty"));
    auto* completer = new QCompleter(known, field);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    field->setCompleter(completer);
}

void MissionDialog::connectInputs() {
    suggestTerminals(m_depFbo, findAirport(m_depAirport->currentData().toString()));
    suggestTerminals(m_arrFbo, findAirport(m_arrAirport->currentData().toString()));
    connect(m_hasPayload, &QCheckBox::toggled, this, [this](bool on) {
        setPayloadEnabled(on);
        updateLiveSummary();
    });
    connect(m_autoSumBaggage, &QCheckBox::toggled, this, [this](bool autoOn) {
        m_baggageWeight->setEnabled(!autoOn);
        if (autoOn) syncBaggageFromPassengers();
        updateLiveSummary();
    });
    connect(m_depAirport, &QComboBox::currentIndexChanged, this, [this]() {
        const Airport* apt = findAirport(m_depAirport->currentData().toString());
        refillRunwayCombo(m_depRunway, apt, {}); // it was of another airport
        refillParkingCombo(m_depParking, apt, {});
        suggestTerminals(m_depFbo, apt);
        updateRouteBanner(); // a route is only for its own airports
        updateLiveSummary();
    });
    connect(m_arrAirport, &QComboBox::currentIndexChanged, this, [this]() {
        const Airport* apt = findAirport(m_arrAirport->currentData().toString());
        refillRunwayCombo(m_arrRunway, apt, {});
        refillParkingCombo(m_arrParking, apt, {});
        suggestTerminals(m_arrFbo, apt);
        updateRouteBanner(); // a route is only for its own airports
        updateLiveSummary();
    });
    connect(m_etd, &QDateTimeEdit::dateTimeChanged, this, &MissionDialog::updateLiveSummary); // forecast, other flights of the aircraft
    connect(m_depRunway, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_arrRunway, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_depSurface, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_arrSurface, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_altAirport, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_takeoffFlaps, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_landingFlaps, &QComboBox::currentIndexChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_antiIce, &QCheckBox::toggled, this, &MissionDialog::updateLiveSummary);
    connect(m_extraFuel, &QSpinBox::valueChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_aircraftCombo, &QComboBox::currentIndexChanged, this, [this]() {
        // A flap setting that the new aircraft does not have was of the one before.
        const PerformanceTables* tables = previewInputs(resultMission()).tables;
        const auto ifKnown = [](const QComboBox* combo, const QStringList& settings) {
            const QString chosen = combo->currentData().toString();
            return settings.contains(chosen) ? chosen : QString();
        };
        refillFlapCombos(tables, ifKnown(m_takeoffFlaps, tables ? tables->flapSettings() : QStringList()),
                         ifKnown(m_landingFlaps, tables ? tables->landingFlapSettings() : QStringList()));
        updateLiveSummary();
    });
    connect(m_eteOverride, &QSpinBox::valueChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_payloadWeight, &QSpinBox::valueChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_baggageWeight, &QSpinBox::valueChanged, this, &MissionDialog::updateLiveSummary);

    connect(m_paxModel, &PassengerTableModel::baggageTotalChanged, this, [this](double) {
        syncBaggageFromPassengers();
        updateLiveSummary();
    });
    connect(m_paxModel, &QAbstractItemModel::dataChanged, this, &MissionDialog::updateLiveSummary);
    connect(m_paxModel, &QAbstractItemModel::rowsInserted, this, &MissionDialog::updateLiveSummary);
    connect(m_paxModel, &QAbstractItemModel::rowsRemoved, this, &MissionDialog::updateLiveSummary);
}

QLayout* MissionDialog::buildFooter() {
    auto* footerRow = new QHBoxLayout();
    m_btnTables = new QPushButton(tl("Performance Tables..."), this);
    m_btnTables->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    m_btnTables->setVisible(false);
    connect(m_btnTables, &QPushButton::clicked, this, [this]() {
        const Mission preview = resultMission();
        const MissionInputs inputs = previewInputs(preview);
        if (!inputs.tables) return;
        PerformanceTablesDialog dlg(preview, inputs, computeMissionMetrics(preview, inputs), this);
        dlg.exec();
    });

    m_btnBack = new QPushButton(tl("< Back to Flight Details"), this);
    connect(m_btnBack, &QPushButton::clicked, this, [this]() { showPage(kDetailsPage); });
    m_btnNext = new QPushButton(tl("Go to Flight Planning >"), this);
    m_btnNext->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    m_btnNext->setToolTip(tl("The weather, the runways and the route, with a map of the flight"));
    connect(m_btnNext, &QPushButton::clicked, this, &MissionDialog::onGoToPlanning);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_btnGenerate = buttons->button(QDialogButtonBox::Save);
    m_btnGenerate->setText(tl("Generate Mission"));
    connect(buttons, &QDialogButtonBox::accepted, this, &MissionDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    buttons->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed); // next to the button before it
    footerRow->addWidget(m_btnBack);
    footerRow->addWidget(m_btnTables);
    footerRow->addStretch();
    footerRow->addWidget(m_btnNext);
    footerRow->addWidget(buttons);
    return footerRow;
}

// Wide enough for all columns and banners without horizontal scrolling, when the screen allows it.
void MissionDialog::sizeToContent(const QSize& content) {
    const QRect avail = screen()
        ? screen()->availableGeometry()
        : (QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1440, 900));
    const int idealW = std::max(1280, content.width() + 56);
    const int targetW = std::min(idealW, static_cast<int>(avail.width() * 0.92));
    const int targetH = std::min(std::max(780, content.height() + 120),
                                 static_cast<int>(avail.height() * 0.90));
    setMinimumWidth(std::min(980, targetW));
    resize(targetW, targetH);
}

const Airport* MissionDialog::findAirportByIcao(const QString& icao) const {
    for (const auto& a : m_airports) {
        if (a.icao.compare(icao, Qt::CaseInsensitive) == 0) return &a;
    }
    return nullptr;
}

int MissionDialog::ensureAirportInCombos(const RouteWaypoint& wp) {
    if (wp.ident.isEmpty()) return -1;
    if (const Airport* existing = findAirportByIcao(wp.ident)) {
        return m_depAirport->findData(existing->id);
    }

    // Not in the directory: keep it pending; it is saved only if the mission is saved with it.
    return addPendingAirport(DispatchController::airportFromLnmWaypoint(wp));
}

int MissionDialog::addPendingAirport(Airport created) {
    created.id = QString(kPendingAirportPrefix) + created.icao;
    m_pendingAirports.append(created);
    m_airports.append(created);

    const QString label = tl("%1 - %2 (%3) [NEW]").arg(created.icao, created.name, created.city);
    m_depAirport->addItem(label, created.id);
    m_arrAirport->addItem(label, created.id);
    m_altAirport->addItem(label, created.id);
    return m_depAirport->findData(created.id);
}

void MissionDialog::suggestAlternates() {
    const Mission preview = resultMission();
    const Airport *dep = findAirport(preview.departureAirportId), *arr = findAirport(preview.arrivalAirportId);
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    if (!arr) {
        menu.addAction(tl("Choose the arrival first"))->setEnabled(false);
        menu.exec(m_btnAlternates->mapToGlobal(QPoint(0, m_btnAlternates->height())));
        return;
    }
    NearbyRequest request;
    request.latitude = arr->latitude;
    request.longitude = arr->longitude;
    request.fromNm = 15.0;
    request.toNm = 250.0;
    request.count = 12;
    request.without = {arr->icao.toUpper()};
    if (dep) request.without << dep->icao.toUpper();
    const Aircraft* own = findAircraft(preview.aircraftId);
    QList<NearbyAirport> around = m_controller->airportsNear(request, own);
    badWeatherLast(around);
    const PerformanceTables* tables = own ? m_controller->performanceTablesFor(own) : nullptr;
    for (const NearbyAirport& a : around) {
        QString text = tl("%1  %2 NM, runway %3 ft").arg(a.field.icao).arg(std::lround(a.distanceNm)).arg(a.field.longestPavedFt);
        if (own) {
            const Aircraft ac = effectiveAircraft(*own, tables);
            const int nm = std::max(1, static_cast<int>(std::lround(a.distanceNm)));
            text += QString(", %1").arg(weightText(planAlternateLeg(ac, tables, nm, categoryFuel(ac.category).burnLph, preview.antiIce).fuelLbs));
        }
        if (!a.weather.metarRaw.isEmpty()) text += QString(", %1 %2").arg(a.weather.flightCategory, formatWind(a.weather));
        text += a.name.isEmpty() ? tl("  (new in the directory)") : "  " + a.name;
        QAction* action = menu.addAction(text);
        action->setToolTip(reportToolTip(a.weather));
        connect(action, &QAction::triggered, this, [this, a]() {
            QString id = a.airportId;
            if (const Airport* known = findAirportByIcao(a.field.icao)) id = known->id;
            if (id.isEmpty()) {
                const Airport created = airportFromField(a.field, tl("as an alternate"));
                addPendingAirport(created);
                id = QString(kPendingAirportPrefix) + created.icao;
            }
            m_altAirport->setCurrentIndex(m_altAirport->findData(id));
        });
    }
    if (around.isEmpty()) menu.addAction(tl("None within 250 NM with a runway that is long enough"))->setEnabled(false);
    if (!m_controller->hasRunwayCache()) menu.addAction(tl("Only from your directory: the runway list is not downloaded yet"))->setEnabled(false);
    menu.exec(m_btnAlternates->mapToGlobal(QPoint(0, m_btnAlternates->height())));
}

// The surfaces the aircraft file knows. A surface that was chosen stays, also when the aircraft has no such figures.
void MissionDialog::refillSurfaceCombos(const PerformanceTables* tables, const QString& departure, const QString& arrival) {
    const auto refill = [&](QComboBox* combo, const QString& phase, const QString& keep) {
        QStringList names = tables ? tables->runwaySurfaces(phase) : QStringList{kDryRunway, kWetRunway};
        if (!keep.isEmpty() && !names.contains(keep, Qt::CaseInsensitive)) names << keep;
        QStringList shown;
        for (int i = 1; i < combo->count(); ++i) shown << combo->itemData(i).toString();
        if (shown == names && combo->currentData().toString() == keep) return;
        const QSignalBlocker quiet(combo);
        combo->clear();
        combo->addItem("Auto", QString());
        for (const QString& name : names) combo->addItem(shownSurface(name), name);
        combo->setCurrentIndex(std::max(0, static_cast<int>(combo->findData(keep, Qt::UserRole, Qt::MatchFixedString))));
    };
    refill(m_depSurface, "takeoff", departure);
    refill(m_arrSurface, "landing", arrival);
}

// The flap settings of the aircraft file. One that was chosen stays, also when the file does not have it any more.
void MissionDialog::refillFlapCombos(const PerformanceTables* tables, const QString& takeoff, const QString& landing) {
    const auto refill = [](QComboBox* combo, QStringList names, const QString& keep) {
        const QString standard = names.isEmpty() ? QString("Standard") : QString("Standard (%1)").arg(names.first());
        if (!keep.isEmpty() && !names.contains(keep)) names << keep;
        QStringList shown;
        for (int i = 1; i < combo->count(); ++i) shown << combo->itemData(i).toString();
        if (combo->count() > 0 && combo->itemText(0) == standard && shown == names && combo->currentData().toString() == keep) return;
        const QSignalBlocker quiet(combo);
        combo->clear();
        combo->addItem(standard, QString());
        for (const QString& name : names) combo->addItem(name, name);
        combo->setCurrentIndex(std::max(0, static_cast<int>(combo->findData(keep))));
        combo->setEnabled(!names.isEmpty());
    };
    refill(m_takeoffFlaps, tables ? tables->flapSettings() : QStringList(), takeoff);
    refill(m_landingFlaps, tables ? tables->landingFlapSettings() : QStringList(), landing);
}

void MissionDialog::refillRunwayCombo(QComboBox* combo, const Airport* apt, const QString& keepIdent) {
    if (!combo) return;
    const QString keep = normalizeRunwayIdent(keepIdent);
    combo->blockSignals(true);
    combo->clear();
    combo->addItem("Auto", QString());
    if (apt) {
        for (const RunwayEnd& e : runwayEnds(*apt)) {
            combo->addItem(runwayEndLabel(e), e.ident);
        }
    }
    int idx = 0;
    if (!keep.isEmpty()) {
        idx = combo->findData(keep);
        if (idx < 0) {
            combo->addItem(tl("%1  (not in runway data)").arg(keep), keep);
            idx = combo->count() - 1;
        }
    }
    combo->setCurrentIndex(idx);
    combo->setEnabled(apt != nullptr);
    combo->blockSignals(false);
}

void MissionDialog::refillParkingCombo(QComboBox* combo, const Airport* apt, const QString& keepName) {
    if (!combo) return;
    const QString keep = keepName.trimmed();
    combo->blockSignals(true);
    combo->clear();
    combo->addItem(anyStand(), QString());
    if (apt) {
        for (const ParkingSpot& sp : apt->parkingSpots) {
            QString desc = sp.name;
            QStringList tags;
            if (!sp.type.isEmpty()) tags << sp.type;
            if (!sp.sizeCode.isEmpty()) tags << ("Cat " + sp.sizeCode);
            tags << QString("%1T").arg(static_cast<int>(std::lround(sp.headingTrueDeg)), 3, 10, QChar('0'));
            desc += "  (" + tags.join(", ") + ")";
            combo->addItem(desc, sp.name);
        }
    }
    int idx = 0;
    if (!keep.isEmpty()) {
        for (int i = 1; i < combo->count(); ++i) {
            if (combo->itemData(i).toString().compare(keep, Qt::CaseInsensitive) == 0) {
                idx = i;
                break;
            }
        }
        if (idx == 0) {
            combo->addItem(keep, keep);
            idx = combo->count() - 1;
        }
    }
    combo->setCurrentIndex(idx);
    combo->setEnabled(apt != nullptr);
    combo->blockSignals(false);
}

void MissionDialog::onLoadXPlaneParkingForMission() {
    if (!m_controller) return;
    const QString depId = m_depAirport->currentData().toString();
    const QString arrId = m_arrAirport->currentData().toString();
    int totalSpots = 0;
    int updatedCount = 0;
    QString lastErr;

    auto loadFor = [&](const QString& id) {
        if (id.isEmpty()) return;
        const ParkingImportResult res = m_controller->importXPlaneParkingSpots(id);
        if (!res.ok) {
            if (!res.error.isEmpty()) lastErr = res.error;
            return;
        }
        totalSpots += res.spots;
        updatedCount += res.airportsUpdated;
    };

    loadFor(depId);
    if (arrId != depId) loadFor(arrId);

    // Refresh local airport snapshots so dropdowns immediately show imported stands.
    m_airports = m_controller->data().airports;
    m_airports.append(m_pendingAirports);

    const QString keepDep = m_depParking->currentData().toString().isEmpty()
        ? m_depParking->currentText().trimmed() : m_depParking->currentData().toString();
    const QString keepArr = m_arrParking->currentData().toString().isEmpty()
        ? m_arrParking->currentText().trimmed() : m_arrParking->currentData().toString();
    refillParkingCombo(m_depParking, findAirport(depId),
                       isAnyStandText(keepDep) ? QString() : keepDep);
    refillParkingCombo(m_arrParking, findAirport(arrId),
                       isAnyStandText(keepArr) ? QString() : keepArr);

    if (totalSpots > 0) {
        QMessageBox::information(this, tl("X-Plane Parking Stands"),
                                 tl("Loaded %1 parking stand(s) across %2 airport(s).").arg(totalSpots).arg(updatedCount));
    } else {
        QMessageBox::warning(this, tl("X-Plane Parking Stands"),
                             lastErr.isEmpty() ? tl("No parking stands found in X-Plane apt.dat for the selected airports.") : lastErr);
    }
}

void MissionDialog::compareTimes() {
    const Mission preview = resultMission();
    const MissionInputs inputs = previewInputs(preview);
    DepartureTimesDialog dlg(preview, inputs.dep, inputs.arr, [this](const Mission& m) {
        MissionMetrics met = computeMissionMetrics(m, previewInputs(m));
        if (m_controller) met.alerts += m_controller->scheduleAlerts(m, met.etaUtc);
        return met;
    }, this);
    if (dlg.exec() == QDialog::Accepted && dlg.chosenTime().isValid()) m_etd->setDateTime(dlg.chosenTime());
}

MissionInputs MissionDialog::previewInputs(const Mission& m) const {
    MissionInputs in;
    in.dep = findAirport(m.departureAirportId);
    in.arr = findAirport(m.arrivalAirportId);
    in.alt = findAirport(m.alternateAirportId);
    in.ac = findAircraft(m.aircraftId);
    if (in.ac && m_controller) {
        in.maintenance = m_controller->maintenanceFor(in.ac->id);
        in.usedBefore = m_controller->usedBefore(m);
        in.tables = m_controller->performanceTablesFor(in.ac);
        in.burnCorrectionPct = in.ac->burnCorrectionPct;
        in.landingFactor = m_controller->data().settings.landingFactor;
    }
    if (m_controller) {
        in.minimums = m_controller->data().settings.minimums;
        in.inTanks = fuelInTanksBefore(m_controller->data().missions, m);
    }
    applyNotices(in, m);
    return in;
}

void MissionDialog::onLoadLnmPlan() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        tl("Open Little Navmap Flight Plan"),
        QString{},
        tl("Little Navmap Flight Plan (*.lnmpln *.xml);;All Files (*)"));
    if (path.isEmpty()) return;

    QString err;
    const auto parsed = loadLnmPlanFile(path, &err);
    if (!parsed) {
        QMessageBox::warning(this, tl("Flight Plan Load Failed"), err);
        return;
    }

    m_proposedRoute = parsed->route;

    if (parsed->departureAirport.has_value()) {
        const int idx = ensureAirportInCombos(*parsed->departureAirport);
        if (idx >= 0) m_depAirport->setCurrentIndex(idx);
    }
    if (parsed->destinationAirport.has_value()) {
        const int idx = ensureAirportInCombos(*parsed->destinationAirport);
        if (idx >= 0) m_arrAirport->setCurrentIndex(idx);
    }
    if (parsed->alternateAirport.has_value()) {
        const int depIdx = ensureAirportInCombos(*parsed->alternateAirport);
        if (depIdx >= 0) {
            const QString altId = m_depAirport->itemData(depIdx).toString();
            const int altIdx = m_altAirport->findData(altId);
            if (altIdx >= 0) m_altAirport->setCurrentIndex(altIdx);
        }
    }

    updateRouteBanner();
    updateLiveSummary();
}

void MissionDialog::takeOwnRoute(const QString& typed) {
    const Mission preview = resultMission();
    const MissionInputs inputs = previewInputs(preview);
    if (!m_controller || !inputs.dep || !inputs.arr || inputs.dep->id == inputs.arr->id) {
        QMessageBox::information(this, "Route", tl("Choose two different airports first."));
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor); // the navigation data is read the first time
    QString error;
    const auto route = m_controller->routeFor(preview, *inputs.dep, *inputs.arr, computeMissionMetrics(preview, inputs), typed, &error);
    QGuiApplication::restoreOverrideCursor();
    if (!route) {
        QMessageBox::warning(this, "Route", error);
        return;
    }
    m_proposedRoute = *route;
    updateRouteBanner();
    updateLiveSummary();
}

bool MissionDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_routeText && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (!m_routeText->text().trimmed().isEmpty()) takeOwnRoute(m_routeText->text().trimmed());
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void MissionDialog::onClearLnmPlan() {
    m_proposedRoute = ProposedRoute{};
    updateRouteBanner();
    updateLiveSummary();
}

bool MissionDialog::saveInPlace() {
    if (!m_controller) return false;
    const QString code = m_code->text().trimmed().toUpper();
    if (code.isEmpty() || m_controller->isMissionCodeTaken(code, m_existingId) ||
        m_depAirport->currentData().toString().isEmpty() || m_arrAirport->currentData().toString().isEmpty()) {
        QMessageBox::information(this, tl("Weather"), tl("Fill in a free mission code, the departure and the arrival first."));
        return false;
    }
    QString err;
    const auto saved = m_controller->saveMissionWithAirports(resultMission(), m_pendingAirports, &err);
    if (!saved) {
        QMessageBox::warning(this, tl("Mission Not Saved"), err);
        return false;
    }
    // Airports from a flight plan are in the directory now, under their own ids
    if (!m_pendingAirports.isEmpty()) {
        m_airports = m_controller->data().airports;
        for (QComboBox* combo : {m_depAirport, m_arrAirport, m_altAirport}) {
            for (int i = 0; i < combo->count(); ++i) {
                const QString id = combo->itemData(i).toString();
                if (!id.startsWith(kPendingAirportPrefix)) continue;
                if (const Airport* a = findAirportByIcao(id.mid(QString(kPendingAirportPrefix).size()))) combo->setItemData(i, a->id);
            }
        }
        m_pendingAirports.clear();
    }
    m_initial = *saved;
    m_existingId = saved->id;
    return true;
}

void MissionDialog::onFetchWeather() { fetchWeatherFrom(false); }
void MissionDialog::onFetchRealWorldWeather() { fetchWeatherFrom(true); }

void MissionDialog::fetchWeatherFrom(bool realWorld) {
    if (!saveInPlace()) return;
    const QString id = m_existingId;
    m_btnWxXPlane->setEnabled(false);
    m_btnWxReal->setEnabled(false);
    m_wxStatus->setVisible(true);
    m_wxStatus->setText(realWorld ? tl("Fetching the real-world weather...") : tl("Fetching X-Plane's weather..."));
    m_wxStatus->setToolTip({});
    auto* ctx = new QObject(this); // one answer, then the connections go
    const auto done = [this, ctx, id](const QString& missionId, const QString& text) {
        if (missionId != id) return;
        ctx->deleteLater();
        m_btnWxXPlane->setEnabled(true);
        m_btnWxReal->setEnabled(true);
        if (const auto m = m_controller->findMission(id)) m_initial->weather = m->weather;
        m_wxStatus->setText(text);
        m_wxStatus->setToolTip(text);
        updateLiveSummary();
    };
    connect(m_controller, &DispatchController::weatherUpdated, ctx, [done](const QString& missionId, const QString& note) {
        done(missionId, tl("Weather fetched%1.").arg(note.isEmpty() ? QString() : tl(": ") + note));
    });
    connect(m_controller, &DispatchController::weatherFailed, ctx, [done](const QString& missionId, const QString& error) {
        done(missionId, tl("Weather not fetched: ") + error);
    });
    if (realWorld) m_controller->fetchRealWorldWeather(id);
    else m_controller->fetchWeather(id);
}

void MissionDialog::showPlanState(const QString& text) {
    m_planState->setText(text);
    m_planState->setVisible(!text.isEmpty());
}

void MissionDialog::onPlanInLittleNavmap() {
    if (!m_controller) return;
    const Mission preview = resultMission();
    const MissionInputs inputs = previewInputs(preview);
    const MissionMetrics met = computeMissionMetrics(preview, inputs);
    const QString route = littleNavmapRouteDescription(preview, inputs.dep, inputs.arr, &met);
    if (openInLittleNavmap(this, m_controller, route, tl("Choose the departure and the arrival first."))) {
        showPlanState("Little Navmap: " + route + tl(". Save the plan there, then Open LNM Flight Plan."));
    }
}

void MissionDialog::onPlanInSimBrief() {
    const Mission preview = resultMission();
    const MissionInputs inputs = previewInputs(preview);
    const MissionMetrics met = computeMissionMetrics(preview, inputs);
    QString error;
    const QUrl url = simBriefDispatchUrl(simBriefRequestFor(preview, inputs.dep, inputs.arr, inputs.alt, inputs.ac, &met), &error);
    openInSimBrief(this, url, error);
}

void MissionDialog::onGetSimBriefPlan() {
    if (!m_controller) return;
    const QString pilot = askSimBriefPilot(this, m_controller);
    if (pilot.isEmpty()) return;
    showPlanState(tl("Fetching your SimBrief plan..."));
    QPointer<MissionDialog> self(this);
    m_controller->fetchLatestSimBriefPlan(pilot, [self](const std::optional<SimBriefPlan>& plan, const QString& error) {
        if (!self) return;
        if (!plan) {
            self->showPlanState({});
            QMessageBox::warning(self, "SimBrief", error);
            return;
        }
        self->applySimBriefPlan(*plan);
    });
}

void MissionDialog::selectRunway(QComboBox* combo, const QString& ident) {
    const QString r = normalizeRunwayIdent(ident);
    if (r.isEmpty()) return;
    int idx = combo->findData(r);
    if (idx < 0) {
        combo->addItem(tl("%1  (not in runway data)").arg(r), r);
        idx = combo->count() - 1;
    }
    combo->setCurrentIndex(idx);
}

void MissionDialog::applySimBriefPlan(const SimBriefPlan& plan) {
    const auto icaoOf = [this](QComboBox* combo) {
        const Airport* a = findAirport(combo->currentData().toString());
        return a ? a->icao.toUpper() : QString("----");
    };
    const QString planDep = plan.plan.departureAirport ? plan.plan.departureAirport->ident.toUpper() : QString();
    const QString planArr = plan.plan.destinationAirport ? plan.plan.destinationAirport->ident.toUpper() : QString();
    if (planDep != icaoOf(m_depAirport) || planArr != icaoOf(m_arrAirport)) {
        showPlanState({});
        QMessageBox::warning(this, "SimBrief",
                             tl("Your latest SimBrief plan is %1 to %2, but this mission is %3 to %4.\n"
                                     "Generate the plan for this mission in SimBrief first.")
                                 .arg(planDep, planArr, icaoOf(m_depAirport), icaoOf(m_arrAirport)));
        return;
    }
    m_proposedRoute = plan.plan.route;
    if (m_controller && m_controller->addNotices(plan.notices) > 0) {
        for (Airport& a : m_airports) {
            if (const Airport* now = m_controller->findAirport(a.id)) a.notices = now->notices;
        }
    }
    if (plan.plan.alternateAirport) {
        const int depIdx = ensureAirportInCombos(*plan.plan.alternateAirport);
        if (depIdx >= 0) {
            const int altIdx = m_altAirport->findData(m_depAirport->itemData(depIdx).toString());
            if (altIdx >= 0) m_altAirport->setCurrentIndex(altIdx);
        }
    }
    const QDateTime etd = QDateTime::fromString(plan.departureTimeUtc, "yyyy-MM-ddTHH:mm");
    if (etd.isValid()) m_etd->setDateTime(QDateTime(etd.date(), etd.time(), QTimeZone::utc()));
    selectRunway(m_depRunway, plan.plan.route.departureRunway);
    selectRunway(m_arrRunway, plan.plan.route.destinationRunway);
    QStringList lines = m_opsNotes->toPlainText().split('\n');
    lines.removeIf([](const QString& l) { return l.startsWith("SIMBRIEF"); });
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    lines << plan.summary();
    m_opsNotes->setPlainText(lines.join('\n').trimmed());
    updateRouteBanner();
    updateLiveSummary();
    showPlanState(tl("SimBrief plan taken: %1 NM.").arg(plan.plan.route.routeDistanceNm));
}

void MissionDialog::updateRouteBanner() {
    if (!m_routeSummary || !m_btnClearLnm) return;
    m_routeText->setText(m_proposedRoute.hasRoute ? m_proposedRoute.routeString : QString());
    if (!m_proposedRoute.hasRoute) {
        m_btnClearLnm->setEnabled(false);
        m_routeSummary->setText(tl("No route attached (straight line between the airports)."));
        m_routeSummary->setStyleSheet(themed("background:#ffffff; color:#000000; font-family:'Courier New',monospace; font-size:12px; padding:2px 6px;"));
        return;
    }
    m_btnClearLnm->setEnabled(true);
    const QString fl = m_proposedRoute.cruisingAltFt >= 10000
        ? QString("FL%1").arg(m_proposedRoute.cruisingAltFt / 100)
        : (m_proposedRoute.cruisingAltFt > 0 ? QString("%1 ft").arg(m_proposedRoute.cruisingAltFt) : "");
    const QString summary = QString("[%1%2 | %3 NM | %4 wpts] %5")
                                .arg(m_proposedRoute.flightRules,
                                     fl.isEmpty() ? "" : " " + fl)
                                .arg(m_proposedRoute.routeDistanceNm)
                                .arg(m_proposedRoute.waypoints.size())
                                .arg(m_proposedRoute.routeString);
    m_routeSummary->setText(summary);
    m_routeSummary->setToolTip(
        (m_proposedRoute.sourceFilePath.isEmpty() ? "" : m_proposedRoute.sourceFilePath + "\n") +
        m_proposedRoute.routeString);
    const bool fits = routeFitsAirports(m_proposedRoute, findAirport(m_depAirport->currentData().toString()),
                                        findAirport(m_arrAirport->currentData().toString()));
    if (!fits) m_routeSummary->setText(tl("FOR OTHER AIRPORTS, NOT USED: ") + summary);
    m_routeSummary->setStyleSheet(themed(QString("background:%1; color:%2; font-family:'Courier New',monospace; font-size:12px; font-weight:bold; padding:2px 6px;")
                                      .arg(fits ? "#eef5ff" : "#ffe4e4", fits ? "#0a246a" : "#900000")));
}

void MissionDialog::addPassengerRow() {
    m_paxModel->addPassenger();
    const int lastRow = m_paxModel->rowCount() - 1;
    if (lastRow >= 0) {
        const QModelIndex idx = m_paxModel->index(lastRow, PassengerTableModel::ColName);
        m_paxView->setCurrentIndex(idx);
        m_paxView->edit(idx);
    }
}

void MissionDialog::addRandomPassenger() {
    m_paxModel->addRandomPassenger();
    const int lastRow = m_paxModel->rowCount() - 1;
    if (lastRow >= 0) {
        m_paxView->selectRow(lastRow);
    }
}

void MissionDialog::importPassengers() {
    const QString path = QFileDialog::getOpenFileName(this, tl("Import Passenger List"), QString{}, tl("Passenger lists (*.csv *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile file(path);
    QString error;
    QList<Passenger> passengers;
    if (file.open(QIODevice::ReadOnly)) passengers = parsePassengerCsv(file.read(2 * 1024 * 1024), &error);
    else error = file.errorString();
    if (passengers.isEmpty()) {
        QMessageBox::warning(this, tl("Passengers Not Imported"), error);
        return;
    }
    for (const Passenger& p : passengers) m_paxModel->addPassenger(p);
}

void MissionDialog::removeSelectedPassengerRow() {
    const QModelIndex idx = m_paxView->currentIndex();
    if (idx.isValid()) {
        m_paxModel->removePassenger(idx.row());
    }
}

void MissionDialog::syncBaggageFromPassengers() {
    if (!m_autoSumBaggage || !m_autoSumBaggage->isChecked() || !m_baggageWeight || !m_paxModel) return;
    m_baggageWeight->blockSignals(true);
    m_baggageWeight->setValue(shownLoad(m_paxModel->totalBaggageKg()));
    m_baggageWeight->blockSignals(false);
}

void MissionDialog::randomizeDispatchDetails() {
    static const QStringList kFboBrands = {
        "Signature Aviation", "Jet Aviation", "ExecuJet", "Universal Aviation",
        "Swissport Executive", "Sky Valet", "Jetex VIP Terminal",
        "Tag Aviation Handling", "General Aviation Terminal", "AviaPartner Executive"
    };
    static const QStringList kCatering = {
        tl("Artisan pastry basket, espresso service, still & sparkling mineral water."),
        tl("Cold Mediterranean mezze platter, fresh fruit, chilled white wine."),
        tl("Club sandwiches, seasonal salad, Nespresso selection, assorted soft drinks."),
        tl("French breakfast tray, fresh orange juice, gluten-free option included."),
        tl("Light executive snacks, dark chocolate, sparkling water, hot tea service."),
        tl("Sushi & sashimi assortment, chilled champagne, still water."),
        tl("Charcuterie & artisan cheese board, warm sourdough, espresso prior to descent."),
        tl("Minimal crew refreshments only -- short turnaround sector."),
        tl("Vegetarian tapas selection, cold-pressed juices, herbal tea service.")
    };
    static const QStringList kGroundTrans = {
        tl("Black Mercedes V-Class confirmed airside on apron 15 min prior to arrival."),
        tl("Chauffeured Mercedes S-Class waiting at VIP FBO lounge entrance."),
        tl("Two executive sedans booked via arrival FBO concierge (ramp access cleared)."),
        tl("VIP tarmac transfer van coordinated with customs & immigration."),
        tl("Private helicopter shuttle standing by at GA helipad for city transfer."),
        tl("BMW 7-Series chauffeur service confirmed -- driver contact on handling sheet."),
        tl("Client private vehicle cleared for direct airside pickup at Stand."),
        tl("Bonded ground courier van scheduled airside for rapid cargo handoff.")
    };
    static const QStringList kOpsNotes = {
        tl("PPR & airport slot confirmed. Single-pilot IFR ops -- verify arrival ATIS and alternates."),
        tl("GPU & fuel truck ordered 45 min prior to ETD. Monitor en-route icing levels."),
        tl("Customs & immigration pre-cleared through arrival FBO. Expect tight turnaround."),
        tl("Verify NOTAMs for taxiway closures and noise abatement departure procedure."),
        tl("High traffic expected at arrival -- plan 45 min holding fuel and alternate routing."),
        tl("Overnight hangarage requested at destination FBO; confirm towbar availability."),
        tl("Verify crosswind & runway surface condition prior to top of descent."),
        tl("Direct ramp boarding approved; confirm passenger passport scan at FBO desk."),
        tl("Check Eurocontrol/ATC CTOT slot window 30 min prior to engine start.")
    };

    auto* rng = QRandomGenerator::global();
    const Airport* dep = findAirport(m_depAirport->currentData().toString());
    const Airport* arr = findAirport(m_arrAirport->currentData().toString());

    auto pickFbo = [&](const Airport* apt) -> QString {
        const int stand = 1 + rng->bounded(14);
        if (apt && !apt->fboName.isEmpty() && rng->bounded(100) < 65) {
            return tl("%1 (Stand %2)").arg(apt->fboName).arg(stand);
        }
        const QString& brand = kFboBrands[rng->bounded(kFboBrands.size())];
        const QString code = apt ? apt->icao : "GA";
        return tl("%1 %2 (Apron %3)").arg(brand, code).arg(stand);
    };

    m_depFbo->setText(pickFbo(dep));
    m_arrFbo->setText(pickFbo(arr));
    m_catering->setText(kCatering[rng->bounded(kCatering.size())]);
    m_groundTrans->setText(kGroundTrans[rng->bounded(kGroundTrans.size())]);

    QString ops = kOpsNotes[rng->bounded(kOpsNotes.size())];
    if (dep && arr) {
        ops = QString("[%1 -> %2] %3").arg(dep->icao, arr->icao, ops);
    }
    m_opsNotes->setPlainText(ops);
}

const Airport* MissionDialog::findAirport(const QString& id) const {
    for (const auto& a : m_airports) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

const Aircraft* MissionDialog::findAircraft(const QString& id) const {
    for (const auto& ac : m_aircraft) {
        if (ac.id == id) return &ac;
    }
    return nullptr;
}

void MissionDialog::showFuel(const MissionMetrics& met, const Airport* alt) {
    const FuelPlan& f = met.fuel;
    for (QLabel* l : {m_fuelBasis, m_fuelParts, m_uplift, m_towLine}) l->setVisible(f.available);
    const QString plain = kInfoStyle, red = plain + " color:#900000;", bold = " font-weight:bold;";
    if (!f.available) {
        m_fuelTotal->setText(tl("Choose the airports and an aircraft to work out the fuel."));
        m_fuelTotal->setStyleSheet(themed(plain));
        return;
    }
    const QString routing = describeRouting(f.routing);
    m_fuelBasis->setText((met.distanceFromRoute
                              ? tl("DISTANCE: %1 NM of the route").arg(met.distanceNm)
                              : tl("NO ROUTE YET: %1 NM in a straight line. Find a route above for the real distance").arg(met.distanceNm)) +
                         (routing.isEmpty() ? QString(".") : tl(". ADDED: ") + routing + "."));
    m_fuelBasis->setStyleSheet(themed(met.distanceFromRoute ? plain : red));

    m_fuelTotal->setText(tl("FUEL TO LOAD: %1, ~%2%3").arg(weightInBothUnits(f.totalRequiredLbs).toUpper()).arg(volumeText(f.totalRequiredGal).toUpper()).arg(f.isCategoryEstimate ? tl("  ESTIMATE FOR THE CATEGORY") : ""));
    m_fuelTotal->setStyleSheet(themed((f.marginLbs < 0 || f.isCategoryEstimate ? red : plain) + bold));
    m_fuelTotal->setToolTip(f.isCategoryEstimate ? tl("The aircraft has no aircraft file with climb, cruise and descent tables.") : QString());
    QStringList parts{tl("TAXI %1").arg(shownWeight(f.taxiFuelLbs)), tl("TRIP %1").arg(shownWeight(f.tripFuelLbs)),
                      tl("CONTINGENCY %1").arg(shownWeight(f.contingencyFuelLbs))};
    if (alt) parts << tl("ALTERNATE %1 %2 (%3 NM)").arg(alt->icao).arg(shownWeight(f.alternateFuelLbs)).arg(met.alternateDistanceNm);
    parts << tl("RESERVE %1").arg(shownWeight(f.reserveFuelLbs));
    if (f.extraFuelLbs > 0) parts << tl("EXTRA %1").arg(shownWeight(f.extraFuelLbs));
    m_fuelParts->setText(parts.join(" + ") + tl("  |  TANKS %1, %2 %3").arg(shownWeight(f.usableFuelLbs)).arg(weightText(std::abs(f.marginLbs)).toUpper()).arg(f.marginLbs < 0 ? tl("TOO SMALL") : tl("FREE")));
    m_fuelParts->setStyleSheet(themed(f.marginLbs < 0 ? red : plain));

    const QString uplift = describeUplift(f);
    m_uplift->setVisible(!uplift.isEmpty());
    m_uplift->setText(tl("REFUEL: ") + uplift.toUpper() + ".");

    m_towLine->setVisible(f.estimatedTowLbs > 0);
    const int margin = f.mtowLbs - f.estimatedTowLbs;
    m_towLine->setText(tl("TAKEOFF WEIGHT: %1  |  MTOW %2, MARGIN %3").arg(weightInBothUnits(f.estimatedTowLbs).toUpper()).arg(shownWeight(f.mtowLbs)).arg(weightText(margin).toUpper()));
    m_towLine->setStyleSheet(themed(f.mtowLbs > 0 && margin < 0 ? red + bold : plain));
}

void MissionDialog::updateLiveSummary() {
    if (!m_opsNotes || !m_summaryBanner) return;
    const Mission preview = resultMission();
    const MissionInputs inputs = previewInputs(preview);
    const Airport* dep = inputs.dep;
    const Airport* arr = inputs.arr;
    const Airport* alt = inputs.alt;
    const std::optional<Aircraft> resolvedAc = effectiveAircraft(inputs.ac, inputs.tables);
    const Aircraft* ac = resolvedAc ? &*resolvedAc : nullptr;
    if (m_btnTables) m_btnTables->setVisible(inputs.tables != nullptr);
    refillSurfaceCombos(inputs.tables, preview.departureSurface, preview.arrivalSurface);
    refillFlapCombos(inputs.tables, preview.takeoffFlaps, preview.landingFlaps);
    const MissionMetrics met = computeMissionMetrics(preview, inputs);
    updateWeatherSection(preview, inputs, met);
    updateMap(preview, inputs, met);

    const auto performanceText = [&met]() -> QString {
        QStringList parts;
        if (met.takeoff && met.takeoff->valid) {
            parts << (met.takeoff->exceedsLimit ? tl("T/O NO FIGURE") : tl("T/O %1 FT").arg(met.takeoff->fieldLengthFt));
        }
        if (met.landing && met.landing->valid) {
            parts << (met.landing->hasFigures()
                          ? tl("LDG %1 FT, PLAN %2 FT").arg(met.landing->distanceFt).arg(met.landing->planningDistanceFt)
                          : tl("LDG NO FIGURE"));
        }
        if (!met.takeoffLimits.isEmpty()) {
            parts << QString("MAX TOW %1 (%2)").arg(weightText(met.takeoffLimits.first().lbs).toUpper()).arg(met.takeoffLimits.first().reason);
        }
        return parts.join("  |  ");
    };
    m_performanceInfo->setText(performanceText());
    const bool noFit = (met.takeoff && met.takeoff->valid && (met.takeoff->exceedsLimit || met.takeoff->runwayMarginFt < 0)) ||
                       (met.landing && met.landing->valid && (!met.landing->hasFigures() || met.landing->tooLong()));
    m_performanceInfo->setStyleSheet(themed(QString("font-family:'Courier New',monospace; font-size:12px; color:%1;").arg(noFit ? "#900000" : "#000000")));

    QStringList local;
    if (dep) local << dep->icao + " " + localTimesText(localTimes(*dep, parseUtcDateTime(preview.departureDateTimeUtc)));
    if (arr && met.etaUtc.isValid()) local << arr->icao + " " + localTimesText(localTimes(*arr, met.etaUtc));
    m_localTimes->setText(tl("LOCAL: ") + local.join("  |  "));

    if (m_runwayInfo) {
        m_runwayInfo->setText(tl("DEP %1 %2  |  ARR %3 %4")
                                  .arg(met.depRunway.label(), formatWindComponents(met.depRunway),
                                       met.arrRunway.label(), formatWindComponents(met.arrRunway)));
    }

    m_summaryBanner->setText(
        tl("ROUTE: %1 -> %2%3  |  %4 NM  |  ETE: %5  |  PAX: %6  |  LOAD: %7  |  REQ FUEL: %8")
            .arg(dep ? dep->icao : "----",
                 arr ? arr->icao : "----",
                 alt ? tl(" (ALT %1 +%2 NM)").arg(alt->icao).arg(met.alternateDistanceNm) : "")
            .arg(met.distanceNm)
            .arg(formatDuration(met.estimatedMinutes))
            .arg(met.paxCount)
            .arg(loadText(met.totalLoadKg).toUpper())
            .arg(!met.fuel.available ? tl("TBD")
                 : !met.distanceFromRoute && m_pages->currentIndex() == kDetailsPage ? tl("IN STEP 2, WITH THE ROUTE")
                 : weightInBothUnits(met.fuel.totalRequiredLbs).toUpper()));

    m_loadLine->setText(tl("LOAD: %1 PAX (%2) + Baggage (%3) + Cargo (%4) = %5%6. The fuel follows in step 2, with the route.")
                            .arg(met.paxCount).arg(loadText(met.estimatedPaxWeightKg), loadText(met.baggageWeightKg), loadText(met.cargoWeightKg))
                            .arg(loadInBothUnits(met.totalLoadKg))
                            .arg(ac ? " / Max " + loadText(ac->maxPayloadKg) : ""));
    showFuel(met, alt);
    if (m_moneyLine) {
        const EconomySettings& economy = m_controller->data().settings.economy;
        const auto money = plannedMoney(economy, preview, inputs, met);
        QString text = money ? tl("MONEY: ") + describeMoney(*money, economy.currency) + "." : QString();
        if (const auto offer = tankeringOffer(economy, inputs, met)) {
            text += tl(" Fuel costs less at %1 than at %2: up to %3 more on board save about %4.").arg(dep->icao, arr->icao).arg(weightText(offer->extraLbs)).arg(moneyText(offer->saving, economy.currency));
        }
        m_moneyLine->setText(text);
        m_moneyLine->setVisible(!text.isEmpty());
    }

    if (m_wbLine) {
        if (!met.wb.available) {
            m_wbLine->setText(ac ? tl("W&B: no basic empty weight / MTOW for this aircraft (Fleet > Edit > Weight & Balance).")
                                 : tl("W&B: select an aircraft."));
            m_wbLine->setStyleSheet(themed("color:#444444;"));
        } else {
            auto cond = [](const WbCondition& c, const QString& tag) {
                QString t = QString("%1 %2").arg(tag).arg(shownWeight(c.weightLbs));
                if (c.limitLbs > 0) t += QString("/%1").arg(shownWeight(c.limitLbs));
                if (c.overWeight()) t += tl(" OVER");
                if (c.cgArmIn) t += QString(" CG %1%2").arg(*c.cgArmIn, 0, 'f', 1).arg(c.cgOutOfLimits() ? tl(" OUT") : "");
                return t;
            };
            const bool bad = met.wb.zeroFuel.overWeight() || met.wb.ramp.overWeight() || met.wb.takeoff.overWeight() ||
                             met.wb.landing.overWeight() || met.wb.zeroFuel.cgOutOfLimits() ||
                             met.wb.takeoff.cgOutOfLimits() || met.wb.landing.cgOutOfLimits();
            m_wbLine->setText(tl("W&B (%6): %1  |  %2  |  %3  |  %4%5")
                                  .arg(cond(met.wb.zeroFuel, "ZFW"), cond(met.wb.ramp, tl("RAMP")),
                                       cond(met.wb.takeoff, "TOW"), cond(met.wb.landing, "LDW"),
                                       met.wb.cgComputed ? QString() : tl("  |  CG not computed"), weightUnitName().toUpper()));
            m_wbLine->setStyleSheet(themed(bad ? "color:#900000; font-weight:bold;" : "color:#005c1c;"));
        }
        const double sharp = devicePixelRatioF();
        const QImage graph = met.wb.available && met.wb.cgComputed ? loadingGraph(met.wb, QSize(480, 180), sharp) : QImage();
        QPixmap picture = QPixmap::fromImage(graph);
        picture.setDevicePixelRatio(sharp);
        m_loadingGraph->setPixmap(picture);
        m_loadingGraph->setVisible(!graph.isNull());
    }

    QStringList warns;
    bool hasDanger = false;
    for (const auto& a : met.alerts) {
        if (a.level == AlertLevel::Info) continue;
        if (a.title == tl("FUEL WITHOUT A ROUTE") && m_pages->currentIndex() == kDetailsPage) continue; // the route is on the next page
        if (a.level == AlertLevel::Danger) hasDanger = true;
        warns << tl("[%1] %2: %3")
                     .arg(a.level == AlertLevel::Danger ? "DANGER" : tl("WARN"), a.title, a.detail);
    }

    if (warns.isEmpty()) {
        m_alertBanner->setVisible(false);
    } else {
        m_alertBanner->setVisible(true);
        m_alertBanner->setText(warns.join("\n"));
        m_alertBanner->setStyleSheet(themed(
            hasDanger
                ? "background:#ffe4e4; color:#900000; border:1px solid #a80000; padding:4px 6px;"
                : "background:#ffffcc; color:#5a4500; border:1px solid #997a00; padding:4px 6px;"));
    }
}

bool MissionDialog::detailsAreComplete() {
    const QString code = m_code->text().trimmed().toUpper();
    if (code.isEmpty()) {
        QMessageBox::warning(this, tl("Validation Error"), tl("Mission Code is required."));
        return false;
    }
    if (m_controller && m_controller->isMissionCodeTaken(code, m_existingId)) {
        QMessageBox::warning(this, tl("Validation Error"),
                             tl("Mission code %1 is already used. Suggested: %2")
                                 .arg(code, m_controller->nextMissionCode()));
        return false;
    }
    if (m_depAirport->currentData().toString().isEmpty() ||
        m_arrAirport->currentData().toString().isEmpty()) {
        QMessageBox::warning(this, tl("Validation Error"), tl("Select both Departure and Arrival airports."));
        return false;
    }
    return true;
}

void MissionDialog::onAccept() {
    if (!detailsAreComplete()) return;
    // The briefing does not change the mission: what it needs is planned here
    QStringList missing;
    if (m_aircraftCombo->currentData().toString().isEmpty()) missing << tl("no aircraft is assigned");
    if (!m_initial || m_initial->weather.stations.isEmpty()) missing << tl("the weather is not fetched");
    if (!m_proposedRoute.hasRoute) missing << tl("there is no route: the fuel is only for the straight line and 10 % more");
    else if (!routeFitsAirports(m_proposedRoute, findAirport(m_depAirport->currentData().toString()), findAirport(m_arrAirport->currentData().toString())))
        missing << tl("the route is for other airports: the fuel is only for the straight line and 10 % more");
    if (!missing.isEmpty() &&
        QMessageBox::question(this, tl("Generate Mission"),
                              tl("The mission is not fully planned:\n- ") + missing.join("\n- ") + tl("\n\nGenerate it anyway?")) != QMessageBox::Yes) {
        showPage(kPlanningPage);
        return;
    }
    accept();
}

Mission MissionDialog::resultMission() const {
    // Start from the original so fields this dialog does not edit (sign-off, weather,
    // post-flight) are carried through unchanged.
    Mission m = m_initial.value_or(Mission{});
    m.id = m_existingId;
    m.missionCode = m_code->text().trimmed().toUpper();
    m.title = m_title->text().trimmed();
    m.agreedPrice = m_price->value();
    m.status = static_cast<MissionStatus>(m_status->currentData().toInt());
    m.flightType = m_type->currentData().toString();
    m.departureAirportId = m_depAirport->currentData().toString();
    m.arrivalAirportId = m_arrAirport->currentData().toString();
    m.alternateAirportId = m_altAirport->currentData().toString();
    m.aircraftId = m_aircraftCombo->currentData().toString();
    m.departureDateTimeUtc = m_etd->dateTime().toUTC().toString("yyyy-MM-ddTHH:mm");
    m.estimatedFlightMinutes.reset();
    if (m_eteOverride->value() > 0) {
        m.estimatedFlightMinutes = m_eteOverride->value();
    }
    m.departureRunway = m_depRunway ? m_depRunway->currentData().toString() : QString();
    m.arrivalRunway = m_arrRunway ? m_arrRunway->currentData().toString() : QString();
    const auto selectedParking = [](const QComboBox* combo) -> QString {
        if (!combo) return {};
        const int idx = combo->currentIndex();
        if (idx >= 0 && combo->itemText(idx) == combo->currentText()) {
            return combo->itemData(idx).toString();
        }
        const QString typed = combo->currentText().trimmed();
        return isAnyStandText(typed) ? QString() : typed;
    };
    m.departureParking = selectedParking(m_depParking);
    m.arrivalParking = selectedParking(m_arrParking);
    m.departureSurface = m_depSurface->currentData().toString();
    m.arrivalSurface = m_arrSurface->currentData().toString();
    m.takeoffFlaps = m_takeoffFlaps->currentData().toString();
    m.landingFlaps = m_landingFlaps->currentData().toString();
    m.antiIce = m_antiIce->isChecked();
    m.extraFuelLbs = enteredWeight(m_extraFuel->value(), m_extraFuelBefore);

    m.passengers = m_paxModel ? m_paxModel->passengers() : QList<Passenger>{};
    m.passengerNotes = m_paxNotes->text().trimmed();
    m.payload.hasPayload = m_hasPayload->isChecked();
    m.payload.description = m.payload.hasPayload ? m_payloadDesc->text().trimmed() : QString{};
    m.payload.weightKg = m.payload.hasPayload ? enteredLoad(m_payloadWeight->value(), m.payload.weightKg) : 0;
    m.payload.baggageWeightKg = m_autoSumBaggage->isChecked() ? m_paxModel->totalBaggageKg()
                                                             : enteredLoad(m_baggageWeight->value(), m.payload.baggageWeightKg);
    m.payload.specialHandling = m.payload.hasPayload ? m_specialHandling->text().trimmed() : QString{};

    m.captainName = m_captain->currentText().trimmed();
    m.firstOfficerName = m_firstOfficer->currentText().trimmed();
    m.departureFbo = m_depFbo->text().trimmed();
    m.arrivalFbo = m_arrFbo->text().trimmed();
    m.cateringNotes = m_catering->text().trimmed();
    m.groundTransportNotes = m_groundTrans->text().trimmed();
    m.operationalNotes = m_opsNotes->toPlainText().trimmed();
    m.proposedRoute = m_proposedRoute;
    return m;
}

} // namespace apron
