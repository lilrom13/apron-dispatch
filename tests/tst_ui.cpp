// Offscreen smoke tests for the widgets layer: every dialog opens with real data and
// returns what it was given, so opening and saving a mission never changes its plan.
#include "app/DispatchController.h"
#include "app/PassengerTableModel.h"
#include "domain/AircraftSpec.h"
#include "domain/Geo.h"
#include "domain/RouteWeather.h"
#include "services/JsonDataStore.h"
#include "ui/AircraftDialog.h"
#include "ui/AirlineDialog.h"
#include "ui/AircraftFileDialog.h"
#include "ui/NoticesDialog.h"
#include "ui/TripDialog.h"
#include "ui/QuickFindDialog.h"
#include "ui/StatisticsDialog.h"
#include "app/Theme.h"
#include "printing/Colours.h"
#include "printing/LoadingGraph.h"
#include "ui/BriefingTab.h"
#include "ui/FleetTab.h"
#include "ui/AtcFlightPlanDialog.h"
#include "ui/CrewDialog.h"
#include "ui/DebriefDialog.h"
#include "ui/SimFlightDialog.h"
#include "ui/DepartureTimesDialog.h"
#include "ui/FlightOffersDialog.h"
#include "ui/LogbookTab.h"
#include "ui/AirportDialog.h"
#include "ui/FleetScheduleWidget.h"
#include "ui/FlightTrackerTab.h"
#include "ui/FlightWeatherMapWidget.h"
#include "ui/MainWindow.h"
#include "ui/OperationsTab.h"
#include "ui/DefectDialog.h"
#include "ui/RepeatDialog.h"
#include "ui/MaintenanceTab.h"
#include "ui/MissionDialog.h"
#include "ui/PerformanceTablesDialog.h"
#include "ui/PostFlightDialog.h"
#include "app/RouteProfilePainter.h"
#include "app/WeatherChartPainter.h"
#include "app/WorldMapData.h"
#include "app/WeatherWebServer.h"
#include "ui/SettingsDialog.h"
#include "ui/UiHelpers.h"
#include "ui/WeatherChartsDialog.h"
#include "ui/WebViewDialog.h"
#include "app/KneeboardData.h"
#include "printing/BriefingDocument.h"

#include <QApplication>
#include <QAbstractButton>
#include <QBuffer>
#include <QGroupBox>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QCompleter>
#include <QLineEdit>
#include <QListWidget>
#include <QTableView>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QCheckBox>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QAbstractTextDocumentLayout>
#include <QMimeData>
#include <QPageRanges>
#include <QPdfWriter>
#include <QPushButton>
#include <QTextBlock>
#include <QTextBrowser>
#include <QSet>
#include <QTextFrame>
#include <QTextTable>
#include <cmath>
#include <QTextDocument>
#include <QtTest>
#include <memory>

using namespace apron;

namespace {
const QByteArray kRunwaysCsv =
    "\"id\",\"airport_ref\",\"airport_ident\",\"length_ft\",\"width_ft\",\"surface\",\"lighted\",\"closed\","
    "\"le_ident\",\"le_latitude_deg\",\"le_longitude_deg\",\"le_elevation_ft\",\"le_heading_degT\",\"le_displaced_threshold_ft\","
    "\"he_ident\",\"he_latitude_deg\",\"he_longitude_deg\",\"he_elevation_ft\",\"he_heading_degT\",\"he_displaced_threshold_ft\"\n"
    "235906,4183,\"LFPB\",9843,148,\"PEM\",1,0,\"07\",48.963799,2.42029,148,69,985,\"25\",48.973999,2.45825,186,249,2953\n";
} // namespace

class UiTest : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<DispatchController> m_ctl;

    // An aircraft of the type of the example aircraft file, with the file added.
    const Aircraft* exampleJet() {
        if (!m_ctl->importAircraftFile(QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json")) return nullptr;
        Aircraft jet;
        jet.tailNumber = "F-TEST";
        jet.icaoType = "EXLJ";
        jet.model = "Example Light Jet";
        const auto saved = m_ctl->saveAircraft(jet);
        return saved ? m_ctl->findAircraft(saved->id) : nullptr;
    }

    // A mission flown on 20 December 2026 from 09:00 to 10:10; without an id when it could not be made.
    Mission completedFlight() {
        Mission m = m_ctl->data().missions.first();
        for (const Mission& other : m_ctl->data().missions) if (other.status == MissionStatus::Released) m = other;
        m.status = MissionStatus::Released;
        if (!m_ctl->saveMission(m)) return {};
        PostFlightRecord rec;
        rec.offBlockUtc = "2026-12-20T09:00";
        rec.takeoffUtc = "2026-12-20T09:10";
        rec.landingUtc = "2026-12-20T10:00";
        rec.onBlockUtc = "2026-12-20T10:10";
        rec.fuelOutLbs = 2000;
        rec.fuelInLbs = 1000;
        rec.actualPic = "Capt. Test";
        rec.landings = 1;
        return m_ctl->recordPostFlight(m.id, rec) ? *m_ctl->findMission(m.id) : Mission{};
    }

private slots:
    void init() {
        m_dir = std::make_unique<QTemporaryDir>();
        m_ctl = std::make_unique<DispatchController>(
            std::make_unique<JsonDataStore>(m_dir->filePath("data.json")));
    }

    void cleanup() {
        m_ctl.reset();
        m_dir.reset();
    }

    void crashReportCanBeCopied() {
        const QString file = m_dir->filePath("crash-20261216-120000.txt");
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("CRASH REPORT\nReason: test") > 0);
        f.close();
        MainWindow window(m_ctl.get());
        window.show();
        window.showCrashReport(file);
        auto* box = window.findChild<QMessageBox*>();
        QVERIFY(box && !box->isModal());
        for (QAbstractButton* b : box->buttons()) {
            if (b->text() == "Copy Report") b->click();
        }
        QCOMPARE(QApplication::clipboard()->text(), QString("CRASH REPORT\nReason: test"));
        QVERIFY(box->isVisible()); // still there for the other buttons
    }

    void messageAboutAircraftFilesFollowsTheFile() {
        const QString folder = m_dir->filePath("Aircraft Files");
        m_ctl->watchAircraftFiles(folder);
        MainWindow window(m_ctl.get());
        window.show();
        const auto box = [&]() -> QMessageBox* {
            for (QMessageBox* b : window.findChildren<QMessageBox*>()) {
                if (b->isVisible() && b->windowTitle() == "Aircraft Files") return b;
            }
            return nullptr;
        };
        QVERIFY(!box());
        const auto put = [&](const QByteArray& json) {
            QFile f(folder + "/mine.json");
            return f.open(QIODevice::WriteOnly) && f.write(json) == json.size();
        };
        QVERIFY(put("{ not json"));
        QTRY_VERIFY(box());
        QVERIFY(!box()->isModal());
        QVERIFY(box()->text().contains("mine.json"));
        QFile in(QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json");
        QVERIFY(in.open(QIODevice::ReadOnly));
        QVERIFY(put(in.readAll()));
        QTRY_VERIFY(!box());
    }

    void mainWindowHasAllTabs() {
        MainWindow w(m_ctl.get());
        auto* tabs = w.findChild<QTabWidget*>();
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 8);
    }

    void missionDialogRoundTripKeepsThePlan() {
        for (const Mission& m : m_ctl->data().missions) {
            MissionDialog dlg(m, m_ctl.get());
            const Mission out = dlg.resultMission();
            QCOMPARE(out.id, m.id);
            QVERIFY(out.status == m.status);
            QCOMPARE(out.dispatchReleaseCode, m.dispatchReleaseCode);
            QCOMPARE(dispatchFingerprint(out), dispatchFingerprint(m));
        }
    }

    void newMissionDialogOffersOnlyUnsignedStatuses() {
        MissionDialog dlg(std::nullopt, m_ctl.get());
        const Mission out = dlg.resultMission();
        QVERIFY(out.status == MissionStatus::Draft);
        QCOMPARE(out.missionCode, m_ctl->nextMissionCode());
        // It departs now, not tomorrow
        const QDateTime etd = parseUtcDateTime(out.departureDateTimeUtc);
        QVERIFY(std::abs(etd.secsTo(QDateTime::currentDateTimeUtc())) < 120);
        bool statusComboOk = false;
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->count() == 2 && c->itemText(0) == "Draft" && c->itemText(1) == "Scheduled") statusComboOk = true;
        }
        QVERIFY(statusComboOk);
    }

    void knownPassengerFillsTheRow() {
        PassengerTableModel model;
        Passenger ann;
        ann.fullName = "Ann Berg";
        ann.weightKg = 66;
        ann.notes = "Window seat";
        model.setKnownPassengers({ann});
        model.addPassenger();
        QVERIFY(model.setData(model.index(0, PassengerTableModel::ColName), "ann berg"));
        QCOMPARE(model.passengers().first().weightKg, 66.0);
        QCOMPARE(model.passengers().first().notes, QString("Window seat"));
        Passenger filled;
        filled.notes = "Keep this";
        model.addPassenger(filled);
        QVERIFY(model.setData(model.index(1, PassengerTableModel::ColName), "Ann Berg"));
        QCOMPARE(model.passengers().last().notes, QString("Keep this"));
    }

    void typedAirportIsMatched() {
        const QStringList labels{"EGLF/FAB - Farnborough (Farnborough, GB)", "LFML/MRS - Marseille Provence (Marseille, FR)",
                                 "LFMA - Aix Les Milles (Aix-en-Provence, FR)"};
        QCOMPARE(matchTypedAirport(labels, "lfma"), 2);    // ICAO
        QCOMPARE(matchTypedAirport(labels, "MRS"), 1);     // IATA
        QCOMPARE(matchTypedAirport(labels, "LFM"), 1);     // start of a code: the first one
        QCOMPARE(matchTypedAirport(labels, "milles"), 2);  // name
        QCOMPARE(matchTypedAirport(labels, "marseille"), 1);
        QCOMPARE(matchTypedAirport(labels, "zzzz"), -1);
        QCOMPARE(matchTypedAirport(labels, " "), -1);
    }

    void routeIsFoundInTheForm() {
        QTemporaryDir xplane;
        const auto write = [&](const QString& name, const QByteArray& bytes) {
            const QString path = xplane.filePath("Resources/default data/" + name);
            QFile f(path);
            return QDir().mkpath(QFileInfo(path).absolutePath()) && f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        const Airport* dep = m_ctl->findAirportByIcao("LFPB");
        const Airport* arr = m_ctl->findAirportByIcao("LSGG");
        QVERIFY(dep && arr);
        QVERIFY(write("earth_fix.dat", " 48.3 3.2 AAAAA ENRT LF 1\n 47.2 4.9 BBBBB ENRT LF 1\n"));
        QVERIFY(write("earth_nav.dat", " 3 46.7 5.6 100 11570 130 1.0 CCC ENRT LF X\n"));
        QVERIFY(write("earth_awy.dat", "AAAAA LF 11 BBBBB LF 11 N 2 0 600 UM1\nBBBBB LF 11 CCC LF 3 N 2 0 600 UM1\n"));
        DispatchSettings settings = m_ctl->data().settings;
        settings.xplaneFolder = xplane.path();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, settings));

        Mission m = m_ctl->data().missions.first();
        m.departureAirportId = dep->id;
        m.arrivalAirportId = arr->id;
        m.proposedRoute = {};
        MissionDialog dlg(m, m_ctl.get());
        QPushButton* find = nullptr;
        for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text() == "Find a Route") find = b;
        QLineEdit* text = nullptr;
        for (auto* e : dlg.findChildren<QLineEdit*>()) if (e->placeholderText().startsWith("Type a route")) text = e;
        QVERIFY(find && text);
        find->click();
        QCOMPARE(text->text(), QString("AAAAA UM1 CCC"));
        QCOMPARE(dlg.resultMission().proposedRoute.waypoints.size(), 5);
        QCOMPARE(dlg.resultMission().proposedRoute.origin, QString("Apron Dispatch"));
        text->setText("aaaaa ccc");
        QTest::keyClick(text, Qt::Key_Return);
        QCOMPARE(dlg.resultMission().proposedRoute.routeString, QString("AAAAA DCT CCC"));
        QVERIFY(dlg.result() != QDialog::Accepted);

        TripRequest trip;
        trip.airports = {"LFPB", "LSGG", "LFPB"};
        trip.departureUtc = QDateTime::currentDateTimeUtc();
        trip.aircraftId = m.aircraftId;
        trip.withRoutes = true;
        const QList<Mission> legs = m_ctl->planTrip(trip);
        QCOMPARE(legs.size(), 2);
        QCOMPARE(legs[1].proposedRoute.routeString, QString("CCC UM1 AAAAA"));
    }

    void departureCanBeTyped() {
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        QVERIFY(lfpb);
        MissionDialog dlg(std::nullopt, m_ctl.get());
        QComboBox* dep = nullptr;
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->isEditable() && c->findData(lfpb->id) >= 0 && c->itemText(0) != "None (No Alternate)") {
                dep = c;
                break;
            }
        }
        QVERIFY(dep);
        QVERIFY(dep->completer());
        QCOMPARE(dep->completer()->filterMode(), Qt::MatchContains);
        dep->setEditText("lfpb");
        emit dep->lineEdit()->editingFinished();
        QCOMPARE(dlg.resultMission().departureAirportId, lfpb->id);
        QVERIFY(dep->currentText().startsWith("LFPB"));
        dep->setEditText("no such airport");
        emit dep->lineEdit()->editingFinished();
        QCOMPARE(dlg.resultMission().departureAirportId, lfpb->id); // unchanged
        QVERIFY(dep->currentText().startsWith("LFPB"));
    }

    void missionDialogListsRunwaysOfTheDeparture() {
        QVERIFY(m_ctl->importRunwayDatabase(kRunwaysCsv, false).ok);
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        QVERIFY(lfpb);
        Mission m = m_ctl->data().missions.first();
        m.departureAirportId = lfpb->id;
        m.departureRunway = "25";
        MissionDialog dlg(m, m_ctl.get());
        QCOMPARE(dlg.resultMission().departureRunway, QString("25"));
        bool found = false;
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->findData(QString("07")) >= 0 && c->findData(QString("25")) >= 0) found = true;
        }
        QVERIFY(found);
    }

    // Step 1: the details of the flight. Step 2: its weather and route next to a map.
    void missionDialogHasTwoSteps() {
        const auto button = [](const MissionDialog& dlg, const QString& text) {
            for (QPushButton* b : dlg.findChildren<QPushButton*>()) if (b->text().contains(text)) return b;
            return static_cast<QPushButton*>(nullptr);
        };
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        const Airport* lfmn = m_ctl->findAirportByIcao("LFMN");
        QVERIFY(lfpb && lfmn);
        Mission draft; // without an id: a new mission
        draft.departureAirportId = lfpb->id;
        draft.arrivalAirportId = lfmn->id;
        MissionDialog dlg(draft, m_ctl.get());
        dlg.show();
        auto* map = dlg.findChild<FlightWeatherMapWidget*>();
        QPushButton* next = button(dlg, "Go to Flight Planning");
        QPushButton* back = button(dlg, "Back to Flight Details");
        QPushButton* generate = button(dlg, "Generate Mission");
        QVERIFY(map && next && back && generate);
        QVERIFY(next->isVisible() && next->isDefault());
        QVERIFY(!generate->isVisible() && !back->isVisible() && !map->isVisible());

        next->click();
        QVERIFY(map->isVisible() && back->isVisible() && generate->isVisible() && generate->isDefault());
        QVERIFY(!next->isVisible());
        QVERIFY(dlg.windowTitle().contains("Step 2 of 2"));
        // The whole route is on the map
        const auto onMap = [&](const Airport* a) {
            return QRectF(map->rect()).contains(map->latLonToScreen(a->latitude, a->longitude));
        };
        QTRY_VERIFY(onMap(lfpb) && onMap(lfmn));
        const QPointF dep = map->latLonToScreen(lfpb->latitude, lfpb->longitude);
        const QPointF arr = map->latLonToScreen(lfmn->latitude, lfmn->longitude);
        QVERIFY(QLineF(dep, arr).length() > 100.0);

        back->click();
        QVERIFY(!map->isVisible() && next->isVisible() && !generate->isVisible());

        // Without an arrival it stays on the first step and says why
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->isEditable() && c->findData(lfmn->id) >= 0) { c->setCurrentIndex(-1); break; }
        }
        QString said;
        QTimer::singleShot(0, this, [&said]() {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                said = box->text();
                box->accept();
            }
        });
        next->click();
        QVERIFY2(said.contains("Departure and Arrival"), qPrintable(said));
        QVERIFY(!map->isVisible());

        // A saved mission can be corrected without going through the planning
        MissionDialog edit(m_ctl->data().missions.first(), m_ctl.get());
        edit.show();
        QVERIFY(button(edit, "Generate Mission")->isVisible());
        QVERIFY(button(edit, "Go to Flight Planning")->isVisible());
    }

    // Section 5: where the weather came from, the runway for the wind, where the hazards are, the cruise level.
    void missionDialogShowsTheWeatherSection() {
        QVERIFY(m_ctl->importRunwayDatabase(kRunwaysCsv, false).ok);
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        QVERIFY(lfpb);
        Mission m = m_ctl->data().missions.first();
        m.departureAirportId = lfpb->id;
        m.departureRunway.clear();
        StationWeather st;
        st.icao = "LFPB";
        st.metarRaw = "LFPB 221400Z 25015KT 9999 FEW030 08/02 Q1012";
        st.windDirDegTrue = 250;
        st.windSpeedKts = 15;
        st.flightCategory = "VFR";
        m.weather.fetchedAtUtc = "2026-12-22T14:05:00Z";
        m.weather.source = "X-Plane real weather, 22 Dec 14:00Z";
        m.weather.stations = {st};
        m.weather.route.validUtc = "2026-12-22T14:00Z";
        m.weather.route.routeKey = routeKeyOf(m);
        m.weather.route.winds = {{3000, 0, {}}, {41000, 0, {}}};
        RouteHazard storm;
        storm.kind = RouteHazard::kStorm;
        storm.fromNm = 5;
        storm.toNm = 15;
        storm.topFt = 45000;
        storm.value = 30;
        m.weather.route.hazards = {storm};

        MissionDialog dlg(m, m_ctl.get());
        dlg.show();
        const auto shown = [&](const QString& part) {
            for (QLabel* l : dlg.findChildren<QLabel*>()) if (l->text().contains(part)) return l;
            return static_cast<QLabel*>(nullptr);
        };
        // Sections 1 to 4 are on the first page, the weather and the routing on the second
        const auto* pages = dlg.findChild<QStackedWidget*>();
        QVERIFY(pages && pages->count() == 2);
        const auto sections = [](const QWidget* page) {
            QStringList titles;
            for (QGroupBox* g : page->findChildren<QGroupBox*>()) titles << g->title();
            return titles;
        };
        QCOMPARE(sections(pages->widget(0)).size(), 4);
        QCOMPARE(sections(pages->widget(1)), QStringList({"5. Weather", "6. Routing && Planning", "7. Fuel && Weights"}));
        QVERIFY(shown("X-Plane real weather, 22 Dec 14:00Z, fetched 14:05"));
        QLabel* stations = shown("DEP LFPB  VFR ");
        QVERIFY(stations);
        QVERIFY2(stations->text().contains("RWY 25  head 15 kt"), qPrintable(stations->text()));
        QVERIFY(shown("Storms 5-15 NM after LFPB"));
        QVERIFY(shown("recommended"));
        int fetchButtons = 0;
        for (QPushButton* b : dlg.findChildren<QPushButton*>()) {
            if (b->text() == "Fetch X-Plane Weather" || b->text() == "Fetch Real-World Weather") ++fetchButtons;
            QVERIFY(b->text() != "Fetch Weather");
        }
        QCOMPARE(fetchButtons, 2);
        // Long weather lines do not widen the form
        const int width = dlg.width();
        stations->setText(stations->text() + QString(400, 'X'));
        QApplication::processEvents();
        QCOMPARE(dlg.width(), width);
    }

    void weatherOfAnotherRouteIsNotShownAsThisOne() {
        Mission m = m_ctl->data().missions.first();
        m.proposedRoute = {};
        m.weather.fetchedAtUtc = "2026-12-22T14:05:00Z";
        StationWeather st;
        st.icao = "LFPB";
        st.metarRaw = "LFPB 221400Z 25015KT";
        m.weather.stations = {st};
        m.weather.route.validUtc = "2026-12-22T14:00Z";
        m.weather.route.routeKey = routeKeyOf(m);
        m.weather.route.winds = {{3000, 120, {}}, {41000, -20, {}}};
        RouteHazard h;
        h.kind = RouteHazard::kStorm;
        h.toNm = 4000;
        h.topFt = 45000;
        h.value = 30;
        m.weather.route.hazards = {h};
        MissionDialog dlg(m, m_ctl.get());
        const auto shows = [&](const QString& text) {
            for (QLabel* l : dlg.findChildren<QLabel*>()) if (l->text().contains(text)) return true;
            return false;
        };
        QVERIFY(shows("Storms "));
        QVERIFY(!shows("before your change"));
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->currentData().toString() != m.arrivalAirportId) continue;
            for (int i = 0; i < c->count(); ++i) {
                const QString id = c->itemData(i).toString();
                if (id.isEmpty() || id == m.arrivalAirportId || id == m.departureAirportId) continue;
                c->setCurrentIndex(i);
                break;
            }
            break;
        }
        QVERIFY(shows("before your change"));
        QVERIFY(!shows("None along the planned path"));
        QVERIFY(!shows(" recommended"));
    }

    void anAircraftFileIsEdited() {
        const QString example = QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json";
        AircraftFileDialog dlg(m_ctl.get(), example);
        QCOMPARE(dlg.problem(), QString());
        const PerformanceTables before = *readAircraftType(aircraftFileText(*AircraftFileDialog::readFile(example, nullptr)));
        const PerformanceTables same = *readAircraftType(aircraftFileText(dlg.file()));
        QCOMPARE(same.takeoff.size(), before.takeoff.size());
        QCOMPARE(same.takeoff.last().fieldHw30Ft, before.takeoff.last().fieldHw30Ft);
        QCOMPARE(same.weights.mtowLbs, before.weights.mtowLbs);
        QCOMPARE(same.climbSchedule, before.climbSchedule);
        QCOMPARE(same.altitudeForDistance.last().belowNm, 0);

        auto* sections = dlg.findChild<QListWidget*>("sections");
        auto* cells = dlg.findChild<QTableView*>("cells");
        QVERIFY(sections && cells);
        for (int i = 0; i < sections->count(); ++i) if (sections->item(i)->text().startsWith("Holding")) sections->setCurrentRow(i);
        QAbstractItemModel* holding = cells->model();
        const int rows = holding->rowCount();
        QCOMPARE(rows, static_cast<int>(before.holding.size()));
        cells->setCurrentIndex(holding->index(0, 3));
        dlg.paste("161\t700"); // over two cells of the first row
        QCOMPARE(readAircraftType(aircraftFileText(dlg.file()))->holding.first().kias, 161);
        cells->setCurrentIndex(holding->index(rows - 1, 0));
        dlg.paste("no\t5000\t9000\t150\t600\nno\t5000\t-\tfast\t600");
        QCOMPARE(holding->rowCount(), rows + 1);
        QTRY_VERIFY2(dlg.problem().startsWith("holding, row"), qPrintable(dlg.problem()));
        QVERIFY(dlg.findChild<QLabel*>("status")->text().startsWith("NOT COMPLETE"));

        // A new one has everything to do
        AircraftFileDialog empty(m_ctl.get());
        QVERIFY(empty.problem().contains("name"));
        QCOMPARE(empty.file().keys(), QStringList({"format", "formatVersion"}));
    }

    // Fields left at 0 follow the aircraft file: the dialog shows its values and saves 0.
    void aircraftDialogShowsTheAircraftFile() {
        const Aircraft* ac = exampleJet();
        QVERIFY(ac);
        const QList<PerformanceTables> files = m_ctl->aircraftFiles().types;
        AircraftDialog dlg(*ac, files);
        const auto label = [&](const QString& part) {
            for (QLabel* l : dlg.findChildren<QLabel*>()) if (l->text().contains(part)) return true;
            return false;
        };
        const auto spinShowing = [&](const QString& text) {
            for (QSpinBox* s : dlg.findChildren<QSpinBox*>()) if (s->value() == 0 && s->specialValueText() == text) return true;
            return false;
        };
        const auto button = [&](const QString& text) -> QPushButton* {
            for (QPushButton* b : dlg.findChildren<QPushButton*>()) if (b->text() == text) return b;
            return nullptr;
        };
        QVERIFY(label("Example Light Jet"));
        QVERIFY(label("matched by ICAO type EXLJ"));
        QVERIFY(label("From the aircraft file: usable 4,200 lb"));
        QVERIFY(!button("Import Little Navmap (.lnmperf)..."));
        QVERIFY(spinShowing("From file: 590 kg"));
        QVERIFY(spinShowing("From file: 4 PAX"));
        QVERIFY(spinShowing("From file: 12,500 lb"));
        QVERIFY(!button("Use Weights from Aircraft File"));
        QVERIFY(!button("Fill Defaults from Aircraft File"));
        QVERIFY(button("Reset to Aircraft File") && button("Reset to Aircraft File")->isEnabled());

        const Aircraft out = dlg.resultAircraft();
        QCOMPARE(out.wb.mtowLbs, 0);
        QCOMPARE(out.maxPayloadKg, 0.0);
        QVERIFY(out.category.isEmpty());
        QCOMPARE(effectiveAircraft(out, m_ctl->performanceTablesFor(&out)).wb.mtowLbs, 12500);
        QCOMPARE(kgToLbs(effectiveAircraft(out, m_ctl->performanceTablesFor(&out)).maxPayloadKg), 1300);

        AircraftDialog noFile(*ac);
        bool none = false;
        bool redFuel = false;
        for (QLabel* l : noFile.findChildren<QLabel*>()) {
            if (l->text().contains("none for this type")) none = true;
            if (l->text().contains("color:#c00000") && l->text().contains("No aircraft file: fuel is an estimate")) redFuel = true;
        }
        QVERIFY(none);
        QVERIFY(redFuel);
        for (QPushButton* b : noFile.findChildren<QPushButton*>()) {
            if (b->text() == "Reset to Aircraft File") QVERIFY(!b->isEnabled());
        }
    }

    void aircraftDialogResetsTheTailToTheFile() {
        const Aircraft* jet = exampleJet();
        QVERIFY(jet);
        Aircraft ac = *jet;
        ac.category = "Light Jet";
        ac.maxPassengers = 7;
        ac.maxPayloadKg = 800;
        ac.wb.mtowLbs = 12000;
        ac.wb.bowArmIn = 150.0;
        ac.limits.maxCrosswindKts = 18;
        AircraftDialog dlg(ac, m_ctl->aircraftFiles().types);
        QCOMPARE(dlg.resultAircraft().maxPassengers, 7); // kept as entered
        QCOMPARE(dlg.resultAircraft().category, QString("Light Jet"));

        bool marked = false; // 12000 lb differs from the file's 12,500 lb
        for (QSpinBox* s : dlg.findChildren<QSpinBox*>()) if (s->value() == 12000 && s->toolTip().contains("12,500")) marked = true;
        QVERIFY(marked);

        for (QPushButton* b : dlg.findChildren<QPushButton*>()) if (b->text() == "Reset to Aircraft File") b->click();
        const Aircraft out = dlg.resultAircraft();
        QVERIFY(out.category.isEmpty());
        QCOMPARE(out.maxPassengers, 0);
        QCOMPARE(out.maxPayloadKg, 0.0);
        QCOMPARE(out.wb.mtowLbs, 0);
        QCOMPARE(out.limits.maxCrosswindKts, 0);
        QCOMPARE(out.wb.bowArmIn, 150.0); // arms are the tail's own
    }

    void aircraftDialogRoundTrip() {
        const Aircraft* ac = m_ctl->findAircraft("ac-fhvld"); // has weights, limits and maintenance items
        QVERIFY(ac);
        AircraftDialog dlg(*ac);
        const Aircraft out = dlg.resultAircraft();
        QCOMPARE(out.tailNumber, ac->tailNumber);
        QCOMPARE(out.wb.mtowLbs, ac->wb.mtowLbs);
        QCOMPARE(out.wb.mlwLbs, ac->wb.mlwLbs);
        QCOMPARE(out.limits.maxCrosswindKts, ac->limits.maxCrosswindKts);
        QCOMPARE(out.maintenance.size(), ac->maintenance.size());
        for (int i = 0; i < out.maintenance.size(); ++i) {
            QCOMPARE(out.maintenance[i].id, ac->maintenance[i].id);
            QCOMPARE(out.maintenance[i].lastDoneDate, ac->maintenance[i].lastDoneDate);
        }
    }

    void statisticsShowTheFlights() {
        const Mission m = completedFlight();
        const QList<FlownFlight> flights = m_ctl->flownFlights();
        const auto flown = std::find_if(flights.cbegin(), flights.cend(), [&](const FlownFlight& f) { return f.missionId == m.id; });
        QVERIFY(flown != flights.cend());
        QCOMPARE(flown->blockMinutes, 70);
        QCOMPARE(flown->fuelUsedLbs, 1000);
        QVERIFY(!flown->landingFpm); // it was not followed in X-Plane
        StatisticsDialog dlg(m_ctl.get());
        const auto charts = dlg.findChildren<StatChart*>();
        QCOMPARE(charts.size(), 4);
        QCOMPARE(charts[0]->marks().size(), 12);
        QVERIFY(dlg.findChild<QLabel*>("totals")->text().contains(QString(">%1<").arg(flights.size())));
        for (StatChart* chart : charts) {
            chart->resize(400, 220);
            chart->setReading(0);
            QVERIFY(!chart->grab().isNull());
        }
        QVERIFY(flown->placed);
        FlightWeatherMapWidget map(nullptr);
        map.resize(600, 400);
        map.setFlownRoutes(routesOf(flights));
        const QPointF end = map.latLonToScreen(flown->arrivalLat, flown->arrivalLon);
        QVERIFY(map.rect().contains(end.toPoint()));
        QVERIFY(!map.grab().isNull());
        // Only the flights of one aircraft that has none
        Aircraft other = *exampleJet();
        other.id.clear();
        other.tailNumber = "N-NONE";
        QVERIFY(m_ctl->saveAircraft(other));
        StatisticsDialog again(m_ctl.get());
        QComboBox* tails = nullptr;
        for (auto* box : again.findChildren<QComboBox*>()) if (box->findText("N-NONE") > 0) tails = box;
        QVERIFY(tails);
        tails->setCurrentText("N-NONE");
        QVERIFY(again.findChild<QLabel*>("totals")->text().contains(">0<"));
        for (StatChart* chart : again.findChildren<StatChart*>()) QVERIFY(!chart->grab().isNull());
    }

    void onlyKnownFilesCanBeDropped() {
        MainWindow w(m_ctl.get());
        const auto accepts = [&](const QStringList& paths) {
            QMimeData data;
            QList<QUrl> urls;
            for (const QString& p : paths) urls << QUrl::fromLocalFile(p);
            data.setUrls(urls);
            QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            enter.setAccepted(false);
            QCoreApplication::sendEvent(&w, &enter);
            return enter.isAccepted();
        };
        QVERIFY(accepts({"/a/plan.LNMPLN"}) && accepts({"/a/jet.json"}));
        QVERIFY(!accepts({"/a/picture.png"}) && !accepts({"/a/plan.lnmpln", "/a/jet.json"}) && !accepts({}));
        QVERIFY(!w.openFile("/a/picture.png"));
    }

    void offersBecomeANewMission() {
        Aircraft ac = m_ctl->data().aircraft.first();
        ac.homeBaseIcao = m_ctl->data().airports.first().icao;
        QVERIFY(m_ctl->saveAircraft(ac));
        FlightOffersDialog dlg(m_ctl.get());
        const auto* table = dlg.findChild<QTableWidget*>();
        QVERIFY(table && table->rowCount() > 0);
        const auto mission = dlg.chosen();
        QVERIFY(mission.has_value());
        QCOMPARE(table->item(0, 0)->text(), mission->title);
        MissionDialog form(*mission, m_ctl.get());
        const Mission result = form.resultMission();
        QVERIFY(result.id.isEmpty() && !result.missionCode.isEmpty());
        QCOMPARE(result.title, mission->title);
        QCOMPARE(result.arrivalAirportId, mission->arrivalAirportId);
        QCOMPARE(result.passengers.size(), mission->passengers.size());
        QCOMPARE(result.departureDateTimeUtc, mission->departureDateTimeUtc);
    }

    void tripDialogShowsTheLegs() {
        TripDialog dlg(m_ctl.get());
        auto* create = [&]() -> QPushButton* {
            for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text() == "Create Missions") return b;
            return nullptr;
        }();
        QVERIFY(create && !create->isEnabled());
        auto* line = dlg.findChild<QLineEdit*>();
        line->setText("lfpb, LFMN -> lsgg");
        QCOMPARE(dlg.request().airports, (QStringList{"LFPB", "LFMN", "LSGG"}));
        QVERIFY(create->isEnabled());
        auto* legs = dlg.findChild<QTableWidget*>();
        QCOMPARE(legs->rowCount(), 2);
        QCOMPARE(legs->item(1, 1)->text(), QString("LFMN"));
        line->setText("LFPB LFMN LSG");
        QVERIFY(!create->isEnabled() && legs->rowCount() == 0);
    }

    void loadingGraphShowsTheLimits() {
        WeightBalanceSpec spec;
        spec.bowLbs = 5500;
        spec.bowArmIn = 250.0;
        spec.mtowLbs = 8600;
        spec.mlwLbs = 8000;
        spec.mzfwLbs = 6700;
        spec.fuelArmIn = 252.0;
        spec.stations = {{"Cabin", "Pax", 200.0, 0, 4}};
        WeightBalanceInput in;
        in.rampFuelLbs = 2000;
        in.taxiFuelLbs = 100;
        in.tripFuelLbs = 1000;
        QVERIFY(loadingGraph(computeWeightBalance(spec, in), QSize(480, 200), 1.0).isNull()); // no limits entered
        spec.envelope = {{5000, 244.0, 256.0}, {8600, 247.0, 256.0}};
        const auto pixelsOf = [](const QImage& image, QRgb colour) {
            int n = 0;
            for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) n += (image.pixel(x, y) & 0xffffff) == (colour & 0xffffff);
            return n;
        };
        const QImage good = loadingGraph(computeWeightBalance(spec, in), QSize(480, 200), 2.0);
        QCOMPARE(good.size(), QSize(960, 400));
        QCOMPARE(pixelsOf(good, 0xa80000), 0);
        spec.bowArmIn = 230.0; // far too much forward
        QVERIFY(pixelsOf(loadingGraph(computeWeightBalance(spec, in), QSize(480, 200), 2.0), 0xa80000) > 50);
        spec.envelope = {{5000, 244.0, 244.0}, {5000, 244.0, 244.0}}; // nothing to draw between
        loadingGraph(computeWeightBalance(spec, in), QSize(480, 200), 1.0);
    }

    void theDarkLookIsReadable() {
        const auto back = qScopeGuard([]() { setCurrentTheme(Theme::Classic); });
        QCOMPARE(themed("color:#0a246a; background:#ffffff;"), QString("color:#0a246a; background:#ffffff;"));
        QCOMPARE(ink(QColor("#0a246a")), QColor("#0a246a"));
        setCurrentTheme(Theme::Dark);
        // Every colour that the windows write with, on every surface that they write on
        for (const char* text : {"#000000", "#0a246a", "#900000", "#005c1c", "#8a4b00", "#444444", "#663300", "#800080", "#c00000", "#595959", "#555"}) {
            for (const char* surface : {"#ffffff", "#d4d0c8", "#f4f6f9", "#ffffcc", "#e4e4e4", "#fff3cd", "#f8d7da", "#ffd6d6", "#e6f4ea", "#bcd3f5"}) {
                const double c = contrast(ink(QColor(text)), paper(QColor(surface)));
                QVERIFY2(c >= kReadableContrast, qPrintable(QString("%1 on %2: %3").arg(text, surface).arg(c)));
            }
        }
        for (const char* status : {"#e7e9ee", "#bcd3f5", "#f5e3a1", "#b4e0b4", "#f7c38b", "#c9cfc9"}) QVERIFY(contrast(ink(Qt::black), mark(QColor(status))) >= kReadableContrast);
        QCOMPARE(ink(QColor("#ffffff")), QColor("#ffffff"));   // white on a dark bar stays
        QCOMPARE(paper(QColor("#0a246a")), QColor("#0a246a"));
        QVERIFY(contrast(ink(Qt::black), themePalette().color(QPalette::Window)) > 7.0);
        const QString css = themed("QFrame { background: #ffffff; border-bottom: 1px solid #404040; } <a href='https://x.org/#123456'>");
        QVERIFY2(css.startsWith("QFrame { background: #") && !css.contains("#ffffff") && css.contains("1px solid #") && css.endsWith("x.org/#123456'>"), qPrintable(css));
        MainWindow w(m_ctl.get()); // draws with it
        w.show();
        QVERIFY(!w.grab().isNull());
    }

    void goToFindsMissionsAndCommands() {
        MainWindow w(m_ctl.get());
        w.show();
        const Mission m = m_ctl->data().missions.last();
        const auto goTo = [&](const QString& query, int down) {
            QAction* open = nullptr;
            for (QAction* a : w.findChildren<QAction*>()) if (a->text() == "&Go To...") open = a;
            QVERIFY(open);
            QTimer::singleShot(0, this, [query, down]() {
                auto* dlg = qobject_cast<QuickFindDialog*>(QApplication::activeModalWidget());
                QVERIFY(dlg);
                auto* line = dlg->findChild<QLineEdit*>();
                line->setText(query);
                for (int i = 0; i < down; ++i) QTest::keyClick(line, Qt::Key_Down);
                QTest::keyClick(line, Qt::Key_Return);
            });
            open->trigger();
        };
        auto* tabs = w.findChild<QTabWidget*>();
        goTo(m.missionCode, 0);
        QCOMPARE(tabs->currentWidget(), static_cast<QWidget*>(w.findChild<BriefingTab*>()));
        goTo("fleet registry", 0);
        QCOMPARE(tabs->currentWidget(), static_cast<QWidget*>(w.findChild<FleetTab*>()));

        QuickFindDialog dlg({{"Airport", "a", "LFPB", ""}, {"Airport", "b", "LFMN", ""}});
        QTest::keyClick(dlg.findChild<QLineEdit*>(), Qt::Key_Down);
        QCOMPARE(dlg.chosen()->id, QString("b"));
        dlg.findChild<QLineEdit*>()->setText("zzz");
        QVERIFY(!dlg.chosen());

        // A flight typed in one line opens its form
        const auto& airports = m_ctl->data().airports;
        QString departure;
        QTimer::singleShot(300, this, [&]() {
            auto* form = qobject_cast<MissionDialog*>(QApplication::activeModalWidget());
            QVERIFY(form);
            departure = form->resultMission().departureAirportId + form->resultMission().arrivalAirportId + form->resultMission().departureDateTimeUtc;
            form->reject();
        });
        goTo(airports[0].icao + " " + airports[1].icao + " 2030-05-04 1400", 0);
        QCOMPARE(departure, airports[0].id + airports[1].id + "2030-05-04T14:00");
    }

    void tripSheetIsForThePassengers() {
        TripRequest trip;
        trip.airports = {"LFPB", "LFMN", "EGLF"};
        trip.departureUtc = QDateTime(QDate(2026, 12, 21), QTime(9, 0), QTimeZone::utc());
        trip.aircraftId = m_ctl->data().aircraft.first().id;
        const auto first = m_ctl->createTrip(trip);
        QVERIFY(first);
        QList<Mission> legs = m_ctl->laterLegs(*first);
        QCOMPARE(legs.size(), 1);
        legs.prepend(*first);
        Passenger guest;
        guest.id = "p1";
        guest.fullName = "Ada Guest";
        guest.documentRef = "X1234567";
        for (Mission& m : legs) {
            m.passengers = {guest};
            m.operationalNotes = "INTERNAL";
        }
        legs.first().cateringNotes = "Fruit";
        for (const Mission& m : legs) QVERIFY(m_ctl->saveMission(m));
        BriefingTab tab(m_ctl.get());
        tab.selectMission(legs.last().id);
        const auto doc = tab.tripSheet();
        QVERIFY(doc);
        const QString text = doc->toPlainText();
        QVERIFY2(text.contains("Flight 1 of 2   |   Monday 21 December 2026") && text.contains("Flight 2 of 2"), qPrintable(text));
        QVERIFY2(text.contains("10:00  local time"), qPrintable(text)); // 09:00Z in Paris
        QVERIFY2(text.contains("1 hour behind"), qPrintable(text));     // London and Nice
        QVERIFY(text.contains("Ada Guest") && text.contains("Fruit"));
        QVERIFY(!text.contains("X1234567") && !text.contains("INTERNAL"));
    }

    void airportDialogRoundTripKeepsRunways() {
        QVERIFY(m_ctl->importRunwayDatabase(kRunwaysCsv, false).ok);
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        AirportDialog dlg(*lfpb);
        const Airport out = dlg.resultAirport();
        QCOMPARE(out.runways.size(), 1);
        QCOMPARE(out.runways.first().lengthFt, 9843);
        QCOMPARE(out.runways.first().heDisplacedThresholdFt, 2953); // hidden field preserved
    }

    void aircraftDialogOffersTheMeasuredBurn() {
        const Aircraft* ac = exampleJet();
        QVERIFY(ac);
        BurnHistory burn;
        burn.flights = {{"A", 1000, 1080, 8}, {"B", 1000, 1070, 7}, {"C", 1000, 1060, 6}};
        burn.measuredPct = 7;
        AircraftDialog dlg(*ac, m_ctl->aircraftFiles().types, nullptr, burn);
        QCOMPARE(dlg.resultAircraft().burnCorrectionPct, 0);
        for (QPushButton* b : dlg.findChildren<QPushButton*>()) {
            if (b->text() == "Use +7 %") b->click();
        }
        QCOMPARE(dlg.resultAircraft().burnCorrectionPct, 7);
    }

    void postFlightDialogDefaultsAreValid() {
        const Mission m = m_ctl->data().missions.first();
        PostFlightDialog dlg(m, m_ctl->data().airports, 2500, 1500);
        const PostFlightRecord rec = dlg.record();
        QVERIFY(rec.recorded);
        QCOMPARE(rec.fuelOutLbs, 2500);
        QCOMPARE(rec.fuelInLbs, 1000);
        QVERIFY(rec.landedAirportId.isEmpty());
        // The planned arrival comes first; another airport is a diversion
        auto* landedAt = dlg.findChild<QComboBox*>();
        QVERIFY(landedAt && landedAt->currentText().contains("(planned)"));
        landedAt->setCurrentIndex(landedAt->findData(m.departureAirportId));
        Mission back = m;
        back.postFlight = dlg.record();
        QVERIFY(isDiverted(back) && endAirportId(back) == m.departureAirportId);
        QCOMPARE(PostFlightDialog(back, m_ctl->data().airports, 0, 0).record().landedAirportId, m.departureAirportId);
    }

    void performanceTablesFollowTheConditions() {
        const Aircraft* ac = exampleJet();
        QVERIFY(ac);
        Mission m = m_ctl->data().missions.first();
        m.aircraftId = ac->id;
        PerformanceTablesDialog dlg(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m));
        QVERIFY(dlg.windowTitle().contains("Example Light Jet"));
        const auto tables = dlg.findChildren<QTableWidget*>();
        QCOMPARE(tables.size(), 9);
        for (const QTableWidget* t : tables) QVERIFY(t->rowCount() > 0);

        const auto shows = [&dlg](const QString& part) {
            const auto labels = dlg.findChildren<QLabel*>();
            return std::any_of(labels.begin(), labels.end(), [&](const QLabel* l) { return l->text().contains(part); });
        };
        QVERIFY(!shows("OUTSIDE THE TAKEOFF CHART"));
        for (QSpinBox* spin : dlg.findChildren<QSpinBox*>()) {
            if (spin->suffix() == " C") spin->setValue(50);
        }
        QVERIFY(shows("OUTSIDE THE TAKEOFF CHART"));
    }

    void briefingShowsWeatherFetchTime() {
        Mission m = m_ctl->data().missions.first();
        const QDateTime fetched = QDateTime::currentDateTimeUtc().addSecs(-12 * 60);
        StationWeather st;
        st.icao = "LFPB";
        st.metarRaw = "LFPB 150730Z 25012KT 9999 BKN035 06/02 Q1018";
        st.observedUtc = "2026-12-15T07:30:00Z";
        st.flightCategory = "VFR";
        m.weather.fetchedAtUtc = fetched.toString(Qt::ISODate);
        m.weather.stations = {st};

        Airport departure = *m_ctl->findAirport(m.departureAirportId);
        Runway runway;
        runway.leIdent = "07";
        runway.heIdent = "25";
        runway.lengthFt = 9800;
        departure.runways = {runway};
        QVERIFY(m_ctl->saveAirport(departure));

        const MissionInputs inputs = m_ctl->inputsFor(m);
        const MissionMetrics metrics = m_ctl->computeMetrics(m);
        const QString stamp = "FETCHED " + fetched.toString("yyyy-MM-dd HH:mm") + "Z (12 MIN AGO)";

        const auto doc = createBriefingDocument(m, inputs, metrics, false);
        const QString text = doc->toPlainText();
        QVERIFY2(text.contains("WX " + stamp), qPrintable(text.left(2000)));
        QVERIFY(text.contains("OBS 07:30Z"));

        QVERIFY(!doc->resource(QTextDocument::ImageResource, QUrl("runways.png")).isNull());

        // Headings stay with their section and the cells of a row together, whatever the page size
        Mission routed = m;
        routed.proposedRoute.hasRoute = true;
        for (int i = 0; i < 14; ++i) {
            RouteWaypoint w;
            w.ident = QString("WP%1").arg(i, 2, 10, QChar('0'));
            w.latitude = 48.0 - i * 0.3;
            w.longitude = 3.0;
            routed.proposedRoute.waypoints << w;
        }
        const MissionMetrics routedMetrics = m_ctl->computeMetrics(routed);
        QImage printer(1, 1, QImage::Format_RGB32); // 1200 dots an inch, where the rows of a table end at other heights than the pages
        printer.setDotsPerMeterX(47244);
        printer.setDotsPerMeterY(47244);
        QList<QSize> pages;
        for (int height = 700; height < 1300; height += 50) pages << QSize(718, height);
        for (int height = 12000; height < 12360; height += 25) pages << QSize(8780, height);
        for (const QSize& size : pages) {
            const int height = size.height();
            const auto paged = createBriefingDocument(routed, m_ctl->inputsFor(routed), routedMetrics, false);
            if (height > 5000) paged->documentLayout()->setPaintDevice(&printer);
            paginateBriefing(*paged, size);
            const auto lineTop = [&](const QTextBlock& b) { return paged->documentLayout()->blockBoundingRect(b).top() + b.layout()->lineAt(0).y(); };
            const auto page = [&](const QTextBlock& b) { return static_cast<int>(lineTop(b) / height); };
            for (const QTextFrame* f : paged->rootFrame()->childFrames()) {
                const auto* heading = qobject_cast<const QTextTable*>(f);
                for (int r = 0; heading && r < heading->rows(); ++r) {
                    for (int c = 1; c < heading->columns(); ++c) {
                        if (heading->cellAt(r, c).row() != r || heading->cellAt(r, 0).row() != r) continue;
                        const QTextBlock b = heading->cellAt(r, c).firstCursorPosition().block();
                        const QTextBlock first = heading->cellAt(r, 0).firstCursorPosition().block();
                        const QString where = QString("%1: %2").arg(height).arg(b.text());
                        QVERIFY2(page(b) == page(first), qPrintable(where));
                        if (page(b) > 0 && b.text().size() < 12) QVERIFY2(std::abs(lineTop(b) - lineTop(first)) < height / 100.0, qPrintable(where));
                    }
                }
                if (!heading || !heading->format().boolProperty(kSectionHeading)) continue;
                QTextBlock next = paged->findBlock(heading->lastPosition() + 1);
                while (next.next().isValid() && next.text().isEmpty()) next = next.next();
                QCOMPARE(page(heading->firstCursorPosition().block()), page(next));
            }
        }
        const auto exported = [&](const QString& file, const QString& pages) {
            QPdfWriter pdf(m_dir->filePath(file));
            pdf.setPageRanges(QPageRanges::fromString(pages));
            return printBriefing(*doc, m.missionCode, pdf) ? QFileInfo(m_dir->filePath(file)).size() : 0;
        };
        const qint64 all = exported("briefing.pdf", {}), onePage = exported("page.pdf", "2");
        QVERIFY(onePage > 3000 && all > onePage);
        QCOMPARE(exported("no-folder/briefing.pdf", {}), 0);

        const QString plain = buildPlainTextBriefing(m, inputs, metrics);
        QVERIFY(plain.contains("WX FETCH     : " + stamp));
        QVERIFY(plain.contains("[OBS 07:30Z]"));
    }

    void settingsDialogReturnsValues() {
        DispatchSettings s;
        s.dispatcherName = "A. Dispatcher";
        s.stationId = "lfpb-ops-02";
        s.xplaneHost = "192.168.1.10";
        s.xplaneUdpPort = 49001;
        SettingsDialog dlg(s);
        QCOMPARE(dlg.settings().dispatcherName, QString("A. Dispatcher"));
        QCOMPARE(dlg.settings().stationId, QString("LFPB-OPS-02"));
        QCOMPARE(dlg.settings().xplaneHost, QString("192.168.1.10"));
        QCOMPARE(dlg.settings().xplaneUdpPort, 49001);
    }

    void airlineProfileNamesTheAirlineAndItsCrew() {
        AppData data = m_ctl->data();
        data.crew = {{"Capt. A. Pilot", "Captain", "ATPL-77", "2027-06-30", "2027-01-31", "LFPB", "", ""}, {"C. Cabin", "Cabin Crew", "", "", "", "", "", ""}};
        data.settings.airlineCode = "nva";
        {
            AirlineDialog dlg(data);
            QCOMPARE(dlg.settings().airlineCode, QString("NVA"));
            QCOMPARE(dlg.crew().size(), 2);
            QCOMPARE(dlg.crew()[0].licence, QString("ATPL-77"));
            QCOMPARE(dlg.crew()[0].licenceExpiry, QString("2027-06-30"));
            QCOMPARE(dlg.crew()[0].medicalExpiry, QString("2027-01-31"));
            QCOMPARE(dlg.crew()[0].baseIcao, QString("LFPB"));
            QCOMPARE(dlg.crew()[1].position, QString("Cabin Crew"));
            DispatchSettings s = dlg.settings();
            s.airlineName = "Nova Air";
            QCOMPARE(s.crewLimits.maxDutyHours, 13);
            s.crewLimits.maxDutyHours = 0;
            QVERIFY(m_ctl->saveAirline("Capt. A. Pilot", s, dlg.crew()));
        }
        QVERIFY(m_ctl->nextMissionCode().startsWith("NVA-"));
        QCOMPARE(AirlineDialog(m_ctl->data()).settings().crewLimits.maxDutyHours, 0);
        QCOMPARE(m_ctl->data().settings.crewLimits.minRestHours, 10);

        MissionDialog mission(std::nullopt, m_ctl.get());
        QCOMPARE(mission.resultMission().captainName, QString("Capt. A. Pilot"));
        bool offered = false;
        for (auto* box : mission.findChildren<QComboBox*>()) offered |= box->isEditable() && box->findText("Capt. A. Pilot") >= 0;
        QVERIFY(offered);

        Mission m = m_ctl->data().missions.first();
        m.captainName = "Capt. A. Pilot";
        const QString text = buildPlainTextBriefing(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m));
        QVERIFY(text.contains("NOVA AIR -- FLIGHT DISPATCH"));
        QVERIFY(text.contains("Capt. A. Pilot (LIC ATPL-77)"));
        MainWindow w(m_ctl.get());
        QVERIFY(w.windowTitle().startsWith("Nova Air"));
    }

    void noticesArePastedAndPrinted() {
        const Mission m = m_ctl->data().missions.first();
        const Airport dep = *m_ctl->findAirport(m.departureAirportId);
        NoticesDialog dlg({dep});
        QCOMPARE(dlg.addPasted("nothing"), 0);
        const QString etd = parseUtcDateTime(m.departureDateTimeUtc).toString("yyMMdd") + "0000";
        const QString text = QString("A0001/26 NOTAMN\nA) %1 B) %2 C) PERM\nE) PAPI RWY 25 U/S\n\nA0002/26 NOTAMN\nA) ZZZZ B) %2 C) PERM\nE) AD CLSD\n").arg(dep.icao, etd);
        QCOMPARE(dlg.addPasted(text), 1);
        QCOMPARE(dlg.addPasted(text), 0); // there already
        const auto all = dlg.notices();
        QCOMPARE(all.value(dep.icao).size(), 1);
        m_ctl->saveNotices(all);
        const auto doc = createBriefingDocument(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m));
        QVERIFY2(doc->toPlainText().contains("A0001/26: PAPI RWY 25 U/S"), qPrintable(doc->toPlainText().left(3000)));
        AirportDialog edit(*m_ctl->findAirport(dep.id));
        QCOMPARE(edit.resultAirport().notices.size(), 1); // editing the airport keeps them
    }

    void airlineColourIsKeptAndPrinted() {
        QCOMPARE(readableOn(QColor("#0a246a")), QColor(Qt::white));
        QCOMPARE(readableOn(QColor("#ffcc00")), QColor(Qt::black));
        AirlineDialog dlg(m_ctl->data());
        dlg.setColour("nonsense");
        QVERIFY(dlg.settings().airlineColour.isEmpty());
        dlg.setColour("#FFCC00");
        for (auto* spin : dlg.findChildren<QSpinBox*>()) if (spin->suffix() == " ft") spin->setValue(1500);
        QVERIFY(m_ctl->saveSettings(dlg.defaultCaptain(), dlg.settings()));
        const Mission m = m_ctl->data().missions.first();
        const MissionInputs in = m_ctl->inputsFor(m);
        QCOMPARE(in.airlineColour, QString("#ffcc00"));
        QCOMPARE(in.minimums.ceilingFt, 1500);
        const auto bars = [&](const MissionInputs& with) {
            QSet<QString> colours;
            const auto doc = createBriefingDocument(m, with, m_ctl->computeMetrics(m));
            for (QTextFrame* frame : doc->rootFrame()->childFrames()) {
                auto* table = qobject_cast<QTextTable*>(frame);
                if (table && table->format().hasProperty(kSectionHeading)) colours << table->cellAt(0, 0).format().background().color().name();
            }
            return colours;
        };
        QCOMPARE(bars(in), QSet<QString>{"#ffcc00"});
        MissionInputs without = in;
        without.airlineColour.clear();
        QCOMPARE(bars(without), QSet<QString>{"#e2e2e2"});
    }

    void airlineLogoIsKeptAndPrinted() {
        QImage picture(2000, 500, QImage::Format_RGB32);
        picture.fill(QColor("#0a246a"));
        AirlineDialog dlg(m_ctl->data());
        QVERIFY(dlg.settings().airlineLogo.isEmpty());
        QVERIFY(AirlineDialog::logoFromPicture(QImage()).isEmpty());
        dlg.setLogo(AirlineDialog::logoFromPicture(picture));
        QVERIFY(m_ctl->saveAirline(dlg.defaultCaptain(), dlg.settings(), dlg.crew()));
        const Mission m = m_ctl->data().missions.first();
        const auto doc = createBriefingDocument(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m));
        const QImage printed = doc->resource(QTextDocument::ImageResource, QUrl("logo.png")).value<QImage>();
        QCOMPARE(printed.size(), QSize(640, 160));
        AirlineDialog again(m_ctl->data());
        again.setLogo({});
        QVERIFY(again.settings().airlineLogo.isEmpty());
    }

    // The extra fuel of an aircraft profile is in the total, so it has to be in the list as well.
    void briefingsListTheExtraFuel() {
        const Mission m = m_ctl->data().missions.first();
        const MissionInputs inputs = m_ctl->inputsFor(m);
        MissionMetrics metrics = m_ctl->computeMetrics(m);
        QVERIFY(metrics.fuel.available);
        metrics.fuel.extraFuelLbs = 0;
        QVERIFY(!buildPlainTextBriefing(m, inputs, metrics).contains("EXTRA"));
        QVERIFY(!createBriefingDocument(m, inputs, metrics)->toPlainText().contains("EXTRA FUEL"));
        metrics.fuel.extraFuelLbs = 321;
        QVERIFY(buildPlainTextBriefing(m, inputs, metrics).contains("EXTRA        : 321 LB"));
        const QString printed = createBriefingDocument(m, inputs, metrics)->toPlainText();
        QVERIFY(printed.contains("EXTRA FUEL") && printed.contains("321 LB"));
    }

    // No weight may stay behind in pounds, apart from the total, which has both.
    void briefingsCanBeInKilograms() {
        Mission m = m_ctl->data().missions.first();
        m.postFlight.recorded = true;
        m.postFlight.fuelOutLbs = 5000;
        m.postFlight.fuelInLbs = 2000;
        m.extraFuelLbs = 301;
        const Aircraft* jet = exampleJet();
        QVERIFY(jet);
        m.aircraftId = jet->id;
        const MissionInputs inputs = m_ctl->inputsFor(m);
        const MissionMetrics metrics = m_ctl->computeMetrics(m);
        QVERIFY(metrics.fuel.available && metrics.wb.available);
        setWeightUnit(WeightUnit::Kilograms);
        const auto back = qScopeGuard([]() { setWeightUnit(WeightUnit::Pounds); });
        static const QRegularExpression bothUnits(R"(\(-?\d+ LB\))"), pounds(R"(\bLB\b)");
        for (QString text : {buildPlainTextBriefing(m, inputs, metrics), createBriefingDocument(m, inputs, metrics)->toPlainText()}) {
            QVERIFY(text.contains(QString("%1 KG").arg(lbsToKg(metrics.fuel.totalRequiredLbs))));
            QVERIFY(text.contains(QString::number(lbsToKg(3000)) + " KG")); // used
            text.remove(bothUnits);
            const auto left = pounds.match(text);
            QVERIFY2(!left.hasMatch(), qPrintable(text.mid(std::max<qsizetype>(0, left.capturedStart() - 80), 120)));
        }
        MissionDialog dlg(m, m_ctl.get());
        QVERIFY(dlg.resultMission().extraFuelLbs == 301); // opened and saved: the same pounds
    }

    // Fuel used is from block to block, so the plan next to it needs the taxi fuel too.
    void briefingsCompareTheFuelUsedWithTaxiAndTrip() {
        Mission m = m_ctl->data().missions.first();
        m.postFlight.recorded = true;
        m.postFlight.fuelOutLbs = 5000;
        m.postFlight.fuelInLbs = 2000;
        const MissionInputs inputs = m_ctl->inputsFor(m);
        MissionMetrics metrics = m_ctl->computeMetrics(m);
        QVERIFY(metrics.fuel.available);
        metrics.fuel.taxiFuelLbs = 111;
        metrics.fuel.tripFuelLbs = 2000;
        QVERIFY(buildPlainTextBriefing(m, inputs, metrics).contains("PLANNED TAXI+TRIP 2111 LB"));
        const QString printed = createBriefingDocument(m, inputs, metrics)->toPlainText();
        QVERIFY(printed.contains("PLAN TAXI+TRIP 2111"));
    }

    void missionDialogKeepsFlapsAndAntiIce() {
        const Aircraft* ac = exampleJet();
        QVERIFY(ac);
        Mission m = m_ctl->data().missions.first();
        const QString otherAircraft = m.aircraftId;
        QVERIFY(otherAircraft != ac->id);
        m.aircraftId = ac->id;
        m.takeoffFlaps = "UP";
        m.antiIce = true;
        MissionDialog dlg(m, m_ctl.get());
        QCOMPARE(dlg.resultMission().takeoffFlaps, QString("UP"));
        QVERIFY(dlg.resultMission().landingFlaps.isEmpty());
        QVERIFY(dlg.resultMission().antiIce);

        QComboBox* flaps = nullptr;
        QComboBox* aircraft = nullptr;
        for (auto* c : dlg.findChildren<QComboBox*>()) {
            if (c->itemText(0) == "Standard (10)") flaps = c;
            if (c->findData(ac->id) >= 0) aircraft = c;
        }
        QVERIFY(flaps && aircraft);
        QCOMPARE(flaps->count(), 3);

        // The window for trying other conditions starts with the choices of the mission.
        PerformanceTablesDialog tables(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m));
        const auto labels = tables.findChildren<QLabel*>();
        QVERIFY(std::any_of(labels.begin(), labels.end(), [](const QLabel* l) { return l->text().contains("[FLAPS UP | A/I ON]"); }));
        QVERIFY(createBriefingDocument(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m))->toPlainText().contains("FLAPS UP | ANTI-ICE ON"));

        const QJsonObject tablet = kneeboardJson(m, m_ctl->inputsFor(m), m_ctl->computeMetrics(m), false);
        const QByteArray cards = QJsonDocument(tablet).toJson();
        QVERIFY2(cards.contains("UP, anti-ice on"), cards.constData());

        // Another type without this setting forgets it.
        aircraft->setCurrentIndex(aircraft->findData(otherAircraft));
        QVERIFY(dlg.resultMission().takeoffFlaps.isEmpty());
        QVERIFY(!flaps->isEnabled());
    }

    void anotherAirportForgetsTheRunway() {
        Mission m = m_ctl->data().missions.first();
        m.departureRunway = "25";
        m.arrivalRunway = "04";
        MissionDialog dlg(m, m_ctl.get());
        QCOMPARE(dlg.resultMission().departureRunway, QString("25"));
        QCOMPARE(dlg.resultMission().arrivalRunway, QString("04"));
        for (QPushButton* b : dlg.findChildren<QPushButton*>()) {
            if (b->text() == "<->") b->click();
        }
        QCOMPARE(dlg.resultMission().departureAirportId, m.arrivalAirportId);
        QVERIFY(dlg.resultMission().departureRunway.isEmpty()); // Auto
        QVERIFY(dlg.resultMission().arrivalRunway.isEmpty());
    }

    // The tables are filled again whenever data changes, also while the question is open.
    void maintenanceIsMarkedWhileTheTableChanges() {
        Aircraft ac = m_ctl->data().aircraft.first();
        MaintenanceItem item;
        item.name = "Test item";
        item.intervalDays = 30;
        item.lastDoneDate = "2026-01-01";
        ac.maintenance = {item};
        QVERIFY(m_ctl->saveAircraft(ac));
        MaintenanceTab tab(m_ctl.get());
        tab.show();
        QTableWidget* items = nullptr;
        for (QTableWidget* t : tab.findChildren<QTableWidget*>()) {
            if (t->horizontalHeaderItem(0)->text() == "Item") items = t;
        }
        QVERIFY(items && items->rowCount() == 1);
        items->setCurrentCell(0, 0);
        QTimer::singleShot(0, this, [this]() {
            m_ctl->reloadAircraftFiles();
            QCoreApplication::processEvents();
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->button(QMessageBox::Yes)->click();
        });
        for (QPushButton* b : tab.findChildren<QPushButton*>()) {
            if (b->text().startsWith("Mark Selected")) b->click();
        }
        QVERIFY(m_ctl->findAircraft(ac.id)->maintenance.first().lastDoneDate > "2026-01-01");
    }

    void tabsRefreshOnceWhenShown() {
        QWidget tab;
        int runs = 0;
        RefreshWhenShown refresh(&tab, [&runs]() { ++runs; });
        refresh.request();
        refresh.request();
        QCOMPARE(runs, 0); // hidden: waits
        tab.show();
        QCOMPARE(runs, 1);
        refresh.request();
        QCOMPARE(runs, 2);
    }

    void weekViewShowsMissionsOfTheWeek() {
        const Mission m = m_ctl->data().missions.first();
        FleetScheduleWidget week(m_ctl.get());
        week.resize(1000, 400);
        const QDate day = parseUtcDateTime(m.departureDateTimeUtc).date();
        week.setFirstDay(day.addDays(-2));
        const QRectF bar = week.barOf(m.id);
        QVERIFY(bar.width() > 3 && bar.left() > 190);
        QSignalSpy selected(&week, &FleetScheduleWidget::missionSelected);
        QTest::mouseClick(&week, Qt::LeftButton, {}, bar.center().toPoint());
        QCOMPARE(selected.size(), 1);
        QCOMPARE(selected.first().first().toString(), m.id);
        week.grab();
        week.setFirstDay(day.addDays(30));
        QVERIFY(week.barOf(m.id).isNull());
    }

    void defectsAreReportedAndDeferred() {
        const Aircraft ac = m_ctl->data().aircraft.first();
        Defect d;
        QVERIFY(!m_ctl->saveDefect(ac.id, d)); // nothing written
        d.text = " Weather radar\n inoperative ";
        d.missionCode = "VA-1";
        QVERIFY(m_ctl->saveDefect(ac.id, d));
        const int onTheGround = m_ctl->computeOpsStats().maintenanceDue;
        const Defect saved = m_ctl->findAircraft(ac.id)->defects.last();
        QCOMPARE(saved.text, QString("Weather radar inoperative"));
        QVERIFY(!saved.id.isEmpty() && !saved.reportedOn.isEmpty());

        MaintenanceTab tab(m_ctl.get());
        tab.show();
        const auto tables = tab.findChildren<QTableWidget*>();
        const auto log = std::find_if(tables.cbegin(), tables.cend(), [](QTableWidget* t) { return t->horizontalHeaderItem(0)->text() == "Reported"; });
        QVERIFY(log != tables.cend());
        QTRY_COMPARE((*log)->rowCount(), 1);
        QCOMPARE((*log)->item(0, 1)->text(), QString("NOT CLEARED"));

        DefectDialog dialog(saved, ac.tailNumber, QDate::currentDate());
        QVERIFY(dialog.defect().deferredTo.isEmpty());
        for (QPushButton* b : dialog.findChildren<QPushButton*>()) if (b->text().startsWith("C ")) b->click();
        const Defect deferred = dialog.defect();
        QCOMPARE(deferred.id, saved.id);
        QCOMPARE(deferred.deferredTo, QDate::fromString(saved.reportedOn, Qt::ISODate).addDays(10).toString(Qt::ISODate));
        QVERIFY(m_ctl->saveDefect(ac.id, deferred));
        QCOMPARE(m_ctl->findAircraft(ac.id)->defects.size(), 1); // the same one
        QCOMPARE(m_ctl->computeOpsStats().maintenanceDue, onTheGround - 1);
        QTRY_COMPARE((*log)->item(0, 1)->text(), QString("DEFERRED"));

        Defect fixed = deferred;
        fixed.fixedOn = fixed.reportedOn;
        QVERIFY(m_ctl->saveDefect(ac.id, fixed));
        QTRY_COMPARE((*log)->rowCount(), 0);

        // Editing the aircraft keeps its log
        AircraftDialog edit(*m_ctl->findAircraft(ac.id), {});
        QCOMPARE(edit.resultAircraft().defects.size(), 1);
    }

    void repeatWindowCountsTheMissions() {
        Mission m = m_ctl->data().missions.first();
        m.status = MissionStatus::Scheduled;
        m.departureDateTimeUtc = "2032-03-01T10:00"; // a Monday
        QVERIFY(m_ctl->saveMission(m));
        RepeatDialog dialog(m_ctl.get(), m.id);
        const RepeatRequest r = dialog.request();
        QCOMPARE(r.weekdays, QSet<int>{1});
        QCOMPARE(m_ctl->planRepeats(r).size(), 4); // four weeks from the next day on
        QPushButton* create = nullptr;
        for (QPushButton* b : dialog.findChildren<QPushButton*>()) if (b->text().startsWith("Create")) create = b;
        QVERIFY(create && create->isEnabled());
        QCOMPARE(create->text(), QString("Create 4 Mission(s)"));
        for (QCheckBox* box : dialog.findChildren<QCheckBox*>()) box->setChecked(false);
        QVERIFY(!create->isEnabled());
    }

    void missionsAreDraggedInTheWeekView() {
        Mission m = m_ctl->data().missions.first();
        m.status = MissionStatus::Scheduled;
        m.captainName = "A. Rowe";
        m.departureDateTimeUtc = "2031-03-05T10:07";
        QVERIFY(m_ctl->saveMission(m));
        Aircraft other = *m_ctl->findAircraft(m.aircraftId);
        other.id.clear();
        other.tailNumber = "ZZ-DRAG"; // the last row but one
        const auto saved = m_ctl->saveAircraft(other);
        QVERIFY(saved);

        FleetScheduleWidget week(m_ctl.get());
        week.resize(190 + 7 * 192, 600); // 192 pixels a day: 7.5 minutes each
        week.setFirstDay(QDate(2031, 3, 3));
        const QPoint start = week.barOf(m.id).center().toPoint();
        QSignalSpy moved(&week, &FleetScheduleWidget::missionMoved);
        const auto drag = [&](const QPoint& to) {
            QTest::mousePress(&week, Qt::LeftButton, {}, start);
            QTest::mouseMove(&week, to);
            week.grab();
        };
        drag(start + QPoint(16, 0)); // two hours later, on the quarter hour
        QTest::mouseRelease(&week, Qt::LeftButton, {}, start + QPoint(16, 0));
        QCOMPARE(moved.size(), 1);
        QCOMPARE(moved.last()[1].toString(), m.aircraftId);
        QCOMPARE(moved.last()[2].toDateTime(), QDateTime(QDate(2031, 3, 5), QTime(12, 0), QTimeZone::utc()));

        const QPoint lastRow(start.x(), week.minimumHeight() - 2 - 34 - 17); // the row above "No aircraft"
        drag(lastRow);
        QTest::mouseRelease(&week, Qt::LeftButton, {}, lastRow);
        QCOMPARE(moved.size(), 2);
        QCOMPARE(moved.last()[1].toString(), saved->id);
        QCOMPARE(moved.last()[2].toDateTime(), QDateTime(QDate(2031, 3, 5), QTime(10, 7), QTimeZone::utc()));

        drag(lastRow);
        QTest::keyClick(&week, Qt::Key_Escape);
        QTest::mouseRelease(&week, Qt::LeftButton, {}, lastRow);
        QCOMPARE(moved.size(), 2);

        week.setByPilot(true);
        QVERIFY(!week.barOf(m.id).isNull());
        week.grab();
        // The board saves it
        OperationsTab board(m_ctl.get());
        emit board.findChild<FleetScheduleWidget*>()->missionMoved(m.id, saved->id, QDateTime(QDate(2031, 3, 6), QTime(8, 0), QTimeZone::utc()));
        QCOMPARE(m_ctl->findMission(m.id)->aircraftId, saved->id);
        QCOMPARE(m_ctl->findMission(m.id)->departureDateTimeUtc, QString("2031-03-06T08:00"));
        QVERIFY(m_ctl->undo());
        QCOMPARE(m_ctl->findMission(m.id)->departureDateTimeUtc, QString("2031-03-05T10:07"));
    }

    void webViewDialogStartsSwitchedOff() {
        WeatherWebServer server(m_ctl.get());
        WebViewDialog dlg(m_ctl.get(), &server);
        QVERIFY(!server.isRunning());
        QVERIFY(dlg.findChild<QSpinBox*>()->isEnabled());
        dlg.findChild<QSpinBox*>()->setValue(8999);
        dlg.findChild<QCheckBox*>()->setChecked(true);
        QCOMPARE(m_ctl->data().settings.webServerPort, 8999);
        QVERIFY(m_ctl->data().settings.webServerAutoStart);
    }

    void mapFitsRouteAcrossTheDateLine() {
        FlightWeatherMapWidget map(nullptr);
        map.resize(900, 600);
        RouteNode tokyo, sanFrancisco;
        tokyo.latitude = 35.55;
        tokyo.longitude = 139.78;
        sanFrancisco.latitude = 37.62;
        sanFrancisco.longitude = -122.38;
        map.setMissionRoute("T", "", {tokyo, sanFrancisco}, nullptr, {});
        map.fitToRoute();
        const QPointF a = map.latLonToScreen(tokyo.latitude, tokyo.longitude);
        const QPointF b = map.latLonToScreen(sanFrancisco.latitude, sanFrancisco.longitude);
        QVERIFY(a.x() > 0 && a.x() < b.x() && b.x() < 900); // Tokyo left, San Francisco right
        QVERIFY(b.x() - a.x() > 500);                       // and zoomed in on the Pacific
    }

    void forecastIsDrawnOutsideTheLiveRadarOnly() {
        auto forecast = QSharedPointer<WeatherForecast>::create();
        forecast->validUtc = QDateTime::currentDateTimeUtc();
        ForecastGrid& rain = forecast->rainMmPerHour;
        rain.columns = 4;
        rain.rows = 3;
        rain.stepDeg = 90.0;
        rain.values = QList<float>(12, 5.0f); // 5 mm/h everywhere
        forecast->cloudLowPct = forecast->cloudMidPct = forecast->cloudHighPct = forecast->cloudMaxPct = rain;

        FlightWeatherMapWidget map(nullptr);
        map.resize(900, 600);
        map.setBasemapStyle(MapBasemapStyle::OsmStandard);
        XPlaneAircraftState st;
        st.valid = true;
        st.latitude = 43.66;
        st.longitude = 7.21;
        map.setLinkStatus(XPlaneLinkState::Live, "TEST");
        map.setAircraftState(st);
        map.centerOnLatLon(43.66, 7.21);
        const QPoint inside = map.latLonToScreen(44.5, 8.0).toPoint();
        const QPoint outside = map.latLonToScreen(46.3, 8.0).toPoint();
        QVERIFY(map.rect().contains(outside));
        const QImage before = map.grab().toImage();
        map.setForecast(forecast);
        const QImage after = map.grab().toImage();
        QCOMPARE(after.pixel(inside), before.pixel(inside));
        QVERIFY(after.pixel(outside) != before.pixel(outside));
        map.setShowForecast(false);
        QCOMPARE(map.grab().toImage().pixel(outside), before.pixel(outside));

        // Other layers cover the live radar's area too
        auto cover = QSharedPointer<WeatherField>::create();
        cover->values = rain;
        cover->values.values.fill(100.0f);
        map.setShowForecast(true);
        map.setWeatherLayer(WeatherLayer::CloudCover, 0, cover);
        const QImage covered = map.grab().toImage();
        QVERIFY(covered.pixel(inside) != before.pixel(inside));
        QVERIFY(covered.pixel(outside) != before.pixel(outside));
        map.setWeatherLayer(WeatherLayer::CloudTops, 0); // no file: nothing is drawn
        QCOMPARE(map.grab().toImage().pixel(inside), before.pixel(inside));
    }

    void weatherLayerPickerOffersTheLevels() {
        FlightTrackerTab tab(m_ctl.get());
        tab.show();
        QComboBox* layers = nullptr;
        for (auto* box : tab.findChildren<QComboBox*>()) if (box->findText("Cloud tops") >= 0) layers = box;
        QVERIFY(layers);
        const auto levels = [&tab]() -> QComboBox* {
            for (auto* box : tab.findChildren<QComboBox*>()) if (box->findText("FL340") >= 0) return box;
            return nullptr;
        };
        QVERIFY(!levels());
        for (int i = 0; i < layers->count(); ++i) layers->setCurrentIndex(i);
        layers->setCurrentText("Wind");
        QVERIFY(levels());
        QCOMPARE(levels()->currentText(), QString("FL340"));
    }

    void weatherTableSelectionSurvivesRefresh() {
        Mission m;
        m.missionCode = "VA-WX-1";
        m.status = MissionStatus::Scheduled;
        m.departureAirportId = m_ctl->data().airports.at(0).id;
        m.arrivalAirportId = m_ctl->data().airports.at(1).id;
        m.aircraftId = m_ctl->data().aircraft.at(0).id;
        m.captainName = "Capt. Test";
        m.departureDateTimeUtc = "2026-12-20T09:00";
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        m_ctl->setTrackedMissionId(saved->id);
        FlightTrackerTab tab(m_ctl.get());
        tab.show();
        auto* table = tab.findChild<QTableWidget*>("routeWeather");
        QVERIFY(table && table->rowCount() >= 2);
        table->selectRow(1);
        const QString picked = table->item(1, 0)->text();
        emit m_ctl->dataChanged(); // any data change refreshes the table
        const auto rows = table->selectionModel()->selectedRows();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(table->item(rows.first().row(), 0)->text(), picked);
        QCOMPARE(table->currentRow(), rows.first().row());
    }

    void flightTrackerTabRendersMapAndWeather() {
        FlightTrackerTab tab(m_ctl.get());
        tab.show();
        tab.resize(1100, 720);
        auto* map = tab.findChild<FlightWeatherMapWidget*>();
        QVERIFY(map);

        XPlaneAircraftState ac;
        ac.valid = true;
        ac.latitude = 49.5;
        ac.longitude = 5.0;
        ac.altitudeMslFt = 28000;
        ac.groundSpeedKts = 320;
        ac.headingTrueDeg = 75;
        ac.trackTrueDeg = 73;
        ac.windDirTrueDeg = 260;
        ac.windSpeedKts = 35;
        map->setAircraftState(ac);

        XPlaneRadarCell cell;
        cell.latitude = 49.6;
        cell.longitude = 5.2;
        cell.cloudRatio = 0.8;
        cell.precipRatio = 0.6;
        cell.cloudBaseFt = 3000;
        cell.cloudTopFt = 18000;
        map->setRadarCells({cell});

        // Pre-seed a 256x256 PNG tile into the local OSM cache and exercise all 3 basemap styles
        QImage tileImg(256, 256, QImage::Format_RGB32);
        tileImg.fill(QColor("#e8eef4"));
        QByteArray pngBytes;
        {
            QBuffer buf(&pngBytes);
            buf.open(QIODevice::WriteOnly);
            QVERIFY(tileImg.save(&buf, "PNG"));
        }
        const int tx = mercator::lonToTileX(5.0, 7);
        const int ty = mercator::latToTileY(49.5, 7);
        const QString cachedTile = m_ctl->osmTileProvider()->tileCacheFilePath(7, tx, ty);
        QVERIFY(QDir().mkpath(QFileInfo(cachedTile).absolutePath()));
        {
            QFile f(cachedTile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(pngBytes), pngBytes.size());
        }

        map->centerOnLatLon(49.5, 5.0);
        for (const auto style : {MapBasemapStyle::OsmStandard,
                                 MapBasemapStyle::OsmDarkRadar,
                                 MapBasemapStyle::TacticalOffline}) {
            map->setBasemapStyle(style);
            QVERIFY(map->basemapStyle() == style);
            const QPixmap shot = tab.grab();
            QVERIFY(!shot.isNull());
            QCOMPARE(shot.width(), 1100);
        }
    }

    void weatherChartsDialogAndPainterRenderAllTabs() {
        // Offline Natural Earth 1:50m vector map loads cleanly from static resource
        QVERIFY(worldMapData().isLoaded());
        QVERIFY(worldMapData().land.size() > 1000);
        QVERIFY(worldMapData().lakes.size() > 100);
        QVERIFY(worldMapData().borders.size() > 100);

        // Multi-level UAD picker returns cruise-1, cruise, cruise+1 around cruise altitude
        QCOMPARE(uadLevelsAroundCruise(24000).size(), 3);

        // Date-line framing stays in one contiguous west..east span
        RouteNode tokyo, sfo;
        tokyo.ident = "RJTT"; tokyo.latitude = 35.55; tokyo.longitude = 139.78;
        sfo.ident = "KSFO";   sfo.latitude = 37.62;   sfo.longitude = -122.38;
        const ChartArea pac = chartAreaForRoute({tokyo, sfo});
        QVERIFY(pac.east > pac.west);
        QVERIFY(pac.east - pac.west < 200.0);
        QVERIFY(pac.north > 37.62 && pac.south < 35.55);

        // Exercise all 4 painters directly (Route, SIGWX, UAD, Vertical Profile + tooltips + narrow guards)
        WeatherChartView view;
        RouteNode dep, arr;
        dep.ident = "LFPB"; dep.latitude = 48.97; dep.longitude = 2.44;
        arr.ident = "EDDP"; arr.latitude = 51.42; arr.longitude = 12.24;
        arr.cumulativeNm = geo::greatCircleNm(dep.latitude, dep.longitude, arr.latitude, arr.longitude);
        view.missionCode = "VA-2612-001";
        view.route = {dep, arr};
        view.departureIcao = "LFPB";
        view.arrivalIcao = "EDDP";
        view.departureElevFt = 220;
        view.arrivalElevFt = 470;
        view.area = chartAreaForRoute(view.route);
        view.cruiseAltitudeFt = 34000;
        view.validUtc = QDateTime(QDate(2026, 12, 16), QTime(18, 0), QTimeZone::utc());

        SignificantWeather wx;
        wx.north = view.area.north;
        wx.west = view.area.west;
        wx.stepDeg = 0.5;
        wx.rows = 12;
        wx.columns = 20;
        wx.cells = QList<quint8>(wx.rows * wx.columns, 0);
        for (int r = 4; r <= 6; ++r) {
            for (int c = 6; c <= 8; ++c) wx.cells[r * wx.columns + c] |= SignificantWeather::Storm;
            for (int c = 11; c <= 14; ++c) wx.cells[r * wx.columns + c] |= SignificantWeather::Turbulence;
        }
        SignificantArea cb;
        cb.kind = SignificantArea::Kind::Storm;
        cb.baseFt = 4000; cb.topFt = 38000; cb.value = 35.0; cb.onRoute = true;
        cb.latitude = 50.0; cb.longitude = 5.5; cb.cells = 9;
        SignificantArea cat;
        cat.kind = SignificantArea::Kind::Turbulence;
        cat.baseFt = 32000; cat.topFt = 36000; cat.value = 0.30; cat.onRoute = true;
        cat.latitude = 50.2; cat.longitude = 9.5; cat.cells = 12;
        wx.areas << cb << cat;

        WeatherField wind, temp;
        wind.layer = WeatherLayer::Wind;
        wind.values.columns = wind.windEast.columns = wind.windNorth.columns = 4;
        wind.values.rows = wind.windEast.rows = wind.windNorth.rows = 3;
        wind.values.stepDeg = wind.windEast.stepDeg = wind.windNorth.stepDeg = 90.0;
        wind.values.values = QList<float>(12, 65.0f);
        wind.windEast.values = QList<float>(12, 65.0f);
        wind.windNorth.values = QList<float>(12, 0.0f);
        temp.layer = WeatherLayer::Temperature;
        temp.values = wind.values;
        temp.values.values = QList<float>(12, -50.0f);

        RouteCrossSection section;
        section.validUtc = view.validUtc;
        section.points = sampleRoute(view.route, 20.0, 40);
        section.altitudesFt = {10000, 18000, 24000, 34000};
        const qsizetype nCells = section.altitudesFt.size() * section.points.size();
        section.headwindKts = QList<float>(nCells, -30.0f);
        section.windDirDeg = QList<float>(nCells, 270.0f);
        section.windSpeedKts = QList<float>(nCells, 65.0f);
        section.tempC = QList<float>(nCells, -42.0f);
        section.turbulenceAltitudesFt = section.altitudesFt;
        section.turbulenceEdr = QList<float>(nCells, 0.05f);
        section.lowCloud = section.midCloud = section.highCloud = section.storms = QList<CloudSpan>(section.points.size());
        section.rainMmPerHour = QList<float>(section.points.size(), 0.0f);

        RouteProfileView prof;
        prof.departure = "LFPB";
        prof.arrival = "EDDP";
        prof.cruiseAltitudeFt = 34000;

        QImage canvas(960, 580, QImage::Format_RGB32);
        {
            QPainter p(&canvas);
            paintRouteChart(p, canvas.rect(), view);
            paintSignificantWeatherChart(p, canvas.rect(), wx, view);
            paintSignificantWeatherChart(p, QRectF(0, 0, 30, 30), wx, view); // narrow guard
            paintWindTempChart(p, canvas.rect(), &wind, &temp, 34000, view);
            paintWindTempChart(p, QRectF(0, 0, 30, 30), &wind, &temp, 34000, view);
            paintVerticalProfileChart(p, canvas.rect(), section, prof, view, true);
            paintVerticalProfileChart(p, QRectF(0, 0, 30, 30), section, prof, view, false);
        }
        const QString wtTip = describeWindTempChart(canvas.rect().center(), canvas.rect(), &wind, &temp, 34000, view);
        QVERIFY(wtTip.contains("270 deg / 65 kt"));
        QVERIFY(wtTip.contains("-50"));
        const QString sxTip = describeSignificantWeatherChart(canvas.rect().center(), canvas.rect(), wx, view);
        QVERIFY(!sxTip.isEmpty());
        const QString vpTip = describeVerticalProfileChart(canvas.rect().center(), canvas.rect(), section);
        QVERIFY(vpTip.contains("270 deg / 65 kt"));

        // Exercise WeatherChartsDialog across all 4 tabs offscreen
        const QString id = m_ctl->data().missions.first().id;
        WeatherChartsDialog dlg(m_ctl.get(), id);
        dlg.show();
        auto* tabs = dlg.findChild<QTabWidget*>();
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 4);
        for (int i = 0; i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            const QPixmap shot = dlg.grab();
            QVERIFY(!shot.isNull());
        }
        const QString pdf = m_dir->filePath("charts.pdf");
        QVERIFY(dlg.exportPdf(pdf));
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly) && file.readAll().startsWith("%PDF"));
        QVERIFY(!dlg.exportPdf(m_dir->filePath("no/such/folder/charts.pdf")));
    }

    void weatherChartsSayWhenThereIsNoForecast() {
        DispatchSettings settings = m_ctl->data().settings;
        settings.xplaneFolder = m_dir->path(); // a folder without forecast files
        QVERIFY(m_ctl->saveSettings({}, settings));
        WeatherChartsDialog dlg(m_ctl.get(), m_ctl->data().missions.first().id);
        QStringList texts;
        for (const QLabel* label : dlg.findChildren<QLabel*>()) texts << label->text();
        const QString all = texts.join("\n");
        QVERIFY(all.contains("NO X-PLANE FORECAST FOR THIS TIME"));
        QVERIFY(!all.contains("No storms")); // not known is not the same as good weather
    }

    void weatherIsLookedForOnTheWholeChart() {
        const ChartArea area{50.0, 40.0, 0.0, 15.0};
        const ChartArea wide = chartAreaWithMargins(area);
        QVERIFY(wide.west < area.west && wide.east > area.east);
        QVERIFY(wide.north >= area.north && wide.south <= area.south);

        // Turbulence over the whole area, with its middle beyond the edge of the chart: still labelled, and listed below
        WeatherChartView view;
        view.area = area;
        SignificantWeather wx;
        wx.north = wide.north;
        wx.west = wide.west - 30.0;
        wx.stepDeg = 1.0;
        wx.rows = static_cast<int>(wide.north - wide.south) + 1;
        wx.columns = static_cast<int>(wide.east - wx.west) + 1;
        wx.cells = QList<quint8>(static_cast<qsizetype>(wx.rows) * wx.columns, SignificantWeather::Turbulence);
        const auto draw = [&]() {
            QImage canvas(900, 600, QImage::Format_RGB32);
            QPainter p(&canvas);
            paintSignificantWeatherChart(p, canvas.rect(), wx, view);
            return canvas;
        };
        const QImage without = draw();
        SignificantArea a;
        a.kind = SignificantArea::Kind::Turbulence;
        a.baseFt = 32000;
        a.topFt = 36000;
        a.latitude = 45.0;
        a.longitude = wx.west + 5.0;
        a.cells = static_cast<int>(wx.cells.size());
        wx.areas << a;
        QVERIFY(draw() != without);
    }

    void weatherChartsHaveAButtonOnTheBriefing() {
        BriefingTab tab(m_ctl.get());
        tab.show();
        QSignalSpy asked(&tab, &BriefingTab::openRouteWeatherRequested);
        for (QPushButton* b : tab.findChildren<QPushButton*>()) {
            if (b->text() == "Weather Charts...") b->click();
        }
        QCOMPARE(asked.size(), 1);
    }

    void routeProfilePainterHandlesNarrowRects() {
        RouteCrossSection s;
        RouteNode dep; dep.ident = "LFPB"; dep.latitude = 48.97; dep.longitude = 2.44;
        RouteNode arr; arr.ident = "EDDP"; arr.latitude = 51.42; arr.longitude = 12.24;
        arr.cumulativeNm = geo::greatCircleNm(dep.latitude, dep.longitude, arr.latitude, arr.longitude);
        s.points = sampleRoute({dep, arr}, 20.0, 20);
        s.altitudesFt = {10000, 18000, 34000};
        const qsizetype nCells = s.altitudesFt.size() * s.points.size();
        s.headwindKts = QList<float>(nCells, -15.0f);
        s.tempC = QList<float>(nCells, -30.0f);
        s.turbulenceAltitudesFt = s.altitudesFt;
        s.turbulenceEdr = QList<float>(nCells, 0.05f);
        s.lowCloud = s.midCloud = s.highCloud = s.storms = QList<CloudSpan>(s.points.size());
        s.rainMmPerHour = QList<float>(s.points.size(), 0.0f);
        QVERIFY(s.isValid());

        RouteProfileView v;
        v.departure = "LFPB";
        v.arrival = "EDDP";
        v.cruiseAltitudeFt = 34000;

        QImage img(400, 300, QImage::Format_RGB32);
        {
            QPainter p(&img);
            paintRouteProfile(p, QRectF(0, 0, 60, 200), s, v);
            paintRouteProfile(p, QRectF(0, 0, 0, 0), s, v);
            paintRouteProfile(p, QRectF(0, 0, 300, 40), s, v);
            paintRouteProfile(p, QRectF(0, 0, 400, 300), s, v);
        }
        QVERIFY(describeRouteProfile(QPointF(10, 10), QRectF(0, 0, 60, 200), s).isEmpty());
        QVERIFY(describeRouteProfile(QPointF(0, 0), QRectF(0, 0, 0, 0), s).isEmpty());
        QVERIFY(describeRouteProfile(QPointF(100, 20), QRectF(0, 0, 300, 40), s).isEmpty());
        QVERIFY(!describeRouteProfile(QPointF(200, 150), QRectF(0, 0, 400, 300), s).isEmpty());

        // Malformed vector size is rejected by isValid()
        RouteCrossSection bad = s;
        bad.storms = {CloudSpan{}};
        QVERIFY(!bad.isValid());
    }

    void theCrewOverviewListsEveryPilotOnce() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QList<CrewStatusRow> pilots = m_ctl->crewStatus(now);
        QVERIFY(!pilots.isEmpty());
        QSet<QString> names;
        for (const CrewStatusRow& p : pilots) names << p.name.toLower();
        QCOMPARE(names.size(), pilots.size());
        CrewDialog dlg(pilots, m_ctl->data().settings.crewLimits, now);
        dlg.show();
        QCOMPARE(dlg.findChild<QTableWidget*>()->rowCount(), static_cast<int>(pilots.size()));
    }

    void aMissionIsSetUpInXPlane() {
        QTemporaryDir xp;
        const QDir root(xp.path());
        QVERIFY(root.mkpath("Aircraft/A") && root.mkpath("Aircraft/B") && root.mkpath("Resources"));
        Mission m = m_ctl->data().missions.first();
        const QString type = m_ctl->findAircraft(m.aircraftId)->icaoType;
        for (const auto& [path, icao] : {std::pair<QString, QString>{"Aircraft/A/a.acf", "ZZZZ"}, {"Aircraft/B/b.acf", type}}) {
            QFile f(root.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("P acf/_ICAO " + icao.toUtf8() + "\nP acf/_name " + path.toUtf8() + "\n");
        }
        DispatchSettings settings = m_ctl->data().settings;
        const QString before = settings.xplaneFolder;
        settings.xplaneFolder = xp.path();
        m_ctl->saveSettings(m_ctl->data().defaultCaptain, settings);
        Airport from = *m_ctl->findAirport(m.departureAirportId);
        from.parkingSpots = {ParkingSpot{"K1", from.latitude, from.longitude, 0.0, "tie_down", "", ""}, ParkingSpot{"K2", from.latitude, from.longitude, 0.0, "tie_down", "", ""}};
        QVERIFY(m_ctl->saveAirport(from));
        m.departureParking = "K2";
        QVERIFY(m_ctl->saveMission(m));
        {
            SimFlightDialog dlg(m_ctl.get(), m.id, nullptr, 1); // nothing listens there
            dlg.show();
            const SimFlight f = dlg.flight();
            QCOMPARE(f.stand, QString("K2"));
            QCOMPARE(f.airport, from.icao);
            QCOMPARE(f.aircraftFile, QString("Aircraft/B/b.acf")); // of the same type
            QCOMPARE(dlg.findChild<QComboBox*>("aircraft")->count(), 2);
            for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text() != "Close") QVERIFY(!b->isEnabled());
        }
        settings.xplaneFolder = before;
        m_ctl->saveSettings(m_ctl->data().defaultCaptain, settings);
    }

    void departureTimesAvoidTheClosedAirport() {
        Mission m = m_ctl->data().missions.first();
        Airport arr = *m_ctl->findAirport(m.arrivalAirportId);
        arr.timeZone = "UTC";
        const QDateTime eta = m_ctl->computeMetrics(m).etaUtc;
        // Closes half an hour before the planned arrival and opens four hours later
        arr.openingHours = eta.addSecs(4 * 3600).toString("HH:mm") + "-" + eta.addSecs(-1800).toString("HH:mm");
        DepartureTimesDialog dlg(m, m_ctl->findAirport(m.departureAirportId), &arr, [&](const Mission& then) {
            MissionInputs in = m_ctl->inputsFor(then);
            in.arr = &arr;
            return computeMissionMetrics(then, in);
        });
        dlg.show();
        auto* table = dlg.findChild<QTableWidget*>();
        QVERIFY(table->rowCount() > 24);
        const QDateTime planned = parseUtcDateTime(m.departureDateTimeUtc);
        QVERIFY(dlg.chosenTime().isValid() && dlg.chosenTime() < planned && dlg.chosenTime() >= planned.addSecs(-2 * 3600));
        bool found = false;
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, 0)->text() != "PLANNED") continue;
            found = table->item(row, 6)->text().contains("AIRPORT NOT OPEN");
        }
        QVERIFY(found);
        table->selectRow(0);
        QCOMPARE(dlg.chosenTime().toString("mm"), QString("00"));
    }

    void theAtcFlightPlanKeepsTheCallsign() {
        const Mission m = m_ctl->data().missions.first();
        QVERIFY(!m.aircraftId.isEmpty());
        {
            AtcFlightPlanDialog dlg(m_ctl.get(), m.id);
            dlg.show();
            auto* callsign = dlg.findChildren<QLineEdit*>().first();
            QCOMPARE(callsign->text(), QString(m_ctl->findAircraft(m.aircraftId)->tailNumber).remove('-'));
            callsign->setText("vla12");
            QVERIFY(dlg.findChild<QPlainTextEdit*>("plan")->toPlainText().startsWith("(FPL-VLA12-I"));
            for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text() == "Copy") b->click();
            QCOMPARE(QApplication::clipboard()->text(), dlg.plan().text);
        }
        QCOMPARE(m_ctl->findAircraft(m.aircraftId)->atc.callsign, QString("VLA12"));
        QVERIFY(m_ctl->findAircraft(m.aircraftId)->atc.equipment.isEmpty());
        AircraftDialog edited(*m_ctl->findAircraft(m.aircraftId), {}, nullptr);
        QCOMPARE(edited.resultAircraft().atc.callsign, QString("VLA12")); // that window does not lose it
        QCOMPARE(AtcFlightPlanDialog(m_ctl.get(), m.id).plan().callsign, QString("VLA12"));
    }

    void debriefShowsACompletedFlight() {
        const Mission m = completedFlight();
        QVERIFY(!m.id.isEmpty());

        // Not followed in X-Plane: the times and the fuel, and no diagram
        DebriefDialog dlg(m_ctl.get(), m.id);
        dlg.show();
        QVERIFY(dlg.findChild<QLabel*>("headline")->text().contains("BLOCK 1h 10m"));
        QVERIFY(dlg.findChild<QTextBrowser*>("figures")->toPlainText().contains("1000 LB"));
        QVERIFY(!dlg.findChild<DebriefChart*>());
        QTemporaryDir dir;
        QVERIFY(dlg.savePdf(dir.filePath("debrief.pdf")));
        QVERIFY(QFileInfo(dir.filePath("debrief.pdf")).size() > 2000);
        QVERIFY(!dlg.savePdf(dir.filePath("no-such-folder/debrief.pdf")));

        // The live tab offers it in place of the post-flight record that is there already
        m_ctl->setTrackedMissionId(m.id);
        FlightTrackerTab tab(m_ctl.get());
        tab.show();
        QCoreApplication::processEvents();
        QAction* action = nullptr;
        for (QAction* a : tab.menuActions()) if (a->text() == "Flight Debrief...") action = a;
        QVERIFY(action && action->isEnabled());
        QSignalSpy asked(&tab, &FlightTrackerTab::debriefRequested);
        action->trigger();
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.first().first().toString(), m.id);

        LogbookTab logbook(m_ctl.get());
        logbook.show();
        QPushButton* button = nullptr;
        for (auto* b : logbook.findChildren<QPushButton*>()) if (b->text() == "Flight Debrief...") button = b;
        QVERIFY(button && !button->isEnabled()); // no flight selected
        for (auto* t : logbook.findChildren<QTableWidget*>()) if (t->columnCount() == 12) t->selectRow(0);
        QVERIFY(button->isEnabled());

        // With a track: the diagram draws, with and without the fuel of older versions
        QList<TrackPoint> track;
        for (int i = 0; i <= 60; ++i) {
            TrackPoint p;
            p.latitude = 48.0 - i * 0.05;
            p.longitude = 2.0;
            p.altitudeMslFt = std::min({30000.0, i * 2500.0, (60 - i) * 2000.0});
            p.epochSec = 1000000 + i * 60;
            p.fuelLbs = 2000 - i * 15;
            track << p;
        }
        Debrief d;
        d.phases = flightPhases(track, 1000000, 1003600);
        d.reserveLbs = 600;
        for (const bool fuel : {true, false}) {
            if (!fuel) for (TrackPoint& p : track) p.fuelLbs = -1.0;
            DebriefChart chart(track, d);
            QCOMPARE(chart.hasFuel(), fuel);
            chart.resize(700, chart.height());
            const QImage quiet = chart.grab().toImage();
            chart.showTime(1001800);
            QVERIFY(chart.grab().toImage() != quiet);
        }
    }
};

int main(int argc, char* argv[]) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setOrganizationName("ApronDispatchTests");
    UiTest t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_ui.moc"
