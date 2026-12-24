# Architecture

## Layers

The code is split into five CMake libraries. Each layer may only use the ones above it; the link lines in `CMakeLists.txt` enforce this at build time.

```
apron_domain         src/domain     Qt Core only. Models and every calculation.
apron_services       src/services   + Qt Network, OpenJPEG. Storage, weather, runway database, X-Plane links, parsers.
apron_app            src/app        + Qt Gui. DispatchController, WeatherWatchRunner, painters and Qt item models.
apron_printing       src/printing   Briefing sheet as a QTextDocument.
apron_ui             src/ui         Qt Widgets: main window, tabs, dialogs.
ApronDispatch        src/main.cpp   The desktop executable.
ApronDispatchPlugin  plugin/        Zero-Qt C++20 native X-Plane 12 plugin (XPLM400 SDK).
weather_watch_replay tools/         CLI tool to replay recorded X-Plane weather against WeatherWatch.
```

### Domain (`src/domain`)

Pure functions over plain structs; no I/O, no widgets, fully unit-tested.

| File | Contents |
|---|---|
| `Models.h` | `Airport`, `Runway`, `Aircraft` (performance, `WeightBalanceSpec`, `OperatingLimits`, `MaintenanceItem`), `Mission` (passengers, payload, route, weather, `PostFlightRecord`), `CrewMember`, `DispatchSettings`, `AppData`. |
| `AppInfo.h` | The name of the program, in one place. |
| `Language` | The language of the program: `tl("English text")` gives the French one from `resources/lang/fr.json`. See [below](#texts-in-two-languages). |
| `MissionStatus` | The status enum, its JSON names and the allowed transitions. |
| `Geo` | Great-circle distance and track, coordinates, pressure altitude, ISA. |
| `RunwayPlanning` | Runway ends, ident normalisation, wind components, `selectRunway`. |
| `WeightBalance` | Station loading, zero-fuel / ramp / takeoff / landing conditions, CG envelope interpolation. |
| `FuelPlanner` | Fuel plan from the tables of the aircraft file, or an estimate for the aircraft category. |
| `PerformanceTables` | Takeoff, climb, cruise, descent and holding from the tables of an aircraft file. The method only: no figures are in the code. |
| `RunwayPerformance` | Landing, weight limits, climb with one engine, cruise levels, equal time point and safe return, from the same tables. |
| `Debrief` | A completed flight against its plan: punctuality, fuel, phases, takeoff and landing. |
| `PostFlight` | Block and flight time, logbook, airframe totals, maintenance status. |
| `FlightTracking` | Live aircraft state, flight phase, progress along the route, off/out/on/in times, the simulator's weather time. |
| `FlightRecorder` | The track and the times of the flight in progress, a landing that was not seen, and the one automatic completion of each landing. |
| `WeatherForecast` | World-wide forecast grids with bilinear lookup. |
| `WeatherLayers` | The map's weather layers: levels, colours and units, shared by the app and the web view. |
| `Scheduling` | What depends on other missions and the crew list: double bookings, where the aircraft is, expiry dates, landing currency; the check before a release; the next leg. |
| `RouteWeather` | The forecast along a route: the side view, and the summary that a mission keeps. |
| `SignificantWeather` | Finds storm, turbulence and icing areas for the SIGWX weather chart. |
| `WeatherWatch` | Enroute hazard watch engine (storms, turbulence, icing, airport ceiling/vis, crosswind, landing fuel), advection and alert lifecycle. |
| `QrCode` | The QR code of the web view's address. |
| `AviationCalc` | Units and formats, the sign-off block and `dispatchFingerprint`. Its header also declares the next two. |
| `MissionMetrics.cpp` | `computeMissionMetrics`: puts everything together into `MissionMetrics` (distances, runways, takeoff conditions, fuel, W&B, alerts), one step per function. |
| `TextBriefing.cpp` | The briefing as plain text, one function per section. |

### Services (`src/services`)

| Class | Role |
|---|---|
| `IDataStore` / `JsonDataStore` | Persistence behind an interface (a SQL store can replace it). Atomic saves (`QSaveFile`), daily backups, quarantine of damaged files, schema migration, read-only mode for newer schemas. |
| `DataFileFormat.cpp` | The JSON format: one list of fields per record, used both to write and to read. |
| `SeedData.cpp` | The sample data of a new file. |
| `AircraftTypeFile` | Reads and checks [aircraft files](Aircraft-Files.md). One list of columns per table, with the allowed range of each. |
| `WeatherApiClient` + parsers | METAR/TAF from aviationweather.gov, or only the TAFs when X-Plane supplies the METARs; parsing is separate pure functions so it is testable without a network. |
| `RunwayDatabase` + `RunwayDataClient` | OurAirports `runways.csv` parsing and download. |
| `XPlaneClient` | X-Plane UDP link: telemetry (RREF) and weather radar (RADR). |
| `XPlaneAirportParser` | Parses X-Plane `apt.dat` (`1300`/`1301`) airport parking stands and radio frequencies from Custom and Global Scenery, and the localizers of `earth_nav.dat`. |
| `NavDataFiles` | Reads X-Plane's fixes, beacons, airways and procedures for `RouteFinder`. |
| `PluginLinkServer` | Localhost TCP (`127.0.0.1:8771`) JSON line server for the X-Plane 12 cockpit plugin. |
| `PluginInstaller` | Detects bundled and installed X-Plane cockpit plugin versions and installs/updates `ApronDispatch.xpl`. |
| `XPlaneWeatherReader` | METARs from X-Plane's `Output/real weather` folder. |
| `XPlaneForecastReader` + `GribDecoder` | World-wide forecast layers from the GRIB2 files in the same folder. OpenJPEG unpacks the turbulence and storm files. |
| `OsmTileProvider` | OpenStreetMap tiles with disk cache. |
| `LocalHttpServer` | Small HTTP server for the web view: GET and HEAD only, local network only, and only under an address or a local name, so that no website can read it through a visitor's browser. |
| `LogFile` | The log for problem reports: Qt messages and the texts of the status bar. |
| `CrashReport` | Writes a report when the program crashes, and completes it with the log at the next start. |
| `AirportsApiClient` | AirportsAPI search and lookup. |
| `TrackFile` | The flown track of one mission, in a file of its own. |
| `PassengerList` | Passenger lists from CSV files, and the people of earlier missions. |
| `SimBriefImport` | The latest flight plan of a SimBrief pilot: the request, and the reader of the answer. |
| `LnmPlanParser` | Little Navmap flight plan files. |

### Application (`src/app`)

`DispatchController` is the only object that changes data. The UI calls it and reacts to its signals.

It is one class in six files:

| File | What is in it |
|---|---|
| `DispatchController.cpp` | Start-up, lookups, the lifecycle of a mission, settings and backup, undo. |
| `DispatchControllerDirectory.cpp` | Airports, runways, stands, the fleet, its maintenance and the aircraft files. |
| `DispatchControllerFlight.cpp` | Following a flight in X-Plane, its recording, and the end of the mission. |
| `DispatchControllerPlans.cpp` | Missions from Little Navmap and SimBrief plans. |
| `DispatchControllerPlugin.cpp` | The cockpit plugin and the Weather Watch. |
| `DispatchControllerWeather.cpp` | The weather of a mission, and X-Plane's forecast. |

- All saves return `std::optional<T>` plus an error message; nothing is written when validation fails.
- **Lifecycle rules**: allowed transitions, dispatcher required for Briefed/Released, Completed only through `recordPostFlight`, release withdrawn when the fingerprint changes, controller-owned fields (status, sign-off, release code, weather, post-flight) cannot be overwritten by a generic save.
- **Integrity**: unique mission codes, ICAO codes and tail numbers; airports and aircraft in use cannot be deleted; pending airports from a Little Navmap plan are only stored with the mission that uses them.
- **Metrics cache**: `metricsFor(id)` caches `MissionMetrics` and is cleared on every data change.
- **Web view**: `WeatherWebServer` serves the live map, the weather and the flight plan (`KneeboardData`) to a tablet. It only reads from the controller, and answers data requests only with the access code. The page is in `src/web` (plain HTML, CSS and JavaScript, built into the program).
- **Weather charts**: `WeatherChartPainter` draws the four charts for the window, the printer and the PDF using `SignificantWeather` (from `apron_domain`) and `WorldMapData` (Natural Earth coastlines/borders, public domain).
- **Weather Watch runner**: `WeatherWatchRunner` runs forecast/METAR loading and `evaluateWeatherWatch()` on a worker thread (60 s timer + `QFileSystemWatcher` on X-Plane's `Output/real weather` folder).
- **Side view**: `RouteProfilePainter` draws the weather along the route as a picture for the web view.
- Item models: `MissionTableModel`, `MissionFilterProxyModel`, `AirportTableModel`, `FleetTableModel`, `PassengerTableModel`.

### Printing and UI

`createBriefingDocument(mission, inputs, metrics, raw)` builds the sheet with `QTextCursor` and `QTextTable`, one function per section; the same document is shown, printed and exported to PDF.

The widgets are thin: they read through the controller and models, and call controller methods.

| File | Contents |
|---|---|
| `MainWindow.cpp`, `MainWindowActions.cpp` | The window with its menus; the commands behind them. |
| `RecordTable` | A table of records that keeps its selection when the data is reloaded. |
| `MissionActions` | The commands for the selected mission, shared by the Operations Board and the Missions tab. |
| `UiHelpers` | Shared fonts, buttons and table styles, and `RefreshWhenShown`: a tab only updates while it is visible. |
| `FlightTrackerTab`, `FlightWeatherMapWidget` | The live tab, Weather Watch bar and its map. |
| `WeatherChartsDialog` | The four-tab route weather charts window (Route, SIGWX, Wind & Temperature, Vertical Profile) with print and PDF export. |

## Data flow of a briefing

```
DispatchController::inputsFor(mission)      -> MissionInputs (airports, aircraft, maintenance)
DispatchController::metricsFor(mission.id)  -> computeMissionMetrics(mission, inputs)  [cached]
createBriefingDocument(mission, inputs, metrics)
```

## Texts in two languages

- Every text that the user reads goes through `tl("English text")`. Its French is in `resources/lang/fr.json`, with the English text as the key. A text without an entry is shown in English.
- Two meanings of one English text: `tl("Surface", "level")` looks for `Surface @level` first.
- Sentences are whole texts with `%1` for the values, never put together from words. Months, days and numbers in sentences use `textLocale()`.
- What is **stored or sent** stays English: statuses, flight types, aircraft categories, runway surfaces, the logbook's CSV. Show it with `tl(value)`, and give a list to choose from with `addChoices()`, which keeps the English value as the data of the entry.
- The iPad page has its own `tl('...')` in `app.js`, with the texts of `src/web/fr.json` and `{1}` for the values.
- The setup file has its texts in `resources/setup.nsi`. It stores the choice where the program reads it (`ui/language` of `QSettings`).
- `tst_language` fails when a text has no French, or when the values in it differ.

## Conventions

- C++20, Qt 6, `namespace apron`.
- A new field that must be saved needs one line in `DataFileFormat.cpp`, in the list of its record.
- New fields in `Models.h` are appended at the end of their struct (some code uses positional aggregate initialisation).
- JSON keeps string values for enums so files stay readable and stable across versions; every new field has a default so older files load.
- Bump `AppData::kCurrentSchemaVersion` and add a step to `JsonDataStore::migrate` for incompatible changes.
- In Qt Test, compare apron enums with `QVERIFY(a == b)`, not `QCOMPARE` (argument-dependent lookup picks `apron::toString` and the build fails).
