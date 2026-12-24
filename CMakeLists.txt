cmake_minimum_required(VERSION 3.21)
project(ApronDispatch VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Network)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # Line numbers for crash reports, with paths that start at this folder. The program itself stays the same.
    add_compile_options($<$<CONFIG:Release>:-g1> -ffile-prefix-map=${CMAKE_SOURCE_DIR}/= -ffile-prefix-map=${CMAKE_BINARY_DIR}=build)
endif()

option(APRON_BUILD_TESTS "Build the unit tests" ON)
option(APRON_BUILD_PLUGIN "Build the native zero-Qt X-Plane 12 cockpit plugin" ON)
option(APRON_BUILD_TOOLS "Build command-line helper tools (recording replay)" ON)
option(APRON_SANITIZE "Stop on memory errors and undefined behaviour (GCC and Clang on Linux or macOS)" OFF)
if(APRON_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
    add_compile_definitions(_GLIBCXX_ASSERTIONS)
endif()

# ---------------------------------------------------------------------------
# Layer 1: Domain (pure C++20 models, weight & balance, performance tables, fuel & route math)
# Strictly isolated: links ONLY Qt6::Core (no Gui, no Widgets, no Network).
# ---------------------------------------------------------------------------
add_library(apron_domain STATIC
    resources/lang/lang.qrc
    src/domain/AppInfo.h
    src/domain/Language.h
    src/domain/Language.cpp
    src/domain/Models.h
    src/domain/MissionStatus.h
    src/domain/MissionStatus.cpp
    src/domain/Geo.h
    src/domain/Geo.cpp
    src/domain/RunwayPlanning.h
    src/domain/RunwayPlanning.cpp
    src/domain/AircraftSpec.h
    src/domain/AircraftSpec.cpp
    src/domain/WeightBalance.h
    src/domain/WeightBalance.cpp
    src/domain/FuelPlanner.h
    src/domain/FuelPlanner.cpp
    src/domain/PostFlight.h
    src/domain/PostFlight.cpp
    src/domain/BurnHistory.cpp
    src/domain/CalendarFile.cpp
    src/domain/ChartLink.cpp
    src/domain/Economy.cpp
    src/domain/FlightOffers.cpp
    src/domain/FlightStatistics.cpp
    src/domain/FmsPlan.cpp
    src/domain/NearbyAirports.cpp
    src/domain/OpeningHours.cpp
    src/domain/AtcFlightPlan.cpp
    src/domain/DepartureTimes.cpp
    src/domain/FuelStops.cpp
    src/domain/SimFlight.cpp
    src/domain/RandomPassenger.cpp
    src/domain/NavData.cpp
    src/domain/ArrivalBrief.cpp
    src/domain/DepartureCheck.cpp
    src/domain/Units.cpp
    src/domain/NavLog.cpp
    src/domain/Checklist.cpp
    src/domain/FlightTracking.h
    src/domain/FlightTracking.cpp
    src/domain/FlightRecorder.h
    src/domain/FlightRecorder.cpp
    src/domain/Debrief.h
    src/domain/Debrief.cpp
    src/domain/WeatherForecast.h
    src/domain/WeatherForecast.cpp
    src/domain/WeatherLayers.h
    src/domain/WeatherLayers.cpp
    src/domain/PerformanceTables.h
    src/domain/NextStep.cpp
    src/domain/PerformanceTables.cpp
    src/domain/RunwayPerformance.h
    src/domain/RunwayPerformance.cpp
    src/domain/Scheduling.h
    src/domain/Scheduling.cpp
    src/domain/LittleNavmapLink.h
    src/domain/LittleNavmapLink.cpp
    src/domain/SimBriefLink.h
    src/domain/SimBriefLink.cpp
    src/domain/RouteWeather.h
    src/domain/RouteFinder.cpp
    src/domain/RouteWeather.cpp
    src/domain/SignificantWeather.h
    src/domain/SignificantWeather.cpp
    src/domain/WeatherWatch.h
    src/domain/Visibility.cpp
    src/domain/WeatherWatch.cpp
    src/domain/WeatherSection.h
    src/domain/WeatherSection.cpp
    src/domain/QrCode.h
    src/domain/QrCode.cpp
    src/domain/AviationCalc.h
    src/domain/Daylight.h
    src/domain/Daylight.cpp
    src/domain/QuickFind.h
    src/domain/QuickFind.cpp
    src/domain/AirportNotices.h
    src/domain/AirportNotices.cpp
    src/domain/AirportRadio.cpp
    src/domain/Taf.cpp
    src/domain/WeatherWords.cpp
    src/domain/TechnicalLog.cpp
    src/domain/AviationCalc.cpp
    src/domain/MissionChanges.cpp
    src/domain/MissionMetrics.cpp
    src/domain/TextBriefing.cpp
)
target_include_directories(apron_domain PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(apron_domain PUBLIC Qt6::Core)

# ---------------------------------------------------------------------------
# Layer 2: Services (persistence store, AirportsAPI HTTP client, LNM XML parsers, X-Plane link)
# Strictly isolated from UI: links ONLY apron_domain + Qt6::Network + OpenJPEG.
# ---------------------------------------------------------------------------
add_library(apron_services STATIC
    src/services/DataStore.h
    src/services/JsonDataStore.h
    src/services/JsonDataStore.cpp
    src/services/DataFileFormat.cpp
    src/services/SeedData.cpp
    src/services/AircraftTypeFile.h
    src/services/AircraftTypeFile.cpp
    src/services/AircraftFileEditing.h
    src/services/AircraftFileEditing.cpp
    src/services/AirportsApiClient.h
    src/services/AirportsApiClient.cpp
    src/services/CrashReport.h
    src/services/CrashReport.cpp
    src/services/LogFile.h
    src/services/LogFile.cpp
    src/services/TrackFile.h
    src/services/TrackFile.cpp
    src/services/RunningCopy.h
    src/services/RunningCopy.cpp
    src/services/TrackExport.h
    src/services/TrackExport.cpp
    src/services/PassengerList.h
    src/services/PassengerList.cpp
    src/services/SimBriefImport.h
    src/services/SimBriefImport.cpp
    src/services/LnmPlanParser.h
    src/services/LnmPlanParser.cpp
    src/services/WeatherService.h
    src/services/WeatherService.cpp
    src/services/RunwayDatabase.h
    src/services/RunwayDatabase.cpp
    src/services/XPlaneAirportParser.h
    src/services/XPlaneAirportParser.cpp
    src/services/XPlaneClient.h
    src/services/XPlaneClient.cpp
    src/services/XPlaneWeatherReader.h
    src/services/XPlaneWeatherReader.cpp
    src/services/GribDecoder.h
    src/services/GribDecoder.cpp
    src/services/XPlaneForecastReader.h
    src/services/XPlaneForecastReader.cpp
    src/services/OsmTileProvider.h
    src/services/OsmTileProvider.cpp
    src/services/LocalHttpServer.h
    src/services/LocalHttpServer.cpp
    src/services/PluginLinkServer.h
    src/services/PluginLinkServer.cpp
    src/services/SimFlightStarter.h
    src/services/SimFlightStarter.cpp
    src/services/PluginInstaller.h
    src/services/NavDataFiles.cpp
    src/services/FmsPlanWriter.cpp
    src/services/PluginInstaller.cpp
    src/services/UpdateChecker.cpp
)
target_include_directories(apron_services PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(apron_services PUBLIC apron_domain Qt6::Network)

# OpenJPEG unpacks X-Plane's turbulence and storm files. Looked up directly because the CMake files of
# some Linux packages need the OpenJPEG command-line tools as well.
find_path(OPENJPEG_INCLUDE_DIR openjpeg.h
    PATH_SUFFIXES openjpeg-2.6 openjpeg-2.5 openjpeg-2.4 openjpeg-2.3)
find_library(OPENJPEG_LIBRARY openjp2)
if(NOT OPENJPEG_INCLUDE_DIR OR NOT OPENJPEG_LIBRARY)
    message(FATAL_ERROR "OpenJPEG 2 was not found. Install it first:\n"
        "  MSYS2:         pacman -S --needed mingw-w64-ucrt-x86_64-openjpeg2\n"
        "  Debian/Ubuntu: apt install libopenjp2-7-dev\n"
        "  macOS:         brew install openjpeg")
endif()
target_include_directories(apron_services SYSTEM PRIVATE ${OPENJPEG_INCLUDE_DIR})
target_link_libraries(apron_services PRIVATE ${OPENJPEG_LIBRARY})

# ---------------------------------------------------------------------------
# Layer 3: Application Controller & Qt Item Models (Model/View layer)
# Strictly isolated from Qt6::Widgets (uses Qt6::Gui only for font/color roles).
# ---------------------------------------------------------------------------
add_library(apron_app STATIC
    src/app/DispatchController.h
    src/app/DispatchController.cpp
    src/app/DispatchControllerDirectory.cpp
    src/app/DispatchControllerFlight.cpp
    src/app/DispatchControllerPlans.cpp
    src/app/DispatchControllerPlugin.cpp
    src/app/DispatchControllerWeather.cpp
    src/app/MissionTableModel.h
    src/app/MissionTableModel.cpp
    src/app/MissionFilterProxyModel.h
    src/app/MissionFilterProxyModel.cpp
    src/app/AirportTableModel.h
    src/app/AirportTableModel.cpp
    src/app/FleetTableModel.h
    src/app/FleetTableModel.cpp
    src/app/ChangeHistory.h
    src/app/PassengerTableModel.h
    src/app/PassengerTableModel.cpp
    src/app/Theme.h
    src/app/Theme.cpp
    src/app/RouteProfilePainter.h
    src/app/RouteProfilePainter.cpp
    src/app/WorldMapData.h
    src/app/WorldMapData.cpp
    src/app/worldmap.qrc
    src/app/WeatherChartPainter.h
    src/app/WeatherChartPainter.cpp
    src/app/KneeboardData.h
    src/app/KneeboardData.cpp
    src/app/WeatherWebServer.h
    src/app/WeatherWebServer.cpp
    src/app/WeatherWatchRunner.h
    src/app/WeatherWatchRunner.cpp
    src/web/web.qrc
)
target_include_directories(apron_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(apron_app PUBLIC apron_domain apron_services Qt6::Gui)

# ---------------------------------------------------------------------------
# Layer 4a: Printing (pure QTextDocument / QTextCursor / QTextTable, zero HTML)
# ---------------------------------------------------------------------------
add_library(apron_printing STATIC
    src/printing/BriefingDocument.h
    src/printing/BriefingDocument.cpp
    src/printing/Colours.cpp
    src/printing/LoadingGraph.h
    src/printing/LoadingGraph.cpp
    src/printing/RunwayDiagram.h
    src/printing/RunwayDiagram.cpp
    src/printing/TripSheet.h
    src/printing/TripSheet.cpp
)
target_include_directories(apron_printing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(apron_printing PUBLIC apron_domain Qt6::Gui Qt6::PrintSupport)

# ---------------------------------------------------------------------------
# Layer 4b: Native Desktop UI (Qt6 Widgets Views, Delegates & Dialogs)
# ---------------------------------------------------------------------------
add_library(apron_ui STATIC
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    src/ui/OperationsTab.h
    src/ui/OperationsTab.cpp
    src/ui/MissionsTab.h
    src/ui/MissionsTab.cpp
    src/ui/BriefingTab.h
    src/ui/BriefingTab.cpp
    src/ui/FlightWeatherMapWidget.h
    src/ui/FlightWeatherMapWidget.cpp
    src/ui/WeatherLayerPicker.h
    src/ui/WeatherLayerPicker.cpp
    src/ui/FlightTrackerTab.h
    src/ui/FlightTrackerTab.cpp
    src/ui/AirportsTab.h
    src/ui/AirportsTab.cpp
    src/ui/AirportLookupDialog.h
    src/ui/AirportLookupDialog.cpp
    src/ui/FleetTab.h
    src/ui/FleetTab.cpp
    src/ui/PlanningLaunch.h
    src/ui/PlanningLaunch.cpp
    src/ui/MissionDialog.h
    src/ui/MissionDialog.cpp
    src/ui/PassengerItemDelegate.h
    src/ui/PassengerItemDelegate.cpp
    src/ui/AirportDialog.h
    src/ui/AirportDialog.cpp
    src/ui/AircraftDialog.h
    src/ui/AircraftDialog.cpp
    src/ui/PerformanceTablesDialog.h
    src/ui/PerformanceTablesDialog.cpp
    src/ui/UiHelpers.h
    src/ui/AirlineDialog.h
    src/ui/AirlineDialog.cpp
    src/ui/AircraftFileDialog.h
    src/ui/AircraftFileDialog.cpp
    src/ui/TripDialog.cpp
    src/ui/TripDialog.h
    src/ui/MainWindowActions.cpp
    src/ui/UiHelpers.cpp
    src/ui/RecordTable.h
    src/ui/RecordTable.cpp
    src/ui/MissionActions.h
    src/ui/MissionActions.cpp
    src/ui/SettingsDialog.h
    src/ui/SettingsDialog.cpp
    src/ui/WebViewDialog.h
    src/ui/WebViewDialog.cpp
    src/ui/PostFlightDialog.h
    src/ui/PostFlightDialog.cpp
    src/ui/ReplayDialog.h
    src/ui/RepeatDialog.cpp
    src/ui/AtcFlightPlanDialog.h
    src/ui/AtcFlightPlanDialog.cpp
    src/ui/CrewDialog.h
    src/ui/CrewDialog.cpp
    src/ui/DepartureTimesDialog.h
    src/ui/DepartureTimesDialog.cpp
    src/ui/SimFlightDialog.h
    src/ui/SimFlightDialog.cpp
    src/ui/FuelStopDialog.h
    src/ui/FuelStopDialog.cpp
    src/ui/ReplayDialog.cpp
    src/ui/DebriefDialog.h
    src/ui/DebriefDialog.cpp
    src/ui/StatisticsDialog.h
    src/ui/FlightOffersDialog.cpp
    src/ui/NearbyAirportsDialog.cpp
    src/ui/StatisticsDialog.cpp
    src/ui/FleetScheduleWidget.h
    src/ui/FleetScheduleWidget.cpp
    src/ui/WeatherChartsDialog.h
    src/ui/WeatherChartsDialog.cpp
    src/ui/LogbookTab.h
    src/ui/LogbookTab.cpp
    src/ui/MaintenanceTab.h
    src/ui/DefectDialog.cpp
    src/ui/NoticesDialog.h
    src/ui/NoticesDialog.cpp
    src/ui/QuickFindDialog.h
    src/ui/QuickFindDialog.cpp
    src/ui/MaintenanceTab.cpp
)
target_include_directories(apron_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(apron_ui PUBLIC apron_app apron_printing Qt6::Widgets Qt6::PrintSupport)

add_executable(ApronDispatch WIN32
    src/main.cpp
    resources/app.qrc
)
# A pre-release says so itself, for example 0.1.0-beta.1. The scripts pass the end of the release tag.
set(APRON_VERSION_SUFFIX "" CACHE STRING "Added to the version number, for example -beta.1")
set(APRON_VERSION "${PROJECT_VERSION}${APRON_VERSION_SUFFIX}")
if(WIN32)
    enable_language(RC)
    set(APRON_FILE_FLAGS 0)
    if(APRON_VERSION_SUFFIX)
        set(APRON_FILE_FLAGS VS_FF_PRERELEASE)
    endif()
    configure_file(resources/app.rc.in app.rc @ONLY) # the icon and the version details of the .exe
    target_sources(ApronDispatch PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
endif()
target_compile_definitions(ApronDispatch PRIVATE APRON_VERSION="${APRON_VERSION}")
target_link_libraries(ApronDispatch PRIVATE apron_ui)

if(APRON_BUILD_PLUGIN)
    add_subdirectory(plugin)
endif()

if(APRON_BUILD_TOOLS)
    add_executable(weather_watch_replay tools/weather_watch_replay.cpp)
    target_link_libraries(weather_watch_replay PRIVATE apron_domain apron_services)
endif()

# ---------------------------------------------------------------------------
# Unit tests (headless: Qt Test, no widgets). Run with `ctest --test-dir <build>`.
# ---------------------------------------------------------------------------
if(APRON_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)

    # Legacy smoke tests (custom CHECK macro, parses the sample Little Navmap files).
    add_executable(apron_domain_tests tests/DomainTests.cpp)
    target_compile_definitions(apron_domain_tests PRIVATE APRON_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(apron_domain_tests PRIVATE apron_domain apron_services)
    add_test(NAME DomainSmokeTests COMMAND apron_domain_tests)

    function(apron_add_qtest name)
        add_executable(${name} tests/${name}.cpp)
        target_compile_definitions(${name} PRIVATE APRON_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(${name} PRIVATE ${ARGN} Qt6::Test)
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endfunction()

    apron_add_qtest(tst_domain apron_domain)
    apron_add_qtest(tst_performance apron_domain apron_services)
    apron_add_qtest(tst_services apron_domain apron_services)
    apron_add_qtest(tst_weather_watch apron_domain apron_services)
    target_sources(tst_weather_watch PRIVATE plugin/src/Protocol.cpp)
    apron_add_qtest(tst_fuzz apron_domain apron_services)
    apron_add_qtest(tst_controller apron_app)
    apron_add_qtest(tst_ui apron_ui)
    apron_add_qtest(tst_language apron_app)
    apron_add_qtest(tst_crash apron_services)
    target_compile_definitions(tst_crash PRIVATE APRON_PROGRAM="$<TARGET_FILE:ApronDispatch>")
    add_dependencies(tst_crash ApronDispatch)
endif()

# ---------------------------------------------------------------------------
# Install (used by scripts/build.sh --package; Windows packages use windeployqt in scripts/build.ps1)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS ApronDispatch
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    BUNDLE DESTINATION .)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/apron-dispatch)
install(DIRECTORY licenses/ DESTINATION ${CMAKE_INSTALL_DATADIR}/apron-dispatch/licenses)
install(DIRECTORY aircraft-types/ DESTINATION ${CMAKE_INSTALL_DATADIR}/apron-dispatch/aircraft-types)
